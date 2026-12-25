"""Compile tools/webui-labels/AppLabels.java into module/webui/app-labels.dex."""
from pathlib import Path
import argparse
import shutil
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from build_overlay import find_sdk, tool_paths  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]


def build_labels(sdk):
    android, d8, javac, java = tool_paths(sdk)
    output = ROOT / "build/webui-labels"
    classes = output / "classes"
    if output.exists():
        shutil.rmtree(output)
    classes.mkdir(parents=True)
    subprocess.run([javac, "--release", "8", "-encoding", "UTF-8", "-cp", str(android),
                    "-d", str(classes), str(ROOT / "tools/webui-labels/AppLabels.java")],
                   check=True)
    class_file = classes / "dev/libtool/webui/AppLabels.class"
    if not class_file.is_file():
        raise RuntimeError(f"expected class not produced: {class_file}")
    subprocess.run([java, "-cp", str(d8), "com.android.tools.r8.D8", "--release",
                    "--min-api", "26", "--lib", str(android), "--output", str(output),
                    str(class_file)], check=True)
    dex = output / "classes.dex"
    blob = dex.read_bytes()
    assert blob.startswith(b"dex\n"), "D8 output is not a DEX file"
    target = ROOT / "module/webui/app-labels.dex"
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(dex, target)
    print(f"wrote {target.relative_to(ROOT)} ({len(blob)} bytes)")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--sdk", type=Path)
    args = parser.parse_args()
    try:
        build_labels(find_sdk(args.sdk))
    except (RuntimeError, subprocess.CalledProcessError) as error:
        sys.exit(f"webui labels build failed: {error}")


if __name__ == "__main__":
    main()
