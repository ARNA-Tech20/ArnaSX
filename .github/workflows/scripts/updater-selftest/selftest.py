#!/usr/bin/env python3
# ArnaSX: checks, before a release is published, that copies already installed can update to it.
#
# The program was called ArnaSX2 up to v1.0.45. Those copies ask for a zip under the old name, unpack
# a folder with the old name and start ArnaSX2.exe again. This test runs that old update script
# (kept here as it shipped) and the current one (taken from the source) against zips laid out like
# the ones about to be published, and looks at the result.
#
# usage: selftest.py <source tree> <ArnaSX zip> <ArnaSX2 bridge zip>
import os, re, shutil, subprocess, sys, tempfile, zipfile

def fail(msg):
    print("FAIL:", msg)
    sys.exit(1)

def script_template(cpp_text):
    """The PowerShell text built in StartInstaller(), with its %1..%4 placeholders."""
    start = cpp_text.index("const QString script = QStringLiteral(")
    end = cpp_text.index(".arg(pid", start)
    out = []
    for line in cpp_text[start:end].split("\n")[1:]:
        s = line.strip()
        if not s.startswith('"'):
            continue  # a comment between the pieces, or the closing bracket
        m = re.match(r'"((?:[^"\\]|\\.)*)"\)?$', s)
        if not m:
            fail("cannot read this line of the update script: " + s)
        out.append(re.sub(r'\\(.)', lambda e: {"r": "\r", "n": "\n", '"': '"', "\\": "\\"}[e.group(1)], m.group(1)))
    return "".join(out)

def quote(s):
    return "'" + s.replace("'", "''") + "'"

def run(template, zip_path, dest, exe, work):
    marker = os.path.join(work, "started.txt")
    if os.path.exists(marker):
        os.remove(marker)
    text = template.replace("%1", "999999").replace("%2", quote(zip_path)).replace("%3", quote(dest))
    # The real script ends by starting the program again. A Windows program cannot start here, so the
    # test records which file would have been started instead.
    last = "Start-Process -FilePath %4"
    if text.count(last) != 1:
        fail("the update script no longer ends by starting the program")
    text = text.replace(last, "Set-Content -LiteralPath %s -Value %s" % (quote(marker), "%4"))
    text = text.replace("%4", quote(exe))
    path = os.path.join(work, "update.ps1")
    with open(path, "w", newline="") as f:
        f.write(text)
    r = subprocess.run(["pwsh", "-NoProfile", "-File", path], capture_output=True, text=True, timeout=300)
    if r.returncode != 0 or "update failed" in (r.stdout + r.stderr):
        fail("update script failed:\n" + r.stdout + r.stderr)
    if not os.path.exists(marker) or open(marker).read().strip() != exe:
        fail("the script did not get to starting " + exe)

def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)

def read(path):
    with open(path, "rb") as f:
        return f.read()

def make_zip(path, top, files):
    with zipfile.ZipFile(path, "w") as z:
        for name, data in files.items():
            z.writestr(top + "/" + name, data)

