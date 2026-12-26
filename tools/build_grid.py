"""Build The Grid from your own v1.2 ROM set, in one step.

Usage:
  python -I tools/build_grid.py <rom folder or .zip> [--mame <checkout>] [--android] [--icon <.ico>] [--redo]

Checks the ROM files, finds and lifts the game's code, and builds the program for the PC
it runs on (Windows with MinGW g++, or Linux with g++ and SDL2). --android also builds the
app (needs what tools/android/build_apk.py lists). Nothing else made from the game is needed.

  --mame   a MAME source checkout, for its sound DSP core and reference video chip (BSD-3).
           Default: mame-src next to this repository, or $MAME_SRC. If there is none, the
           commands to get the few files needed are printed.
  --redo   find and lift the code again, even if that was done before

Everything made from the ROMs goes in work/thegrid/ and the build folders, which git ignores.
Keep the results to your own devices.
"""
import argparse
import hashlib
import os
import shlex
import shutil
import subprocess
import sys
import time
import zipfile
import zlib

MAME_COMMIT = "a73f65ad9f576c5cf33709c2ce78edafa25f0491"
MAME_DIRS = ["src/devices/video", "src/devices/cpu/adsp2100"]
# size and CRC32, as MAME's midzeus.cpp lists them
ROMS = {
    "thegrid-12.u10": (0x100000, 0xeb6c2d54), "thegrid-12.u11": (0x100000, 0xb9b5f92b),
    "thegrid-12.u12": (0x100000, 0x2810c207), "thegrid-12.u13": (0x100000, 0x8b721848),
    "the_grid.u2": (0x400000, 0xe6a39ee9), "the_grid.u3": (0x400000, 0x40be7585),
    "the_grid.u4": (0x400000, 0x7a15c203),
    "the_grid.u18": (0x400000, 0x3a3460be), "the_grid.u19": (0x400000, 0xaf262d5b),
    "the_grid.u20": (0x400000, 0xe6ad1917), "the_grid.u21": (0x400000, 0x48c03f8e),
    "the_grid.u22": (0x400000, 0x84c3a8b6), "the_grid.u23": (0x400000, 0xf48ef409),
}
# what the function finder can't work out by itself in v1.2 (see tools/c3x/find_functions.py)
FIND = ["--table", "0x34CF4:145:3:1", "--entry", "2901F", "--entry", "38D69",
        "--inline", "2DB22:noret", "--inline", "2DB7C:calltab:33", "--inline", "2D292:noret",
        "--inline", "A49F14:noret", "--inline", "2CD6D:maybe:2", "--inline", "32701:fixed:3",
        "--pointers", "--gaps"]

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
WINDOWS = sys.platform == "win32"


def tool(*parts):
    return os.path.join(REPO, "tools", *parts)


def step(text):
    print("\n== %s" % text, flush=True)


def run(cmd):
    r = subprocess.run(cmd)
    if r.returncode:
        sys.exit("\nstopped: %s failed (%d)" % (os.path.basename(cmd[2] if cmd[0] == sys.executable else cmd[0]), r.returncode))


def python(*args):
    run([sys.executable, "-I", *args])


def check_roms(source, work):
    """The folder with the ROM files, all of them checked. A zip is unpacked into work/ first."""
    if os.path.isfile(source):
        if not zipfile.is_zipfile(source):
            sys.exit("not a folder or a .zip file: " + source)
        folder = os.path.join(work, "roms")
        os.makedirs(folder, exist_ok=True)
        for name in ROMS:                        # nothing left from an earlier zip may stand in for a missing file
            if os.path.isfile(os.path.join(folder, name)):
                os.remove(os.path.join(folder, name))
        with zipfile.ZipFile(source) as z:
            for info in z.infolist():
                name = os.path.basename(info.filename).lower()
                if name in ROMS and info.file_size == ROMS[name][0]:     # only the names we know, into our folder
                    with z.open(info) as f, open(os.path.join(folder, name), "wb") as out:
                        shutil.copyfileobj(f, out)
        source = folder
    elif not os.path.isdir(source):
        sys.exit("no such folder or file: " + source)
    bad = []
    for name, (size, crc) in ROMS.items():
        path = os.path.join(source, name)
        if not os.path.isfile(path):
            bad.append("missing:   " + name)
        elif os.path.getsize(path) != size:
            bad.append("wrong size: %s (%d bytes, should be %d)" % (name, os.path.getsize(path), size))
        else:
            with open(path, "rb") as f:
                if zlib.crc32(f.read()) != crc:
                    bad.append("different: %s (not the v1.2 file, or damaged)" % name)
    if bad:
        sys.exit("These ROM files of The Grid v1.2 aren't right:\n  " + "\n  ".join(bad))
    print("all %d files are right" % len(ROMS))
    return os.path.abspath(source)


def find_mame(given):
    for path in [given] if given else [os.environ.get("MAME_SRC"), os.path.join(REPO, "..", "mame-src")]:
        if path and os.path.isfile(os.path.join(path, "src", "devices", "video", "zeus2.cpp")) \
                and os.path.isfile(os.path.join(path, "src", "devices", "cpu", "adsp2100", "adsp2100.cpp")):
            return os.path.abspath(path)
    where = os.path.abspath(given or os.path.join(REPO, "..", "mame-src"))
    q = '"%s"' % where
    sys.exit("No MAME source found%s. These commands get the parts needed:\n"
             "  git clone --filter=blob:none --no-checkout https://github.com/mamedev/mame.git %s\n"
             "  git -C %s sparse-checkout set %s\n"
             "  git -C %s checkout %s" % (" in " + where if given else "", q, q, " ".join(MAME_DIRS), q, MAME_COMMIT))


