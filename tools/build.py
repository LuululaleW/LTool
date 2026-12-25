#!/usr/bin/env python3
"""LibTool Classic build orchestrator: native -> overlay -> package -> verify.

Native and overlay steps need the Android NDK / SDK; check and test run anywhere.
"""
from pathlib import Path
import argparse
import os
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
JNI = ROOT / "app" / "src" / "main" / "jni"
LOADER = ROOT / "zygisk-loader"
ARTIFACTS = ROOT / "artifacts"
BUILD = ROOT / "build" / "native"
TOOLS = ROOT / "tools"

MODULE_REQUIRED = [
    "module.prop", "CHANGELOG.md", "action.sh", "configure.sh", "customize.sh",
    "zygisk-provider.sh", "targets.txt", "delay.txt",
    "webroot/index.html", "webroot/style.css", "webroot/app.js", "webroot/ksu.js",
    "webui/KsuWebUI.apk", "webui/app-labels.dex", "webui/UPSTREAM.txt",
    "licenses/KsuWebUI-GPL-3.0.txt", "META-INF/com/google/android/update-binary",
    "META-INF/com/google/android/updater-script",
]
THIRD_PARTY = {"Frida", "imgui", "asmjit", "Dobby", "KittyMemory", "json", "xdl", "vendor"}


def run(command, cwd=None, env=None):
    printable = " ".join(str(part) for part in command)
    print(f"+ {printable}")
    subprocess.run([str(part) for part in command], cwd=cwd, env=env, check=True)


def find_ndk(explicit):
    for value in (explicit, os.environ.get("ANDROID_NDK_HOME"), os.environ.get("ANDROID_NDK_ROOT")):
        if not value:
            continue
        candidate = Path(value).expanduser()
        if any((candidate / name).is_file() for name in ("ndk-build", "ndk-build.cmd")):
            return candidate.resolve()
        raise SystemExit(f"Not an NDK directory: {candidate}")
    for parent in (os.environ.get("ANDROID_HOME"), os.environ.get("ANDROID_SDK_ROOT")):
        if parent and (Path(parent) / "ndk").is_dir():
            for candidate in sorted((Path(parent) / "ndk").iterdir(), reverse=True):
                if (candidate / "ndk-build").is_file():
                    return candidate.resolve()
    return None


def find_sdk(explicit):
    for value in (explicit, os.environ.get("ANDROID_HOME"), os.environ.get("ANDROID_SDK_ROOT")):
        if value and Path(value).expanduser().is_dir():
            return Path(value).expanduser().resolve()
    return None


def ndk_build(ndk, project, build_script, obj_name, libs_out):
    binary = ndk / ("ndk-build.cmd" if os.name == "nt" else "ndk-build")
    env = os.environ.copy()
    env.pop("APP_PROJECT_PATH", None)
    env.update({
        "NDK_PROJECT_PATH": "null",
        "APP_BUILD_SCRIPT": str(build_script),
        "NDK_APPLICATION_MK": str(project / "Application.mk"),
        "NDK_OUT": str(BUILD / obj_name),
        "NDK_LIBS_OUT": str(libs_out),
    })
    run([
        binary, "-j", str(os.cpu_count() or 2),
        "NDK_PROJECT_PATH=null",
        f"APP_BUILD_SCRIPT={build_script}",
        f"NDK_APPLICATION_MK={project / 'Application.mk'}",
        f"NDK_OUT={BUILD / obj_name}",
        f"NDK_LIBS_OUT={libs_out}",
    ], cwd=project, env=env)


def copy_artifact(source, target):
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, target)
    print(f"artifact {target.relative_to(ROOT)} <- {source.relative_to(ROOT)}")


def cmd_native(args):
    ndk = find_ndk(args.ndk)
    if not ndk:
        raise SystemExit("NDK not found: set ANDROID_NDK_HOME/ANDROID_NDK_ROOT or pass --ndk")
    tool_libs = BUILD / "tool-libs"
    ndk_build(ndk, JNI, JNI / "Android.mk", "tool-obj", tool_libs)
    copy_artifact(tool_libs / "arm64-v8a" / "libTool.so", ARTIFACTS / "arm64-v8a" / "libTool.so")
    loader_libs = BUILD / "loader-libs"
    ndk_build(ndk, LOADER, LOADER / "Loader.mk", "loader-obj", loader_libs)
    for abi in ("arm64-v8a", "x86_64"):
        copy_artifact(loader_libs / abi / "libLoader.so", ARTIFACTS / "zygisk" / abi / "libLoader.so")


