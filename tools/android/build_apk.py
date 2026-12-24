"""Build The Grid's Android app (.apk) on a PC, from lifted code made from your own ROMs.

The app holds code made from your ROM set, so it's for your own devices only. The ROMs
themselves are not put in it: they are copied to the device (README.md, "Android").
SDL2 comes from third_party/ in this repo. No Gradle: aapt2, javac, d8 and apksigner.

Usage:
  python -I tools/android/build_apk.py <mame_src> <generated_dir> --roms <rom_dir> [--abi arm64-v8a ...] [--tests]

  <mame_src>       the pinned MAME checkout (sound DSP core and the reference video chip)
  <generated_dir>  the C files written by tools/c3x/lift.py
  --roms           your unzipped v1.2 ROM files: the app's icon is the game's logo, made here by
                   running the PC build (tools/c3x/build_lifted_host.py) for a few seconds.
                   Without it the app gets a plain drawn icon. No ROM is put in the app.
  --abi            default arm64-v8a (phones and handhelds); x86_64 is for emulators
  --tests          also build zeus2_replay and a windowless zeus2host as command line
                   programs, to run with adb shell

Needs CMake, Ninja, a JDK 17 or newer, and the Android SDK (ANDROID_HOME, or Android
Studio's usual folder) with an NDK, build-tools and a platform. Output: build-android/thegrid.apk
"""
import argparse
import concurrent.futures
import glob
import hashlib
import os
import shutil
import subprocess
import sys
import tarfile
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_icon

SDL = "SDL2-2.30.9"
SDL_SHA256 = "24b574f71c87a763f50704bbb630cbe38298d544a1f890f099a4696b1d6beba4"
MIN_API = 24
TRIPLE = {"arm64-v8a": "aarch64-linux-android", "x86_64": "x86_64-linux-android"}
WIN = sys.platform == "win32"


def run(cmd, tries=1, **kw):
    for attempt in range(tries):
        r = subprocess.run(cmd, stderr=subprocess.PIPE, text=True, errors="replace", **kw)
        if r.stderr.strip():
            sys.stderr.write(r.stderr)
        if r.returncode == 0:
            return
        # an error in the code reads "error:"; anything else may be the PC, so try once more
        if "error:" in r.stderr and "PLEASE submit a bug report" not in r.stderr:
            break
        print("*** failed (exit %d), attempt %d of %d: %s" % (r.returncode, attempt + 1, tries, cmd[-1]), flush=True)
    sys.exit("failed: " + " ".join(cmd))


def newest(pattern):
    found = [p for p in glob.glob(pattern) if os.path.isdir(p)]
    key = lambda p: [int(x) if x.isdigit() else 0 for x in os.path.basename(p).replace("android-", "").split(".")]
    if not found:
        sys.exit("not found in the Android SDK: " + pattern)
    return max(found, key=key)


def find_sdk():
    for p in (os.environ.get("ANDROID_HOME"), os.environ.get("ANDROID_SDK_ROOT"),
              os.path.join(os.environ.get("LOCALAPPDATA", ""), "Android", "Sdk"), os.path.expanduser("~/Android/Sdk")):
        if p and os.path.isdir(os.path.join(p, "ndk")):
            return p
    sys.exit("no Android SDK with an NDK found: set ANDROID_HOME")


def sdl_source(repo, build):
    src = os.path.join(build, SDL)
    if not os.path.isfile(os.path.join(src, "CMakeLists.txt")):
        tgz = os.path.join(repo, "third_party", SDL + ".tar.gz")
        with open(tgz, "rb") as f:
            if hashlib.sha256(f.read()).hexdigest() != SDL_SHA256:
                sys.exit("damaged file: " + tgz)
        with tarfile.open(tgz) as t:
            t.extractall(build, filter="data")
    return src


