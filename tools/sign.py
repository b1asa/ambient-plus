#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Signs the staged mod folder the way HMG-API checks it, and makes its two install packages.
   tools/sign.py <mod folder> <out folder> <author key>

The format is HMG-API's (core/runtime/java/hmgapi/engine/Signing.java): META-HMGAPI/manifest.json names the mod (id,
version), its UUID, the author's public key and every file's SHA-256; META-HMGAPI/signature is an ECDSA P-256 /
SHA-256 signature over the manifest's exact bytes. The key stays on this Mac; the signing is done with openssl (or
Python's cryptography package without it).

Out, with <id> and <version> from mod.json:
  <id>-v<version>.hmgapi.zip            the signed mod (HMG-API installs it)
  <id>-v<version>-hmgapi-usb.zip        it, as HMGAPI/updates/<id>-v<version>.zip, for a flash drive
"""
import base64
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile

# NEMESIS store compatibility (tools/nemesis_package.py): the cars Ambient+ is made for, which NEMESIS installs it on without a warning.
# os= holds globs of ro.build.product (CEEV.CAN.*.*), models= the unit's /system/onebin folder names (ceev_ca).
CARS = ("CVEV", "SG2EV", "NEEV", "NEEV23", "NEEV23SE", "CEEV")      # EV6, Niro EV, Ioniq 5 (three), Ioniq 6
COUNTRIES = (("USA", "us"), ("CAN", "ca"))
MORE_OS = ("CEEV.SGP.*.*",)      # one car of a country: the Ioniq 6 in Singapore. Its folder name isn't known, and the software's name is enough
FITS_OS = ",".join(["%s.%s.*.*" % (car, c) for c, _ in COUNTRIES for car in CARS] + list(MORE_OS))
FITS_MODELS = ",".join("%s_%s" % (car.lower(), c) for _, c in COUNTRIES for car in CARS)
KEYLIKE = (".key", ".p12", ".pfx", ".pem", ".jks", ".keystore")


def fail(msg):
    sys.exit("sign: " + msg)


def listed(mod):
    """Every file of the mod, as sorted forward-slash paths, less what HMG-API leaves out of a manifest."""
    out = []
    for top, dirs, files in os.walk(mod):
        rel_top = os.path.relpath(top, mod).replace(os.sep, "/")
        if rel_top == ".":
            dirs[:] = [d for d in dirs if d != "META-HMGAPI"]
        for f in files:
            rel = f if rel_top == "." else rel_top + "/" + f
            if f == ".DS_Store" or rel == ".disabled" or not os.path.isfile(os.path.join(mod, rel)):
                continue
            out.append(rel)
    return sorted(out)


def no_keys(mod, files, key_path):
    """The package is public: refuse a mod folder holding anything that looks like a signing key."""
    key_bytes = open(key_path, "rb").read()
    bad = []
    for rel in files:
        data = open(os.path.join(mod, rel), "rb").read()
        if (rel.lower().endswith(KEYLIKE) or data == key_bytes
                or re.search(rb"-----BEGIN [A-Z ]*PRIVATE KEY-----", data)):
            bad.append(rel)
    if bad:
        fail("not packaging: these look like signing keys, and the package is public: " + ", ".join(bad))


def mod_uuid(pub_der):
    """SHA-256 of the public key, first 16 bytes, made a version-8 UUID (as HMG-API's Signing uuid)."""
    b = bytearray(hashlib.sha256(pub_der).digest()[:16])
    b[6] = (b[6] & 0x0F) | 0x80
    b[8] = (b[8] & 0x3F) | 0x80
    h = b.hex()
    return "-".join((h[:8], h[8:12], h[12:16], h[16:20], h[20:]))


def pem(kind, der):
    b64 = base64.b64encode(der).decode()
    lines = [b64[i:i + 64] for i in range(0, len(b64), 64)]
    return "-----BEGIN %s-----\n%s\n-----END %s-----\n" % (kind, "\n".join(lines), kind)


def ecdsa_sign(priv_der, pub_der, data):
    if shutil.which("openssl"):
        work = tempfile.mkdtemp(prefix="ap-sign-")        # mode 0700
        try:
            key, pub, msg, sig = (os.path.join(work, n) for n in ("key.pem", "pub.pem", "msg", "sig"))
            fd = os.open(key, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
            with os.fdopen(fd, "w") as f:
                f.write(pem("PRIVATE KEY", priv_der))
            with open(pub, "w") as f:
                f.write(pem("PUBLIC KEY", pub_der))
            with open(msg, "wb") as f:
                f.write(data)
            subprocess.run(["openssl", "dgst", "-sha256", "-sign", key, "-out", sig, msg], check=True)
            v = subprocess.run(["openssl", "dgst", "-sha256", "-verify", pub, "-signature", sig, msg],
                               capture_output=True, text=True)
            if v.returncode != 0 or "Verified OK" not in v.stdout:
                fail("the signature doesn't verify with the public key beside the key file (a mismatched pair?)")
            return open(sig, "rb").read()
        finally:
            shutil.rmtree(work, ignore_errors=True)
    try:
        from cryptography.hazmat.primitives import hashes, serialization
        from cryptography.hazmat.primitives.asymmetric import ec
    except ImportError:
        fail("signing needs openssl, or Python's cryptography package")
    priv = serialization.load_der_private_key(priv_der, None)
    sig = priv.sign(data, ec.ECDSA(hashes.SHA256()))
    serialization.load_der_public_key(pub_der).verify(sig, data, ec.ECDSA(hashes.SHA256()))
    return sig


def zip_member(z, path, arc, compress):
    info = zipfile.ZipInfo.from_file(path, arc)      # keeps the file's time
    info.compress_type = compress
    info.external_attr = (0o100755 if arc.endswith(".sh") else 0o100644) << 16
    with open(path, "rb") as f:
        z.writestr(info, f.read())


def main(argv):
    if len(argv) != 4:
        sys.exit(__doc__)
    mod, out, key_path = argv[1:]
    pub_path = key_path + ".pub"
    if not os.path.isfile(key_path):
        fail("no author key at " + key_path)
    if not os.path.isfile(pub_path):
        fail("no public key beside the author key (" + pub_path + ")")
    priv_der = base64.b64decode(open(key_path).read().strip())
    pub_der = base64.b64decode(open(pub_path).read().strip())
    desc = json.load(open(os.path.join(mod, "mod.json")))
    mid, ver = desc["id"], desc["version"]

    files = listed(mod)
    no_keys(mod, files, key_path)
    uuid = mod_uuid(pub_der)
    manifest = {"format": 1, "id": mid, "version": ver, "uuid": uuid,
                "key": base64.b64encode(pub_der).decode(),
                "files": {rel: hashlib.sha256(open(os.path.join(mod, rel), "rb").read()).hexdigest()
                          for rel in files}}
    text = (json.dumps(manifest, indent=2) + "\n").encode()
    sig = base64.b64encode(ecdsa_sign(priv_der, pub_der, text)).decode() + "\n"
    meta = os.path.join(mod, "META-HMGAPI")
    os.makedirs(meta, exist_ok=True)
    with open(os.path.join(meta, "manifest.json"), "wb") as f:
        f.write(text)
    with open(os.path.join(meta, "signature"), "w") as f:
        f.write(sig)

    os.makedirs(out, exist_ok=True)
    base = "%s-v%s" % (mid, ver)
    z1 = os.path.join(out, base + ".hmgapi.zip")
    z2 = os.path.join(out, base + "-hmgapi-usb.zip")
    with zipfile.ZipFile(z1, "w", zipfile.ZIP_DEFLATED) as z:
        for rel in ["META-HMGAPI/manifest.json", "META-HMGAPI/signature"] + files:
            zip_member(z, os.path.join(mod, rel), rel, zipfile.ZIP_DEFLATED)
    with zipfile.ZipFile(z2, "w", zipfile.ZIP_STORED) as z:
        zip_member(z, z1, "HMGAPI/updates/%s.zip" % base, zipfile.ZIP_STORED)

    print("signed %s %s: %d files, uuid %s" % (mid, ver, len(files), uuid))
    for z in (z1, z2):
        print(z)


if __name__ == "__main__":
    main(sys.argv)
