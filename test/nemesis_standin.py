#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""What test/test_nemesis.c gives the service in place of the head unit's programs, by the name it's started as:
app_process (the lamp's helper and the covers' one), service, logcat and nemesis. The pretend lamp is the file lamp/state in $AP_T;
car.txt there says how the car answers: "speed 43.2", "gear.park 1", "how late" (after 1.5 s), "how hang", "how die", and
"how chatty" (lines for the log in between). "kw 60" drives its rear motor's total (hev.72) at that power; "service.71 500" is
what `service call` says for the front one's. "0 covers" is noted, and the first one answered with a failure.
A car with a second light has lamp/low, "mode colours speed r g b"; lowlog gets every change to it with its time (ms), as rgblog
does for the first. "low hang" in car.txt: its service never answers."""
import os
import sys
import threading
import time

T, ME = os.environ["AP_T"], os.path.basename(sys.argv[0])
STATE, LOG, LOW = T + "/lamp/state", T + "/lamp/log", T + "/lamp/low"


def lamp():
    return [int(x) for x in open(STATE).read().split()]       # r g b level drive dim


def change(cmd):
    if cmd[0].startswith("low"):
        return lower(cmd)
    s = lamp()
    if cmd[0] == "rgb":
        s[:3] = [int(x) for x in cmd[1:4]]
        note(" ".join([str(int(time.time() * 1000))] + cmd[1:4]), "rgblog")
    elif cmd[0] == "cfg":
        s[{"5": 3, "9": 4, "8": 5}.get(cmd[1], 3)] = int(cmd[2])
    elif cmd[0] == "req":
        t = time.time()
        b = [v for c in s[:3] for v in (c >> 8, c & 255)] + [s[3], s[5], s[4]]
        with open(LOG, "a") as f:
            f.write(time.strftime("%m-%d %H:%M:%S", time.localtime(t)) + ".%03d D/SystemService(  651): SYS_SML_STATUS_M_RESP: " % (t % 1 * 1000)
                    + " ".join("0x%02x" % v for v in b) + " \n")
        return
    with open(STATE + ".tmp", "w") as f:
        f.write(" ".join(str(v) for v in s) + "\n")
    os.rename(STATE + ".tmp", STATE)


def note(text, name="started"):
    with open(T + "/" + name, "a") as f:
        f.write(text + "\n")


def lower(cmd):
    """what LowerLight does; the answer to "low?" as it gives it"""
    car = dict((l.split(None, 1) + [""])[:2] for l in open(T + "/car.txt").read().splitlines())
    if car.get("low") == "hang":        # the helper waits 0.6 s, and only when it's asked to
        if cmd[-1] == "sync":
            time.sleep(0.6)
        return "-"
    if not os.path.exists(LOW):
        if cmd[0] != "low?":
            note("sent to a car without one: " + " ".join(cmd), "lowlog")
        return "0 0"
    s = [int(x) for x in open(LOW).read().split()]
    if cmd[0] == "low?":
        return " ".join(str(v) for v in s) + " 304 303 302"
    note(" ".join([str(int(time.time() * 1000))] + cmd), "lowlog")
    v = [int(x) for x in cmd[1:] if x != "sync"]
    if cmd[0] == "low":
        s[3:] = v
    elif cmd[0] == "lowcolours":
        s[0] = s[1] = v[0]
    elif cmd[0] == "lowspeed":
        s[2] = v[0]
    with open(LOW + ".tmp", "w") as f:
        f.write(" ".join(str(v) for v in s) + "\n")
    os.rename(LOW + ".tmp", LOW)


def motor(kw, was=[time.time(), 1000.0]):
    t = time.time()
    was[1] += kw * (t - was[0]) / 3.6
    was[0] = t
    return int(was[1])


def answer():
    for line in os.fdopen(3, buffering=1):
        n, name = line.split()
        if n == "0":
            note("asked for " + name)
            os.write(4, b"0 no \x1b[2J app\n")
            continue
        car = dict(l.split(None, 1) for l in open(T + "/car.txt").read().splitlines())
        how = car.get("how", "")
        if how == "die":
            os._exit(1)
        if how == "hang":
            time.sleep(60)
        if how == "late":
            time.sleep(1.5)
        if how == "chatty":
            os.write(4, b"0 late\n" * 3)
        if name == "hev.72" and "kw" in car:
            car[name] = motor(float(car["kw"]))
        os.write(4, ("%s %s %s\n" % (n, name, car.get(name, "-"))).encode())


if ME == "app_process":
    cls, args = sys.argv[2], sys.argv[3:]
    note(cls + " " + " ".join(args))
    if cls.endswith("LampBridge"):
        if "ask" in args:
            threading.Thread(target=answer, daemon=True).start()
        print("ready", flush=True)
        for line in sys.stdin:
            w = line.split()
            told = change(w)
            if w[0] == "low?":
                print("lower " + told, flush=True)
            if w[-1] == "sync":
                print("ok", flush=True)
    else:
        print("listening", flush=True)
        for line in sys.stdin:
            pass
    note("ended " + cls)
elif ME == "service":
    note("service " + " ".join(sys.argv[1:4]))
    a = sys.argv[3:]
    swap = lambda v: (int(v) & 255) << 8 | int(v) >> 8 & 255
    if sys.argv[2] == "com.hkmc.micom.usm":
        change({"304": ["low"] + a[4::2], "303": ["lowcolours"] + a[2:3], "302": ["lowspeed"] + a[2:3]}[a[0]])
    elif a[0] == "78":
        change(["rgb"] + [str(swap(a[i])) for i in (4, 8, 12)])
    elif a[0] == "77":
        change(["cfg", a[2], a[4]])
    elif a[0] == "76":
        change(["req"])
    car = dict(l.split(None, 1) for l in open(T + "/car.txt").read().splitlines())
    if a[0] == "3" and "service." + a[2] in car:
        print("Result: Parcel(00000000 %08x   '....')" % int(car["service." + a[2]]))
    else:
        print("Result: Parcel(00000000    '....')")
elif ME == "logcat":
    sys.stdout.write(open(LOG).read())
elif ME == "nemesis":
    print("1.17.4")
