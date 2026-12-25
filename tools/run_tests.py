#!/usr/bin/env python3
"""Compile and run the standalone policy/UI tests in tools/."""
from pathlib import Path
import argparse
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
JNI = "app/src/main/jni"
# Binaries must live on an executable filesystem; the source tree may be on a
# mounted volume with noexec.
BUILD = Path(tempfile.mkdtemp(prefix="libtool-tests-"))
IMGUI = [f"{JNI}/imgui/{name}.cpp" for name in
         ("imgui", "imgui_draw", "imgui_widgets", "imgui_tables")]

CPP_TESTS = [
    ("gc_thread_policy", ["tools/test_gc_thread_policy.cpp"]),
    ("method_link_numbers", ["tools/test_method_link_numbers.cpp"]),
    ("multicall_policy", ["tools/test_multicall_policy.cpp"]),
    ("network_workspace", ["tools/test_network_workspace.cpp"]),
    ("object_picker_order", ["tools/test_object_picker_order.cpp"]),
    ("object_search_plan", ["tools/test_object_search_plan.cpp"]),
    ("portrait_layout", ["tools/test_portrait_layout.cpp",
                         f"{JNI}/Tool/WorkspaceUI.cpp", *IMGUI]),
    ("field_performance", ["tools/test_field_performance.cpp", *IMGUI]),
]
PY_TESTS = ["test_packaging.py"]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--with-render", action="store_true",
                        help="also run test_workspace_ui.py (software ImGui render fixtures)")
    args = parser.parse_args()
    compiler = shutil.which("g++") or shutil.which("clang++")
    if not compiler:
        sys.exit("run_tests: no g++/clang++ on PATH")
    BUILD.mkdir(parents=True, exist_ok=True)
    failed = []
    for name, sources in CPP_TESTS:
        binary = BUILD / name
        compile_command = [compiler, "-std=c++17", "-O2", "-I", JNI,
                           *sources, "-o", str(binary)]
        result = subprocess.run(compile_command, cwd=ROOT, capture_output=True, text=True)
        if result.returncode:
            print(f"[FAIL] compile {name}\n{result.stdout}{result.stderr}")
            failed.append(name)
            continue
        result = subprocess.run([str(binary)], cwd=ROOT, capture_output=True, text=True, timeout=300)
        if result.returncode:
            print(f"[FAIL] run {name}\n{result.stdout}{result.stderr}")
            failed.append(name)
        else:
            print(f"[PASS] {name}")
    python_tests = list(PY_TESTS)
    if args.with_render:
        python_tests.append("test_workspace_ui.py")
    for name in python_tests:
        environment = dict(os.environ, LIBTOOL_UI_BUILD=str(BUILD / "ui-preview"))
        result = subprocess.run([sys.executable, str(ROOT / "tools" / name)],
                                cwd=ROOT, capture_output=True, text=True, timeout=600,
                                env=environment)
        if result.returncode:
            print(f"[FAIL] {name}\n{result.stdout[-2000:]}{result.stderr[-2000:]}")
            failed.append(name)
        else:
            print(f"[PASS] {name}")
    print(f"tests: {len(CPP_TESTS) + len(python_tests) - len(failed)} passed, {len(failed)} failed")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
