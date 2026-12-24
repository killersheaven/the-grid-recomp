"""Build the existing Grid v1.2 desktop host from a local ROM set and MAME."""

import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys


REPO = Path(__file__).resolve().parents[1]
TOOLS = REPO / "tools"
IMAGE_HASHES = {
    "maindata.bin": "eac02eaf4b3d6ad07952b17287cd49f03d059f1a97368c74a0b4d8d2bca98232",
    "bankeddata.bin": "1b8e993ec0f7e944a2a7bbb5f3406b2fd10d85dad7593e3312ad85c52fc22ee0",
}


def run(label, command, **kwargs):
    print(f"== {label}", flush=True)
    subprocess.run(command, check=True, **kwargs)


def python_tool(label, script, *args):
    run(label, [sys.executable, "-I", TOOLS / script, *args])


def build(args):
    work = args.work_dir
    work.mkdir(parents=True)
    images = work / "images"
    capture = work / "mame"
    capture.mkdir()
    generated = work / "generated"
    functions = work / "functions"
    program = images / "maindata.bin"
    python_tool("Prepare images", "build_images.py", args.rom_dir, images, "thegrid-12")
    for name, expected in IMAGE_HASHES.items():
        with (images / name).open("rb") as image:
            if hashlib.file_digest(image, "sha256").hexdigest() != expected:
                raise ValueError(f"{name} does not match the supported v1.2 set")

    env = dict(os.environ, ZCAP_OUT=str(capture), ZCAP_DUMP_AT="3000", ZCAP_LOG="0", ZCAP_SNAP="0")
    run("Capture RAM with MAME 0.289", [
        args.mame, "thegrid", "-rompath", args.mame_rompath, "-noreadconfig",
        "-video", "none", "-sound", "none", "-nothrottle", "-seconds_to_run", "55",
        "-autoboot_script", TOOLS / "mame" / "zeus2_capture.lua",
    ], cwd=capture, env=env)
    ram = capture / "ram_000000_03ffff.bin"
    if not ram.is_file() or ram.stat().st_size != 0x100000:
        raise ValueError(f"MAME did not write a complete RAM capture to {ram}")

    disasm = work / ("c3xdasm.exe" if sys.platform == "win32" else "c3xdasm")
    sources = TOOLS / "c3xdasm"
    run("Build disassembler", [
        "g++", "-O2", "-std=c++17", "-o", disasm,
        sources / "main.cpp", sources / "tms320c3x_dasm.cpp",
    ])
    ram_listing, rom_listing = work / "ram.dis", work / "rom.dis"
    with ram_listing.open("wb") as listing:
        run("Disassemble RAM image", [disasm, program, "0", "0", "0x40000"], stdout=listing)
    with rom_listing.open("wb") as listing:
        run("Disassemble ROM image", [disasm, program, "A00000", "A40000", "0xc0000"], stdout=listing)

    python_tool("Find functions", "c3x/find_functions.py", program, functions,
                "--ram", ram, "--listing", ram_listing, "--listing", rom_listing,
                "--entry", "2901F", "--entry", "38D69", "--table", "0x34CF4:145:3:1",
                "--pointers", "--gaps", "--inline", "2DB22:noret", "--inline", "2DB7C:calltab:33",
                "--inline", "2D292:noret", "--inline", "A49F14:noret",
                "--inline", "2CD6D:maybe:2", "--inline", "32701:fixed:3")
    compile_flags = ["--compile", "--jobs", "4"] if sys.platform == "win32" else []
    python_tool("Lift program", "c3x/lift.py", program, functions, generated, *compile_flags)
    python_tool("Build desktop host", "c3x/build_lifted_host.py", args.mame_src, generated)
    print(f"Images: {images}\nLifted sources: {generated}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rom_dir", help="directory containing the unzipped v1.2 ROM files")
    parser.add_argument("mame", help="path to the MAME 0.289 executable")
    parser.add_argument("mame_src", help="path to the pinned MAME source checkout")
    parser.add_argument("work_dir", help="new directory for local ROM-derived output")
    parser.add_argument("--mame-rompath", help="directory containing thegrid.zip or thegrid/ (default: parent of rom_dir)")
    args = parser.parse_args()
    args.rom_dir = Path(args.rom_dir).resolve()
    args.mame = Path(args.mame).resolve()
    args.mame_src = Path(args.mame_src).resolve()
    args.work_dir = Path(args.work_dir).resolve()
    args.mame_rompath = Path(args.mame_rompath).resolve() if args.mame_rompath else args.rom_dir.parent

    for tool in ("gcc", "g++"):
        if not shutil.which(tool):
            parser.error(f"{tool} must be on PATH")
    if not args.mame.is_file() or not (args.mame_src / "src" / "devices").is_dir():
        parser.error("provide a MAME executable and a MAME source checkout")
    if args.work_dir.exists():
        parser.error("work_dir already exists; choose a new directory for this build")
    try:
        build(args)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"build_grid_v12: {error}\n")


if __name__ == "__main__":
    main()
