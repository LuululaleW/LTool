from pathlib import Path
import argparse
import hashlib
import json
import os
import shutil
import struct
import subprocess
import zipfile

ROOT = Path(__file__).resolve().parents[1]


def module_properties():
    return dict(line.split("=", 1) for line in
                (ROOT / "module/module.prop").read_text(encoding="utf-8").splitlines())


def digest(data):
    return hashlib.sha256(data).hexdigest()


def elf(data, machine):
    if len(data) < 52 or data[:4] != b"\x7fELF" or data[5] != 1:
        raise ValueError("Expected little-endian ELF")
    ei_class = data[4]
    if ei_class == 2:
        if len(data) < 64:
            raise ValueError("Truncated ELF64")
        if struct.unpack_from("<HH", data, 16) != (3, machine):
            raise ValueError("Wrong ELF64 type or machine")
        offset = struct.unpack_from("<Q", data, 32)[0]
        width, count = struct.unpack_from("<HH", data, 54)
        if not count or count > 128 or width < 56 or offset + width * count > len(data):
            raise ValueError("Invalid ELF64 program headers")
        loads = []
        for index in range(count):
            row = struct.unpack_from("<IIQQQQQQ", data, offset + index * width)
            if row[0] == 1:
                if row[7] < 16384 or row[2] % 16384 != row[3] % 16384:
                    raise ValueError("ELF64 segment lacks 16 KiB alignment")
                loads.append(row[7])
        return {"class": "ELF64", "machine": machine, "load_alignments": loads, "sha256": digest(data), "bytes": len(data)}
    if ei_class == 1:
        if struct.unpack_from("<HH", data, 16) != (3, machine):
            raise ValueError("Wrong ELF32 type or machine")
        offset = struct.unpack_from("<I", data, 28)[0]
        width, count = struct.unpack_from("<HH", data, 42)
        if not count or count > 128 or width < 32 or offset + width * count > len(data):
            raise ValueError("Invalid ELF32 program headers")
        loads = []
        for index in range(count):
            row = struct.unpack_from("<IIIIIIII", data, offset + index * width)
            if row[0] == 1:
                loads.append(row[7])
        return {"class": "ELF32", "machine": machine, "load_alignments": loads, "sha256": digest(data), "bytes": len(data)}
    raise ValueError("Unsupported ELF class")


def find_readelf(ndk):
    """Locate llvm-readelf on any host toolchain, falling back to PATH."""
    names = ("llvm-readelf.exe", "llvm-readelf") if os.name == "nt" else ("llvm-readelf", "llvm-readelf.exe")
    candidates = []
    if ndk:
        prebuilt = Path(ndk) / "toolchains/llvm/prebuilt"
        if prebuilt.is_dir():
            for host in sorted(prebuilt.iterdir()):
                for name in names:
                    candidates.append(host / "bin" / name)
    for name in (*names, "readelf"):
        found = shutil.which(name)
        if found:
            candidates.append(Path(found))
    for candidate in candidates:
        if candidate.is_file():
            return candidate
    raise FileNotFoundError("llvm-readelf not found; pass --ndk or put NDK bin on PATH")


