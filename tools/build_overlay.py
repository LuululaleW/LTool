"""Compile overlay-java with javac + D8 and embed the DEX in overlay_dex.hpp."""
from pathlib import Path
import argparse
import os
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def find_sdk(explicit):
    for value in (explicit, os.environ.get("ANDROID_HOME"), os.environ.get("ANDROID_SDK_ROOT")):
        if not value:
            continue
        candidate = Path(value).expanduser()
        if candidate.is_dir():
            return candidate.resolve()
    raise RuntimeError("Android SDK not found; pass --sdk or set ANDROID_HOME/ANDROID_SDK_ROOT")


def tool_paths(sdk):
    jars = sorted((sdk / "platforms").glob("android-*/android.jar"))
    if not jars:
        raise RuntimeError("Android SDK platform android.jar is required; pass --sdk")
    android = max(jars, key=lambda f: int(re.search(r"android-(\d+)", str(f)).group(1)))
    d8s = sorted((sdk / "build-tools").glob("*/lib/d8.jar"))
    if not d8s:
        raise RuntimeError("Android SDK D8 is required; pass --sdk")
    d8 = max(d8s, key=lambda f: tuple(int(v) for v in re.findall(r"\d+", f.parent.parent.name)))
    javac = shutil.which("javac")
    java = shutil.which("java")
    if not javac or not java:
        raise RuntimeError("JDK javac and java must be on PATH")
    return android, d8, javac, java


def build_overlay(sdk):
    android, d8, javac, java = tool_paths(sdk)
    classes = ROOT / "build/overlay/classes"
    dex = ROOT / "build/overlay/dex"
    classes.mkdir(parents=True, exist_ok=True)
    dex.mkdir(parents=True, exist_ok=True)
    sources = [str(f) for f in (ROOT / "overlay-java").rglob("*.java")]
    if not sources:
        raise RuntimeError("overlay-java has no .java sources")
    subprocess.run([javac, "--release", "8", "-encoding", "UTF-8", "-cp", str(android),
                    "-d", str(classes)] + sources, check=True)
    subprocess.run([java, "-cp", str(d8), "com.android.tools.r8.D8", "--release",
                    "--min-api", "26", "--lib", str(android), "--output", str(dex)] +
                   [str(f) for f in classes.rglob("*.class")], check=True)
    blob = (dex / "classes.dex").read_bytes()
    assert blob.startswith(b"dex\n")
    generated = ROOT / "app/src/main/jni/Menu/generated"
    generated.mkdir(parents=True, exist_ok=True)
    lines = ["#pragma once", "#include <cstddef>",
             "alignas(8) static const unsigned char kOverlayDex[] = {"]
    lines += [",".join("0x%02x" % v for v in blob[i:i + 16]) + "," for i in range(0, len(blob), 16)]
    lines.append("};")
    (generated / "overlay_dex.hpp").write_bytes(("\n".join(lines) + "\n").encode())


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--sdk", type=Path)
    args = parser.parse_args()
    try:
        build_overlay(find_sdk(args.sdk))
    except (RuntimeError, subprocess.CalledProcessError) as error:
        sys.exit(f"overlay build failed: {error}")


if __name__ == "__main__":
    main()