def main():
    src, new_zip, bridge_zip = sys.argv[1:4]

    # 1. The real zips have the layout the two scripts rely on.
    names = set(zipfile.ZipFile(new_zip).namelist())
    if "ArnaSX/ArnaSX.exe" not in names or any(not n.startswith("ArnaSX/") for n in names):
        fail(new_zip + " must hold everything in a folder named ArnaSX, with ArnaSX.exe in it")
    if "ArnaSX/ArnaSX2.exe" in names:
        fail(new_zip + " must not carry the program under its old name")
    bz = zipfile.ZipFile(bridge_zip)
    bnames = set(bz.namelist())
    if any(not n.startswith("ArnaSX2/") for n in bnames):
        fail(bridge_zip + " must hold everything in a folder named ArnaSX2")
    for need in ("ArnaSX2/ArnaSX.exe", "ArnaSX2/ArnaSX2.exe"):
        if need not in bnames:
            fail(bridge_zip + " lacks " + need)
    if bz.getinfo("ArnaSX2/ArnaSX.exe").CRC != bz.getinfo("ArnaSX2/ArnaSX2.exe").CRC:
        fail("in the bridge zip, ArnaSX2.exe is not the same program as ArnaSX.exe")
    if {n[len("ArnaSX2/"):] for n in bnames} - {"ArnaSX2.exe"} != {n[len("ArnaSX/"):] for n in names}:
        fail("the bridge zip and the new zip do not hold the same files")
    for engine in ("ps1/pcsx_rearmed_libretro.dll", "ps3/rpcs3.exe", "ps4/shadPS4.exe", "ps5/kyty_emulator.exe", "psp/PPSSPPWindows64.exe"):
        if "ArnaSX/" + engine not in names:
            fail(new_zip + " lacks " + engine)
    print("ok: zip layout (%d files)" % len(names))

    # 2. The scripts, against small zips with the same layout.
    here = os.path.dirname(os.path.abspath(__file__))
    old_script = read(os.path.join(here, "updater-v1.0.45.ps1")).decode("utf-8")
    new_script = script_template(read(os.path.join(src, "pcsx2-qt/Tools/ArnaUpdater.cpp")).decode("utf-8"))
    work = tempfile.mkdtemp(prefix="arna-updater-test-")
    payload = {"ArnaSX.exe": b"NEW PROGRAM", "ps3/rpcs3.exe": b"engine", "resources/a.txt": b"res"}
    small_new = os.path.join(work, "new.zip")
    small_bridge = os.path.join(work, "bridge.zip")
    make_zip(small_new, "ArnaSX", payload)
    make_zip(small_bridge, "ArnaSX2", dict(payload, **{"ArnaSX2.exe": b"NEW PROGRAM"}))

    def install(name, files):
        d = os.path.join(work, name)
        for rel, data in files.items():
            write(os.path.join(d, rel), data)
        return d

    def fresh_copy(zip_path):
        dl = os.path.join(work, "download")
        os.makedirs(dl, exist_ok=True)
        to = os.path.join(dl, "update.zip")
        shutil.copy(zip_path, to)
        return to

    def check(d, expect, absent=()):
        for rel, data in expect.items():
            p = os.path.join(d, rel)
            if not os.path.exists(p) or read(p) != data:
                fail("%s: %s is %r, expected %r" % (d, rel, read(p) if os.path.exists(p) else None, data))
        for rel in absent:
            if os.path.exists(os.path.join(d, rel)):
                fail("%s: %s should not exist" % (d, rel))

    user = {"memcards/Mcd001.ps2": b"my saves", "portable.txt": b"", "inis/PCSX2.ini": b"[ArnaSX2]\n"}

    # A: a copy installed as ArnaSX2 (v1.0.45 or older) updates with its own, old script and the bridge zip.
    a = install("A [old copy]", dict(user, **{"ArnaSX2.exe": b"OLD PROGRAM"}))
    z = fresh_copy(small_bridge)
    run(old_script, z, a, os.path.join(a, "ArnaSX2.exe"), work)
    check(a, dict(user, **{"ArnaSX2.exe": b"NEW PROGRAM", "ArnaSX.exe": b"NEW PROGRAM", "ps3/rpcs3.exe": b"engine"}), absent=("ArnaSX2/ArnaSX.exe", "ArnaSX/ArnaSX.exe"))
    if os.path.exists(z):
        fail("the downloaded zip was left behind")
    print("ok: A  an ArnaSX2 copy updates through the bridge zip and restarts as the new version")

    # B: that copy, later, started from its old shortcut, updates with the current script and the new zip.
    write(os.path.join(a, "ArnaSX2.exe"), b"STALE")
    write(os.path.join(a, "ArnaSX.exe"), b"STALE")
    run(new_script, fresh_copy(small_new), a, os.path.join(a, "ArnaSX2.exe"), work)
    check(a, dict(user, **{"ArnaSX2.exe": b"NEW PROGRAM", "ArnaSX.exe": b"NEW PROGRAM"}), absent=("ArnaSX/ArnaSX.exe",))
    print("ok: B  started as ArnaSX2.exe: both names end up as the new version")

    # C: the same copy started as ArnaSX.exe: the old name is refreshed too, so old shortcuts never go stale.
    write(os.path.join(a, "ArnaSX2.exe"), b"STALE")
    write(os.path.join(a, "ArnaSX.exe"), b"STALE")
    run(new_script, fresh_copy(small_new), a, os.path.join(a, "ArnaSX.exe"), work)
    check(a, dict(user, **{"ArnaSX2.exe": b"NEW PROGRAM", "ArnaSX.exe": b"NEW PROGRAM"}))
    print("ok: C  started as ArnaSX.exe: the old name is refreshed as well")

    # D: a copy that only ever was ArnaSX: nothing with the old name appears.
    d = install("D new copy", dict(user, **{"ArnaSX.exe": b"STALE"}))
    run(new_script, fresh_copy(small_new), d, os.path.join(d, "ArnaSX.exe"), work)
    check(d, dict(user, **{"ArnaSX.exe": b"NEW PROGRAM", "ps3/rpcs3.exe": b"engine"}), absent=("ArnaSX2.exe", "ArnaSX/ArnaSX.exe"))
    print("ok: D  a new copy updates and gets no file under the old name")

    # E: the current script still understands a zip with the old folder name (a mirror, an old download).
    e = install("E", dict(user, **{"ArnaSX.exe": b"STALE"}))
    run(new_script, fresh_copy(small_bridge), e, os.path.join(e, "ArnaSX.exe"), work)
    check(e, dict(user, **{"ArnaSX.exe": b"NEW PROGRAM"}), absent=("ArnaSX2/ArnaSX.exe",))
    print("ok: E  the current script also takes a zip with the old folder name")

    shutil.rmtree(work, ignore_errors=True)
    print("ALL OK")

if __name__ == "__main__":
    main()
