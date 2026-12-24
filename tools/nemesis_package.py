#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Makes the NEMESIS package from its staged folder, and the same laid out for a flash drive.
   tools/nemesis_package.py <package folder> <out folder> <version> <HMG-API checkout>

The folder's NEMESIS.data gets the version (in NEMESIS's form: tools/nemesis-version.py of the HMG-API checkout) and the
tested cars (tools/sign.py), and is then checked: NEMESIS 1.17's own limits, every file it names is there, and none of
the sections or script lines that would change the head unit's own software.
Out:
  ambient-plus-v<version>-nemesis-package.zip   the package
  ambient-plus-v<version>-nemesis-usb.zip       a flash drive's contents: NEMESIS.data and packages/ambient.plus.zip
"""
import configparser
import io
import os
import re
import subprocess
import sys
import zipfile

import sign

STICK = "[nemesis]\nversion=1.0\ntype=install\npath=packages/ambient.plus.zip\n"
WHEN = (2026, 1, 1, 0, 0, 0)        # the same files make the same zip
# nothing here may write the head unit's own partitions, restart it or change its settings
NEVER = ("remount", "/system/etc", "/system/app", "/system/lib", "/system/framework", "/vendor", "mount ", "reboot", "setprop",
         "build.prop", "/dev/block", " dd ", "flash", "fastboot")


def fail(msg):
    sys.exit("nemesis package: " + msg)


def descriptor(text):
    """NEMESIS.data as sections of keys, a value's quotes taken off"""
    p = configparser.RawConfigParser(delimiters=("=",), comment_prefixes=(";", "#"), strict=True)
    p.optionxform = str
    p.read_string(text)
    return {s: {k: v.strip().strip('"') for k, v in p.items(s)} for s in p.sections()}


def check(folder, text):
    d = descriptor(text)
    n = d.get("nemesis") or fail("no [nemesis]")
    for s in d:
        if s != "nemesis" and not re.fullmatch(r"(app|service)\.\d+", s):
            fail("[%s]: only an app and a service, nothing that changes the head unit's own files" % s)
    if n["version"] != "1.2" or not re.fullmatch(r"\d+(\.\d+)+", n["package-version"]):
        fail("version or package-version isn't what NEMESIS takes")
    for key, most in (("short-desc", 64), ("detailed-desc", 256), ("changelog", 64), ("os", 1024), ("models", 1024)):
        if not n.get(key) or len(n[key]) > most:
            fail("%s: missing, or over %d characters (%d)" % (key, most, len(n.get(key, ""))))
    if "@" in n["os"] + n["models"] + n["package-version"]:
        fail("a placeholder is left")
    named = [n[k] for k in ("favicon", "preinstall", "postinstall", "preuninstall", "postuninstall")]
    named += [v["path"] for s, v in d.items() if s != "nemesis"]
    for f in named:
        if f.startswith("/") or ".." in f or not os.path.isfile(os.path.join(folder, f)):
            fail("%s: not in the package" % f)
    if os.path.getsize(os.path.join(folder, n["favicon"])) > 256 * 1024:
        fail("the icon is over 256 KiB")
    for f in named:
        if not f.endswith(".sh"):
            continue
        for i, line in enumerate(open(os.path.join(folder, f)), 1):
            bad = [w for w in NEVER if w in " " + line and not line.lstrip().startswith("#")]
            if bad:
                fail("%s:%d holds %r" % (f, i, bad[0]))


def put(z, name, data, script=False):
    info = zipfile.ZipInfo(name, WHEN)
    info.compress_type = zipfile.ZIP_DEFLATED
    info.create_system = 3
    info.external_attr = (0o100755 if script else 0o100644) << 16
    z.writestr(info, data)


def main(argv):
    if len(argv) != 5:
        sys.exit(__doc__)
    folder, out, version, hmgapi = argv[1:]
    converter = hmgapi + "/tools/nemesis-version.py"        # HMG-API's: a version as NEMESIS writes it
    try:
        number = subprocess.check_output((sys.executable, converter, version), text=True).strip()
    except subprocess.CalledProcessError as e:
        fail("no NEMESIS version for %s (%s)" % (version, e))
    path = os.path.join(folder, "NEMESIS.data")
    text = open(path).read()
    for k, x in (("VERSION", number), ("OS", sign.TESTED_OS), ("MODELS", sign.TESTED_MODELS)):
        text = re.sub(r"(?m)^([^;\n]*)@%s@" % k, lambda m: m.group(1) + x, text)
    check(folder, text)
    with open(path, "w") as f:
        f.write(text)
    files = sign.listed(folder)
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:
        for rel in files:
            put(z, rel, open(os.path.join(folder, rel), "rb").read(), rel.endswith(".sh") or rel == "ambientd")
    os.makedirs(out, exist_ok=True)
    base = os.path.join(out, "ambient-plus-v%s-nemesis" % version)
    with open(base + "-package.zip", "wb") as f:
        f.write(buf.getvalue())
    with zipfile.ZipFile(base + "-usb.zip", "w") as z:
        put(z, "NEMESIS.data", STICK)
        put(z, "packages/ambient.plus.zip", buf.getvalue())
    print("ambient.plus %s: %d files, %d bytes" % (number, len(files), len(buf.getvalue())))


if __name__ == "__main__":
    main(sys.argv)
