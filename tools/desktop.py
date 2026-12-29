"""Build the native player and its boot media."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tempfile
import zipfile

import firmware
import system
from paths import BUILD, ROOT

NATIVE = BUILD / "native"
DIST = ROOT / "dist"
MAC = sys.platform == "darwin"
WINDOWS = sys.platform == "win32"
BUNDLE = "Peka.app" if MAC else "Peka"
BINARY = "Contents/MacOS/Peka" if MAC else "Peka.exe" if WINDOWS else "Peka"


def media(symbols=False):
    firmware.build()
    compile_guest = system.guest_compiler()
    images = {"bios": firmware.BIOS}
    folder = BUILD / "symbols"
    if symbols:
        folder.mkdir(exist_ok=True)

    def compile_program(name, *files, **options):
        if symbols:
            path = folder / (name + ".lst")
            options["flags"] = (*options.get("flags", ()), "--listing", path)
            options["force"] = True
        image = compile_guest(name, *files, **options)
        images[name] = image
        return image

    system.build(compile_program, demo=True)
    index = {}
    for name, path in images.items():
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        index[digest] = name
        if symbols and name != "bios":
            # PekOS adds the app descriptor to the data section after d2cc.
            listing = folder / (name + ".lst")
            with listing.open("r+b") as stream:
                if stream.read(14) != b"# D2IR sha256 ":
                    raise ValueError(f"Unknown listing format: {listing}")
                stream.write(digest.encode("ascii"))
    (BUILD / "images.json").write_text(json.dumps(index, sort_keys=True), encoding="utf-8")


def cmake(*args):
    subprocess.run(["cmake", *args], cwd=ROOT, check=True)


def build(test):
    options = ["-DCMAKE_BUILD_TYPE=Release"]
    if MAC:
        options.append("-DCMAKE_OSX_DEPLOYMENT_TARGET=12.0")
    elif WINDOWS:
        vcpkg = os.environ.get("VCPKG_ROOT")
        if not vcpkg:
            raise SystemExit("Set VCPKG_ROOT and use the x64 Native Tools Command Prompt")
        options += ["-DVCPKG_TARGET_TRIPLET=x64-windows-static",
                    f"-DCMAKE_TOOLCHAIN_FILE={vcpkg}/scripts/buildsystems/vcpkg.cmake"]
    if not (NATIVE / "CMakeCache.txt").exists() and shutil.which("ninja"):
        options.extend(["-G", "Ninja"])
    cmake("-S", ROOT, "-B", NATIVE, *options)
    targets = ["Peka", "peka_check"] if test else ["Peka"]
    cmake("--build", NATIVE, "--config", "Release", "--parallel", "6", "--target", *targets)
    DIST.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=DIST) as directory:
        stage = Path(directory)
        cmake("--install", NATIVE, "--config", "Release", "--prefix", stage)
        bundle = stage / BUNDLE
        if MAC:
            subprocess.run(["codesign", "--force", "--sign", "-", bundle], check=True)
            subprocess.run(["codesign", "--verify", "--strict", bundle], check=True)
        if (DIST / BUNDLE).exists():
            (DIST / BUNDLE).rename(stage / "previous")
        try:
            bundle.rename(DIST / BUNDLE)
        except OSError:
            if (stage / "previous").exists():
                (stage / "previous").rename(DIST / BUNDLE)
            raise
    return DIST / BUNDLE / BINARY


def check(online):
    cli = DIST / BUNDLE / ("Peka-cli.exe" if WINDOWS else BINARY)
    subprocess.run([sys.executable, "-B", ROOT / "tests/developer.py", cli], check=True)
    name = "peka_check.exe" if WINDOWS else "peka_check"
    binary = NATIVE / name
    if not binary.exists():
        binary = NATIVE / "Release" / name
    resources = DIST / BUNDLE
    if MAC:
        resources /= "Contents/Resources"
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        shutil.copytree(resources, root, dirs_exist_ok=True)
        shutil.copy2(binary, root / name)
        shutil.copy2(firmware.KERNEL, root / "kernel.img")
        env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy")
        args = ["--online"] if online else []
        subprocess.run([root / name, *args], cwd=root, env=env, check=True, timeout=120)


def package():
    version = next(line.rsplit("=", 1)[1] for line in (NATIVE / "CMakeCache.txt").read_text(
        encoding="utf-8").splitlines() if line.startswith("CMAKE_PROJECT_VERSION:"))
    system_name = {"darwin": "macOS", "win32": "Windows"}.get(sys.platform, "Linux")
    machine = platform.machine().lower()
    arch = {"amd64": "x86_64", "aarch64": "arm64"}.get(machine, machine)
    output = DIST / f"Peka-Standalone-{version}-{system_name}-{arch}.zip"
    with zipfile.ZipFile(output, "w", zipfile.ZIP_DEFLATED) as archive:
        for path in sorted((DIST / BUNDLE).rglob("*")):
            if path.is_file():
                archive.write(path, path.relative_to(DIST))
    print(output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=["media", "symbols", "build", "run", "check", "package"])
    parser.add_argument("--reuse-media", action="store_true", help="Use boot media built for this revision")
    parser.add_argument("--online", action="store_true", help="Check PekOS and Dev on Pages")
    parser.add_argument("--check", action="store_true", help="Check the packaged application")
    args, launch = parser.parse_known_args()
    if args.command != "run" and launch:
        parser.error(f"unexpected arguments: {launch}")
    test = args.command == "check" or args.check or args.online
    if not args.reuse_media:
        media(args.command == "symbols")
        if test or args.command == "media":
            firmware.kernel()
    if args.command not in ("media", "symbols"):
        exe = build(test)
        if test:
            check(args.online)
        if args.command == "run":
            if WINDOWS and launch[:1] == ["shell"]:
                exe = exe.with_name("Peka-cli.exe")
            raise SystemExit(subprocess.call([exe, *launch]))
        if args.command == "package":
            package()
        else:
            print(exe)