def lift(roms, work, redo):
    """The lifted C code, made again when the program ROMs or the tools have changed."""
    image, functions, generated = (os.path.join(work, n) for n in ("maindata.bin", "functions", "generated"))
    h = hashlib.sha256(repr(FIND).encode())
    for name in sorted(ROMS)[-4:]:
        with open(os.path.join(roms, name), "rb") as f:
            h.update(f.read())
    for name in ("build_images.py", "c3x/find_functions.py", "c3x/flow.py", "c3x/decode.py", "c3x/lift.py",
                 "c3xdasm/main.cpp", "c3xdasm/tms320c3x_dasm.cpp"):
        with open(tool(*name.split("/")), "rb") as f:
            h.update(f.read())
    stamp, now = os.path.join(work, "lifted.txt"), h.hexdigest()
    if not redo and os.path.isfile(stamp) and open(stamp).read() == now:
        print("the lifted code is up to date")
    else:
        if os.path.isfile(stamp):
            os.remove(stamp)
        python(tool("build_images.py"), roms, work, "thegrid-12")
        dasm = os.path.join(work, "c3xdasm" + (".exe" if WINDOWS else ""))
        run(["g++", "-O2", "-std=c++17", "-o", dasm, tool("c3xdasm", "main.cpp"), tool("c3xdasm", "tms320c3x_dasm.cpp")]
            + (["-static"] if WINDOWS else []))
        listings = []
        for name, base, start, count in (("ram_image", "0", "0", 0x40000), ("rom_a40000", "A00000", "A40000", 0xC0000)):
            listings.append(os.path.join(work, name + ".dis"))
            with open(listings[-1], "w") as f:
                if subprocess.run([dasm, image, base, start, str(count)], stdout=f).returncode:
                    sys.exit("stopped: the disassembler failed")
        print("finding the game's functions, this takes a minute or two", flush=True)
        python(tool("c3x", "find_functions.py"), image, functions, "--listing", listings[0], "--listing", listings[1], *FIND)
        python(tool("c3x", "lift.py"), image, functions, generated)
        with open(stamp, "w") as f:
            f.write(now)
    return image, functions, generated


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("roms")
    ap.add_argument("--mame")
    ap.add_argument("--android", action="store_true")
    ap.add_argument("--icon")
    ap.add_argument("--redo", action="store_true")
    a = ap.parse_args()
    t0 = time.time()
    for name in ("g++", "gcc"):
        if not shutil.which(name):
            sys.exit(name + " not found: " + ("install MinGW-w64 (for example WinLibs) and put its bin folder in PATH" if WINDOWS
                                              else "install your system's C++ compiler (Ubuntu: sudo apt install g++)"))
    mame = find_mame(a.mame)
    work = os.path.join(REPO, "work", "thegrid")
    os.makedirs(work, exist_ok=True)

    step("Checking the ROM files")
    roms = check_roms(a.roms, work)
    step("Lifting the game's code")
    image, functions, generated = lift(roms, work, a.redo)
    step("Building the program")
    if WINDOWS:        # on Linux build_lifted_host.py compiles the lifted code itself
        python(tool("c3x", "lift.py"), image, functions, generated, "--compile")
    python(tool("c3x", "build_lifted_host.py"), mame, generated, *(["--icon", a.icon] if a.icon else []))
    build = os.path.join(REPO, "build" if WINDOWS else "build-linux")
    exe = os.path.join(build, "zeus2host_lifted" + (".exe" if WINDOWS else ""))
    save = os.path.join(build, "save")
    os.makedirs(save, exist_ok=True)
    args = [exe, roms, "--window", "--sound", roms, "--nvram", save, "--out", save, "--snap", "0", "--fast", "2350"]
    if WINDOWS:
        start = os.path.join(build, "play-the-grid.bat")
        with open(start, "w", encoding="utf-8") as f:
            f.write("@echo off\nchcp 65001 >nul\n" + subprocess.list2cmdline(args).replace("%", "%%") + ' %* 2> "' + os.path.join(save, "log.txt").replace("%", "%%") + '"\n'
                    "if errorlevel 1 pause\n")
    else:
        start = os.path.join(build, "play-the-grid.sh")
        with open(start, "w", encoding="utf-8") as f:
            f.write("#!/bin/sh\nexec " + " ".join(map(shlex.quote, args)) + ' "$@" 2> ' + shlex.quote(os.path.join(save, "log.txt")) + "\n")
        os.chmod(start, 0o755)
    if a.android:
        step("Building the Android app")
        python(tool("android", "build_apk.py"), mame, generated, "--roms", roms)
    print("\nDone in %d seconds. Start the game with:\n  %s" % (time.time() - t0, start))
    if a.android:
        print("The app, for your own devices only: %s\nStart it once, then copy the unzipped ROM files to Android/data/com.killersheaven.thegrid/files/."
              % os.path.join(REPO, "build-android", "thegrid.apk"))


if __name__ == "__main__":
    main()
