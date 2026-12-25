"""Static guards for packaging helpers and module layout."""
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import package_zygisk as package

LOADERS = [
    ("artifacts/zygisk/arm64-v8a/libLoader.so", "zygisk-loader/build/libs/arm64-v8a/libLoader.so", 183),
    ("artifacts/zygisk/x86_64/libLoader.so", "zygisk-loader/build/libs/x86_64/libLoader.so", 62),
]


def test_loaders():
    for built, prebuilt, machine in LOADERS:
        path = ROOT / built
        if not path.is_file():
            path = ROOT / prebuilt
        data = path.read_bytes()
        info = package.elf(data, machine)
        assert info["bytes"] == len(data)
        assert info["sha256"] == package.digest(data)
    arm64 = ROOT / LOADERS[0][0]
    if not arm64.is_file():
        arm64 = ROOT / LOADERS[0][1]
    data = arm64.read_bytes()
    try:
        package.elf(data, 62)
    except ValueError:
        pass
    else:
        raise AssertionError("accepted loader with wrong ELF machine")


def test_elf_rejects_garbage():
    for bad in (b"", b"\x7fELF" + b"\0" * 60, b"MZ" + b"\0" * 100, b"\x7fELF\x02\x01" + b"\0" * 10):
        try:
            package.elf(bad, 183)
        except ValueError:
            continue
        raise AssertionError("accepted invalid ELF payload")


def test_module_metadata():
    properties = package.module_properties()
    assert properties["id"] == "zygisk_libtool_classic"
    assert properties["version"] and properties["versionCode"].isdigit()
    assert "LibTool Classic" in properties["name"]


def main():
    test_loaders()
    test_elf_rejects_garbage()
    test_module_metadata()
    print("test_packaging: ok")


if __name__ == "__main__":
    main()