def cmd_overlay(args):
    header = JNI / "Menu" / "generated" / "overlay_dex.hpp"
    sources = list((ROOT / "overlay-java").rglob("*.java"))
    newest = max((source.stat().st_mtime for source in sources), default=0)
    if header.is_file() and header.stat().st_mtime >= newest:
        print("overlay: up to date")
        return
    sdk = find_sdk(args.sdk)
    if not sdk or not shutil.which("javac") or not shutil.which("java"):
        if header.is_file():
            print("overlay: skip (SDK or JDK missing, keeping existing overlay_dex.hpp)")
            return
        raise SystemExit("overlay: SDK/JDK missing and overlay_dex.hpp does not exist")
    command = [sys.executable, TOOLS / "build_overlay.py", "--sdk", sdk]
    run(command)


def cmd_package(args):
    ndk = find_ndk(args.ndk) if (args.ndk or os.environ.get("ANDROID_NDK_HOME") or
                                 os.environ.get("ANDROID_NDK_ROOT")) else None
    command = [sys.executable, TOOLS / "package_zygisk.py"]
    if ndk:
        command += ["--ndk", ndk]
    run(command)


def cmd_source(args):
    command = [sys.executable, TOOLS / "package_source.py"]
    if args.module:
        command += ["--module", args.module]
    run(command)


def check(condition, label, detail=""):
    print(f"[{'PASS' if condition else 'FAIL'}] {label}" + (f" — {detail}" if detail else ""))
    return 1 if not condition else 0


def cmd_check(args):
    sys.path.insert(0, str(TOOLS))
    import package_zygisk as package

    failures = 0
    properties = package.module_properties()
    version = properties.get("version", "")
    version_code = properties.get("versionCode", "")
    failures += check(bool(version) and version_code.isdigit(), "module.prop version fields",
                      f"{version}/{version_code}")

    gradle = (ROOT / "app/build.gradle").read_text(encoding="utf-8")
    gradle_version = re.search(r'versionName\s+"([^"]+)"', gradle)
    gradle_code = re.search(r"versionCode\s+(\d+)", gradle)
    abi_filters = re.search(r"abiFilters\s+([^\n]+)", gradle)
    failures += check(bool(gradle_version and gradle_version.group(1) == version),
                      "Gradle versionName matches module.prop",
                      gradle_version.group(1) if gradle_version else "missing")
    failures += check(bool(gradle_code and gradle_code.group(1) == version_code),
                      "Gradle versionCode matches module.prop",
                      gradle_code.group(1) if gradle_code else "missing")
    abi_text = abi_filters.group(1) if abi_filters else ""
    failures += check("arm64-v8a" in abi_text and "armeabi" not in abi_text and "'x86'" not in abi_text,
                      "Gradle abiFilters is arm64-v8a only", abi_text.strip())

    for rel in MODULE_REQUIRED:
        failures += check((ROOT / "module" / rel).is_file(), f"module file {rel}")

    stale = []
    for path, pattern in [(JNI / "Main.cpp", "LibTool AI"),
                          (ROOT / "module/customize.sh", "LibTool AI"),
                          (ROOT / "module/action.sh", "LibTool AI")]:
        if pattern in path.read_text(encoding="utf-8", errors="replace"):
            stale.append(str(path.relative_to(ROOT)))
    failures += check(not stale, "no stale LibTool AI product strings", ", ".join(stale))

    for rel in ("README.txt", "MODULE_SETUP.txt"):
        failures += check("LibTool Classic" in (ROOT / rel).read_text(encoding="utf-8", errors="replace"),
                          f"{rel} describes LibTool Classic")

    leftovers = []
    for path in JNI.rglob("*"):
        if not path.is_file() or path.suffix not in {".cpp", ".c", ".h", ".hpp"}:
            continue
        if any(part in THIRD_PARTY for part in path.relative_to(JNI).parts):
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        if re.search(r"\bAI::|namespace AI\b|Tool/AI|#include \"AI/", text):
            leftovers.append(str(path.relative_to(ROOT)))
    failures += check(not leftovers, "native tree free of Tool/AI references", ", ".join(leftovers))

    makefile = (JNI / "Android.mk").read_text(encoding="utf-8")
    joined = re.sub(r"\\\r?\n", " ", makefile)
    match = re.search(r"LOCAL_SRC_FILES\s*:=\s*([^\n]+)", joined)
    sources = match.group(1).split() if match else []
    missing = [rel for rel in sources if not (JNI / rel).is_file()]
    failures += check(bool(sources) and not missing, "Android.mk sources all exist",
                      f"{len(sources)} files" if not missing else ", ".join(missing))
    failures += check(not any(rel.startswith("Tool/AI/") for rel in sources),
                      "Android.mk uses Tool/Core sources")

    for abi, machine in (("arm64-v8a", 183), ("x86_64", 62)):
        path = next((candidate for candidate in (
            ARTIFACTS / "zygisk" / abi / "libLoader.so",
            LOADER / "build/libs" / abi / "libLoader.so") if candidate.is_file()), None)
        if path is None:
            failures += check(False, f"loader exists for {abi}",
                              "build native first or keep zygisk-loader/build/libs")
            continue
        failures += check(True, f"loader exists {path.relative_to(ROOT)}")
        failures += check_elf(path, machine, "zygisk_module_entry", package)

    payload = ROOT / "artifacts/arm64-v8a/libTool.so"
    if payload.is_file():
        failures += check_elf(payload, 183, "JNI_OnLoad", package)
    else:
        print("[SKIP] payload artifacts/arm64-v8a/libTool.so not built yet (needs NDK)")

    header = JNI / "Menu/generated/overlay_dex.hpp"
    failures += check(header.is_file() and header.read_text(errors="replace").startswith("#pragma once"),
                      "overlay_dex.hpp present")

    if shutil.which("sh"):
        for script in sorted((ROOT / "module").glob("*.sh")):
            result = subprocess.run(["sh", "-n", str(script)], capture_output=True, text=True)
            failures += check(result.returncode == 0, f"sh -n {script.relative_to(ROOT)}",
                              result.stderr.strip())

    print(f"check: {failures} failure(s)")
    return 1 if failures else 0


