"""Build zeus2host_lifted.exe using the lifted native TMS320C32 CPU blocks.

No MAME CPU core is generated or linked (only the Zeus 2 video device from
port_mame_zeus2.py is still temporary). Windows (MinGW g++) or Linux (g++);
on Linux the lifted C files are compiled here too, into build-linux/.

Usage:
  python -I tools/c3x/build_lifted_host.py <mame_src> <generated_dir>
"""
import argparse
import concurrent.futures
import glob
import os
import shutil
import subprocess
import sys


def run(cmd):
    print(">", " ".join(cmd), flush=True)
    for attempt in range(3):
        r = subprocess.run(cmd, stderr=subprocess.PIPE, text=True, errors="replace")
        sys.stderr.write(r.stderr)
        if r.returncode == 0:
            return
        if r.stderr.strip() and "internal compiler error" not in r.stderr:
            break
        # the same file compiles on the next try: suspect the PC, not the code
        print("*** COMPILER CRASH, trying again (%d)" % (attempt + 1), flush=True)
    sys.exit(r.returncode)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("mame_src")
    ap.add_argument("generated_dir")
    ap.add_argument("--icon", metavar="ICO", help="Windows: an .ico file to build into the program (game art, so not in the repo)")
    a = ap.parse_args()

    repo = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
    windows = sys.platform == "win32"
    chunks = sorted(glob.glob(os.path.join(a.generated_dir, "c3x_chunk_*.c")))
    dispatch = os.path.join(a.generated_dir, "c3x_dispatch.c")
    header = os.path.join(a.generated_dir, "c3x_lifted.h")
    if not chunks or not os.path.isfile(dispatch) or not os.path.isfile(header):
        ap.error(f"no complete lifted C source set in {a.generated_dir}; run tools/c3x/lift.py first")
    chunks.append(dispatch)
    if windows:
        header_time = os.path.getmtime(header)
        lifted_objs = [
            os.path.join(a.generated_dir, "obj", os.path.basename(c)[:-2] + ".o")
            for c in chunks
        ]
        for source, obj in zip(chunks, lifted_objs):
            if not os.path.isfile(obj) or os.path.getmtime(obj) < max(header_time, os.path.getmtime(source)):
                ap.error(f"missing or stale lifted object {obj}; rerun tools/c3x/lift.py with --compile")

    build = os.path.join(repo, "build" if windows else "build-linux")
    exe = ".exe" if windows else ""
    gen_dir = os.path.join(build, "gen")
    obj_dir = os.path.join(build, "obj_lifted")
    os.makedirs(gen_dir, exist_ok=True)
    os.makedirs(obj_dir, exist_ok=True)

    # Generate Zeus 2 video device only (no port_mame_core.py / no tms320c3x.cpp)
    run([sys.executable, "-I", os.path.join(repo, "tools", "c3x", "port_mame_zeus2.py"),
         a.mame_src, gen_dir])
    # the sound board's DSP core
    run([sys.executable, "-I", os.path.join(repo, "tools", "dcs", "port_mame_adsp.py"),
         a.mame_src, gen_dir])

    cxx = [
        "g++", "-std=c++20", "-O2", "-DZEUS2_LIFTED_CPU",
        "-I" + os.path.join(repo, "host"),
        "-I" + os.path.join(repo, "runtime"),
        "-I" + gen_dir,
        "-I" + a.generated_dir,
    ]

    # outside Windows the window, sound and gamepad are SDL2's
    front, sdl_libs = ("frontend_win32", []) if windows else ("frontend_sdl", [])
    if not windows:
        r = subprocess.run(["pkg-config", "--cflags", "--libs", "sdl2"], capture_output=True, text=True) \
            if shutil.which("pkg-config") else None
        if r and r.returncode == 0:
            flags = r.stdout.split()
            cxx += ["-DHOST_SDL"] + [f for f in flags if not f.startswith(("-l", "-L"))]
            sdl_libs = [f for f in flags if f.startswith(("-l", "-L"))]
        else:
            print("SDL2 not found (Ubuntu: sudo apt install libsdl2-dev pkg-config): no window or live sound", flush=True)

    sources = [
        (os.path.join(gen_dir, "zeus2.cpp"), os.path.join(obj_dir, "zeus2.o")),
        (os.path.join(gen_dir, "adsp2100.cpp"), os.path.join(obj_dir, "adsp2100.o")),
        (os.path.join(repo, "host", "dcs2.cpp"), os.path.join(obj_dir, "dcs2.o")),
        (os.path.join(repo, "host", "lifted_cpu.cpp"), os.path.join(obj_dir, "lifted_cpu.o")),
        (os.path.join(repo, "runtime", "zeus2_video.cpp"), os.path.join(obj_dir, "zeus2_video.o")),
        (os.path.join(repo, "host", "c3x_float.cpp"), os.path.join(obj_dir, "c3x_float.o")),
        (os.path.join(repo, "host", "board.cpp"), os.path.join(obj_dir, "board.o")),
        (os.path.join(repo, "host", "controls.cpp"), os.path.join(obj_dir, "controls.o")),
        (os.path.join(repo, "host", "menu.cpp"), os.path.join(obj_dir, "menu.o")),
        (os.path.join(repo, "host", "audio_out.cpp"), os.path.join(obj_dir, "audio_out.o")),
        (os.path.join(repo, "host", "main.cpp"), os.path.join(obj_dir, "main.o")),
        (os.path.join(repo, "host", front + ".cpp"), os.path.join(obj_dir, front + ".o")),
    ]
    # sys.exit in a worker comes back out of map() here
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        # the drawing code is the hot loop: -O3 there (no CPU-specific flags)
        list(pool.map(lambda so: run(cxx + (["-O3"] if so[0].endswith("zeus2_video.cpp") else [])
                                     + ["-c", so[0], "-o", so[1]]), sources))

    if not windows:
        # the same flags as lift.py --compile, into this build's own folder
        chunk_dir = os.path.join(obj_dir, "lifted")
        os.makedirs(chunk_dir, exist_ok=True)
        lifted_objs = [os.path.join(chunk_dir, os.path.basename(c)[:-2] + ".o") for c in chunks]
        with concurrent.futures.ThreadPoolExecutor(8) as pool:
            list(pool.map(lambda co: run(["gcc", "-O2", "-std=c11", "-Wno-unused-parameter",
                                          "-I" + os.path.join(repo, "runtime"), "-I" + a.generated_dir,
                                          "-c", co[0], "-o", co[1]]), zip(chunks, lifted_objs)))
    out_exe = os.path.join(build, "zeus2host_lifted" + exe)
    libs = ["-lgdi32", "-luser32", "-lwinmm", "-static"] if windows else sdl_libs + ["-lpthread"]
    icon = []
    if a.icon and windows:
        rc = os.path.join(obj_dir, "icon.rc")
        with open(rc, "w") as f:
            f.write('1 ICON "%s"\n' % os.path.abspath(a.icon).replace("\\", "/"))
        icon = [os.path.join(obj_dir, "icon.res.o")]
        run(["windres", "-O", "coff", rc, icon[0]])
    link = ["g++", "-o", out_exe] + [o for _, o in sources] + icon + lifted_objs + libs
    run(link)
    replay = os.path.join(build, "zeus2_replay" + exe)
    run(cxx + [os.path.join(repo, "host", "zeus2_replay.cpp"), os.path.join(obj_dir, "zeus2.o"),
               os.path.join(obj_dir, "c3x_float.o"), os.path.join(obj_dir, "zeus2_video.o"), "-o", replay]
        + (["-static"] if windows else ["-lpthread"]))
    print("built", out_exe, replay)


if __name__ == "__main__":
    main()