def build_native(a, repo, build, ndk, abi):
    """libSDL2.so and libmain.so for one CPU type (and the test programs)."""
    host = "windows-x86_64" if WIN else "darwin-x86_64" if sys.platform == "darwin" else "linux-x86_64"
    llvm = os.path.join(ndk, "toolchains", "llvm", "prebuilt", host, "bin")
    exe = ".exe" if WIN else ""
    target = "--target=%s%d" % (TRIPLE[abi], MIN_API)
    clang, clangxx = [os.path.join(llvm, "clang" + exe), target], [os.path.join(llvm, "clang++" + exe), target]
    out = os.path.join(build, abi)
    sdl_dir = os.path.join(out, "sdl")
    os.makedirs(sdl_dir, exist_ok=True)

    src = sdl_source(repo, build)
    if not os.path.isfile(os.path.join(sdl_dir, "libSDL2.so")):
        print("== SDL2 for", abi, flush=True)
        with open(os.path.join(sdl_dir, "build.log"), "w") as log:
            run(["cmake", "-S", src, "-B", sdl_dir, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
                 "-DCMAKE_TOOLCHAIN_FILE=" + os.path.join(ndk, "build", "cmake", "android.toolchain.cmake").replace("\\", "/"),
                 "-DANDROID_ABI=" + abi, "-DANDROID_PLATFORM=android-%d" % MIN_API,
                 "-DSDL_STATIC=OFF", "-DSDL_SHARED=ON", "-DSDL_TEST=OFF"], stdout=log)
            run(["cmake", "--build", sdl_dir], tries=3, stdout=log)

    print("== the game for", abi, flush=True)
    gen = os.path.join(build, "gen")
    # The same pictures and sound as the PC build, bit for bit: no fused multiply-adds, and
    # plain char signed as on x86 (it's unsigned on ARM).
    exact = ["-O2", "-fPIC", "-ffp-contract=off", "-fsigned-char"]
    cxx = clangxx + exact + ["-std=c++20", "-DZEUS2_LIFTED_CPU", "-Wno-unknown-warning-option",
                             "-I" + os.path.join(repo, "host"), "-I" + os.path.join(repo, "runtime"),
                             "-I" + gen, "-I" + a.generated_dir]
    sdl = ["-DHOST_SDL", "-I" + os.path.join(src, "include")]
    obj = os.path.join(out, "obj")
    os.makedirs(obj, exist_ok=True)
    H, R = os.path.join(repo, "host"), os.path.join(repo, "runtime")
    o = lambda name: os.path.join(obj, name + ".o")
    jobs = []
    core = []
    for d, name in ((gen, "zeus2"), (gen, "adsp2100"), (H, "dcs2"), (H, "lifted_cpu"), (R, "zeus2_video"), (R, "grid_text"),
                    (H, "c3x_float"), (H, "board"), (H, "controls"), (H, "menu"), (H, "title_text"), (H, "touch"), (H, "main")):
        opt = ["-O3"] if name == "zeus2_video" else []
        jobs.append(cxx + opt + ["-c", os.path.join(d, name + ".cpp"), "-o", o(name)])
        core.append(o(name))
    for name in ("audio_out", "frontend_sdl"):
        jobs.append(cxx + sdl + ["-c", os.path.join(H, name + ".cpp"), "-o", o(name)])
        if a.tests:
            jobs.append(cxx + ["-c", os.path.join(H, name + ".cpp"), "-o", o(name + "_none")])
    if a.tests:
        jobs.append(cxx + ["-c", os.path.join(H, "zeus2_replay.cpp"), "-o", o("zeus2_replay")])
    chunks = sorted(glob.glob(os.path.join(a.generated_dir, "c3x_*.c")))
    if not chunks:
        sys.exit("no lifted code (c3x_*.c, from tools/c3x/lift.py) in " + a.generated_dir)
    for c in chunks:
        name = os.path.basename(c)[:-2]
        jobs.append(clang + exact + ["-std=c11", "-I" + R, "-I" + a.generated_dir, "-c", c, "-o", o(name)])
        core.append(o(name))
    with concurrent.futures.ThreadPoolExecutor(min(8, os.cpu_count() or 4)) as pool:
        list(pool.map(lambda j: run(j, tries=3), jobs))

    link = clangxx + ["-static-libstdc++", "-Wl,--no-undefined", "-Wl,-z,max-page-size=16384"]
    libs = os.path.join(out, "lib")
    os.makedirs(libs, exist_ok=True)
    run(link + ["-shared", "-Wl,-soname,libmain.so"] + core + [o("audio_out"), o("frontend_sdl")]
        + ["-L" + sdl_dir, "-lSDL2", "-llog", "-o", os.path.join(libs, "libmain.so")])
    shutil.copyfile(os.path.join(sdl_dir, "libSDL2.so"), os.path.join(libs, "libSDL2.so"))
    for name in ("libmain.so", "libSDL2.so"):
        run([os.path.join(llvm, "llvm-strip" + exe), "--strip-unneeded", os.path.join(libs, name)])
    if a.tests:
        run(link + core + [o("audio_out_none"), o("frontend_sdl_none"), "-o", os.path.join(out, "zeus2host_lifted")])
        run(link + [o("zeus2_replay"), o("zeus2"), o("c3x_float"), o("zeus2_video"), o("grid_text"), "-o", os.path.join(out, "zeus2_replay")])
    return libs


def find_java(name):
    exe = name + (".exe" if WIN else "")
    home = os.environ.get("JAVA_HOME")
    if home and os.path.isfile(os.path.join(home, "bin", exe)):
        return os.path.join(home, "bin", exe)
    p = shutil.which(name)
    return p or sys.exit(name + " not found: install a JDK 17 or newer, or set JAVA_HOME")