def resolve_inputs():
    loader_fallbacks = {
        "arm64-v8a": [ROOT / "artifacts/zygisk/arm64-v8a/libLoader.so",
                      ROOT / "zygisk-loader/build/libs/arm64-v8a/libLoader.so"],
        "x86_64": [ROOT / "artifacts/zygisk/x86_64/libLoader.so",
                   ROOT / "zygisk-loader/build/libs/x86_64/libLoader.so"],
    }
    payload = ROOT / "artifacts/arm64-v8a/libTool.so"
    if not payload.is_file():
        raise FileNotFoundError(f"Missing payload: {payload}; build native first")
    inputs = {"payload/arm64-v8a.so": (payload, 183)}
    for abi, machine in (("arm64-v8a", 183), ("x86_64", 62)):
        found = next((path for path in loader_fallbacks[abi] if path.is_file()), None)
        if found is None:
            raise FileNotFoundError(f"Missing {abi} loader; checked: " +
                                    ", ".join(str(path) for path in loader_fallbacks[abi]))
        inputs[f"zygisk/{abi}.so"] = (found, machine)
    return inputs


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--ndk", type=Path)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--version")
    parser.add_argument("--description")
    parser.add_argument("--version-code", type=int)
    args = parser.parse_args()
    if args.version_code is not None and args.version_code < 1:
        parser.error("Version code must be positive")
    metadata = module_properties()
    if args.version is not None:
        metadata["version"] = args.version
    if args.version_code is not None:
        metadata["versionCode"] = str(args.version_code)
    if args.description is not None:
        metadata["description"] = args.description
    version = metadata["version"]
    if any(c in version + metadata["description"] for c in "\r\n"):
        parser.error("Module metadata must be single-line text")
    if not version or any(c not in "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ.-_" for c in version):
        parser.error("Version contains characters unsupported in artifact names")
    readelf = find_readelf(args.ndk)
    inputs = resolve_inputs()
    files = {path.relative_to(ROOT / "module").as_posix(): path.read_bytes()
             for path in (ROOT / "module").rglob("*") if path.is_file()}
    files["module.prop"] = "".join(f"{key}={value}\n" for key, value in metadata.items()).encode()
    inspection = {}
    for name, (path, machine) in inputs.items():
        data = path.read_bytes()
        inspection[name] = elf(data, machine)
        symbols = subprocess.run([str(readelf), "--dyn-syms", str(path)], check=True,
                                 capture_output=True, text=True).stdout
        required = "JNI_OnLoad" if name.startswith("payload/") else "zygisk_module_entry"
        if not any(required in line and " UND " not in line for line in symbols.splitlines()):
            raise ValueError(f"Missing export {required}: {name}")
        files[name] = data
    required_files = [
        "CHANGELOG.md", "action.sh", "configure.sh", "zygisk-provider.sh",
        "webroot/index.html", "webroot/style.css", "webroot/app.js", "webroot/ksu.js",
        "webui/KsuWebUI.apk", "webui/UPSTREAM.txt", "webui/app-labels.dex",
        "licenses/KsuWebUI-GPL-3.0.txt",
    ]
    for path in required_files:
        if path not in files:
            raise ValueError(f"Missing module component: {path}")
    files["README.txt"] = (ROOT / "MODULE_SETUP.txt").read_bytes()
    files["LICENSE"] = (ROOT / "LICENSE").read_bytes()
    # Managers may replace META-INF and module.prop; targets and delay are user configuration.
    immutable = {name: data for name, data in files.items()
                 if not name.startswith("META-INF/") and name not in {"module.prop", "targets.txt", "delay.txt", "payload.sha256"}}
    files["payload.sha256"] = "".join(digest(data) + "  " + name + "\n"
                                      for name, data in sorted(immutable.items())).encode()
    destination = args.output or ROOT / "dist" / f"LibTool-Classic-MultiEngine-{version}.zip"
    destination.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(destination, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for name, data in sorted(files.items()):
            entry = zipfile.ZipInfo(name, (2026, 11, 15, 0, 0, 0))
            entry.create_system = 3
            entry.compress_type = zipfile.ZIP_DEFLATED
            entry.external_attr = (0o100755 if name.endswith(".sh") or name.endswith("update-binary") else 0o100644) << 16
            archive.writestr(entry, data)
    with zipfile.ZipFile(destination) as archive:
        if archive.testzip():
            raise ValueError("ZIP CRC failure")
        manifest = archive.read("payload.sha256").decode().splitlines()
        checked = set()
        for line in manifest:
            checksum, name = line.split("  ", 1)
            if digest(archive.read(name)) != checksum:
                raise ValueError(f"Checksum mismatch: {name}")
            checked.add(name)
        if checked != set(immutable):
            raise ValueError("Checksum coverage mismatch")
        # Model manager-modified metadata and saved targets: neither is authenticated as immutable.
        if any(name.startswith("META-INF/") or name in {"module.prop", "targets.txt", "delay.txt"} for name in checked):
            raise ValueError("Mutable manager files entered checksum scope")
        if archive.read("payload/arm64-v8a.so") != inputs["payload/arm64-v8a.so"][0].read_bytes():
            raise ValueError("Payload changed during packaging")
    result = {"version": version, "version_code": int(metadata["versionCode"]),
              "module_id": metadata["id"], "files": inspection,
              "zip": str(destination), "zip_sha256": digest(destination.read_bytes()),
              "zip_crc": "pass", "immutable_checksums": "pass", "action_and_webui": "included",
              "source_reference": "LibTool-Classic-MultiEngine-1.0.0-source",
              "installed": False, "runtime_tested": False}
    destination.parent.mkdir(parents=True, exist_ok=True)
    (ROOT / "artifacts/zygisk-build-verification.json").write_text(json.dumps(result, indent=2) + "\n")
    destination.with_suffix(".zip.sha256").write_bytes((result["zip_sha256"] + "  " + destination.name + "\n").encode())
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