def check_elf(path, machine, symbol, package):
    data = path.read_bytes()
    try:
        package.elf(data, machine)
    except ValueError as error:
        return check(False, f"ELF {path.relative_to(ROOT)}", str(error))
    try:
        readelf = package.find_readelf(None)
    except FileNotFoundError as error:
        print(f"[SKIP] export check {path.relative_to(ROOT)} — {error}")
        return 0
    output = subprocess.run([str(readelf), "--dyn-syms", str(path)], capture_output=True, text=True)
    found = output.returncode == 0 and any(symbol in line and " UND " not in line
                                            for line in output.stdout.splitlines())
    return check(found, f"ELF {path.relative_to(ROOT)} exports {symbol}")


def cmd_test(args):
    command = [sys.executable, TOOLS / "run_tests.py"]
    if args.full_tests:
        command += ["--with-render"]
    run(command)


def cmd_all(args):
    ndk = find_ndk(args.ndk)
    if ndk:
        args.ndk = ndk
        cmd_native(args)
    else:
        print("[SKIP] native build — NDK not found (set ANDROID_NDK_HOME or pass --ndk)")
    cmd_overlay(args)
    payload = ROOT / "artifacts/arm64-v8a/libTool.so"
    if payload.is_file():
        cmd_package(args)
    else:
        print("[SKIP] package — artifacts/arm64-v8a/libTool.so missing; run native build first")
    return cmd_check(args)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ndk", type=Path)
    parser.add_argument("--sdk", type=Path)
    parser.add_argument("--module", type=Path)
    parser.add_argument("--full-tests", action="store_true")
    parser.add_argument("command", nargs="?", default="all",
                        choices=("all", "native", "overlay", "package", "source", "check", "test"))
    args = parser.parse_args()
    handlers = {"all": cmd_all, "native": cmd_native, "overlay": cmd_overlay,
                "package": cmd_package, "source": cmd_source,
                "check": cmd_check, "test": cmd_test}
    try:
        result = handlers[args.command](args)
    except subprocess.CalledProcessError as error:
        sys.exit(f"command failed ({error.returncode}): {' '.join(str(p) for p in error.cmd)}")
    sys.exit(result or 0)


if __name__ == "__main__":
    main()