def package(repo, build, sdk, libs, roms):
    print("== the app", flush=True)
    here = os.path.join(repo, "tools", "android")
    bt, platform = newest(os.path.join(sdk, "build-tools", "*")), newest(os.path.join(sdk, "platforms", "android-*"))
    jar = os.path.join(platform, "android.jar")
    api = os.path.basename(platform).split("-")[1].split(".")[0]
    tool = lambda n: os.path.join(bt, n + (".exe" if WIN else ""))
    javac = find_java("javac")
    java = os.path.join(os.path.dirname(javac), "java" + (".exe" if WIN else ""))
    work = os.path.join(build, "app")
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(os.path.join(work, "dex"))

    sources = glob.glob(os.path.join(build, SDL, "android-project", "app", "src", "main", "java", "**", "*.java"), recursive=True) \
        + glob.glob(os.path.join(here, "java", "**", "*.java"), recursive=True)
    classes = os.path.join(work, "classes")
    run([javac, "-nowarn", "-Xlint:-options", "-source", "8", "-target", "8", "-encoding", "UTF-8",
         "-classpath", jar, "-d", classes] + sources)
    run([java, "-cp", os.path.join(bt, "lib", "d8.jar"), "com.android.tools.r8.D8", "--release", "--min-api", str(MIN_API),
         "--lib", jar, "--output", os.path.join(work, "dex")]
        + glob.glob(os.path.join(classes, "**", "*.class"), recursive=True))

    res, base = os.path.join(work, "res.zip"), os.path.join(work, "base.apk")
    run([tool("aapt2"), "compile", "--dir", os.path.join(here, "res"), "-o", res])
    with open(os.path.join(here, "AndroidManifest.xml"), encoding="utf-8") as f:
        manifest = f.read()
    resources = [res]
    if roms:
        host = os.path.join(repo, "build", "zeus2host_lifted.exe") if WIN else os.path.join(repo, "build-linux", "zeus2host_lifted")
        if not os.path.isfile(host):
            sys.exit("--roms needs the PC build first (tools/c3x/build_lifted_host.py): " + host)
        icons = os.path.join(build, "icon", "res")
        make_icon.make(host, roms, os.path.join(build, "icon", "run"), icons)
        resources.append(os.path.join(work, "icons.zip"))
        run([tool("aapt2"), "compile", "--dir", icons, "-o", resources[-1]])
        manifest = manifest.replace("@drawable/icon", "@mipmap/ic_launcher")
    manifest_path = os.path.join(work, "AndroidManifest.xml")
    with open(manifest_path, "w", encoding="utf-8") as f:
        f.write(manifest)
    # target 34: later targets change how full-screen apps are laid out, which SDL 2.30 predates
    run([tool("aapt2"), "link", "-o", base, "-I", jar, "--manifest", manifest_path,
         "--min-sdk-version", str(MIN_API), "--target-sdk-version", str(min(34, int(api)))] + resources)
    with zipfile.ZipFile(base, "a", zipfile.ZIP_DEFLATED) as z:
        z.write(os.path.join(work, "dex", "classes.dex"), "classes.dex")
        for abi, d in libs.items():
            for name in ("libmain.so", "libSDL2.so"):
                z.write(os.path.join(d, name), "lib/%s/%s" % (abi, name))
    aligned, apk = os.path.join(work, "aligned.apk"), os.path.join(build, "thegrid.apk")
    run([tool("zipalign"), "-f", "-p", "4", base, aligned])

    # Android's usual debug key, made here if the PC has none yet. Keep it: an update signed
    # with another key only installs after removing the app, and that deletes its folder.
    keys = os.path.join(os.path.expanduser("~"), ".android", "debug.keystore")
    if not os.path.isfile(keys):
        os.makedirs(os.path.dirname(keys), exist_ok=True)
        run([find_java("keytool"), "-genkeypair", "-keystore", keys, "-alias", "androiddebugkey", "-keyalg", "RSA",
             "-keysize", "2048", "-validity", "10000", "-storepass", "android", "-keypass", "android",
             "-dname", "CN=Android Debug,O=Android,C=US"])
    signer = [java, "-jar", os.path.join(bt, "lib", "apksigner.jar")]
    run(signer + ["sign", "--ks", keys, "--ks-key-alias", "androiddebugkey", "--ks-pass", "pass:android",
                  "--key-pass", "pass:android", "--out", apk, aligned])
    run(signer + ["verify", apk])
    print("built %s (%d bytes)" % (apk, os.path.getsize(apk)))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("mame_src")
    ap.add_argument("generated_dir")
    ap.add_argument("--roms")
    ap.add_argument("--abi", nargs="+", default=["arm64-v8a"], choices=sorted(TRIPLE))
    ap.add_argument("--tests", action="store_true")
    a = ap.parse_args()
    repo = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
    build = os.path.join(repo, "build-android")
    gen = os.path.join(build, "gen")
    os.makedirs(gen, exist_ok=True)
    sdk = find_sdk()
    ndk = newest(os.path.join(sdk, "ndk", "*"))
    run([sys.executable, "-I", os.path.join(repo, "tools", "c3x", "port_mame_zeus2.py"), a.mame_src, gen])
    run([sys.executable, "-I", os.path.join(repo, "tools", "dcs", "port_mame_adsp.py"), a.mame_src, gen])
    libs = {abi: build_native(a, repo, build, ndk, abi) for abi in a.abi}
    package(repo, build, sdk, libs, a.roms)


if __name__ == "__main__":
    main()
