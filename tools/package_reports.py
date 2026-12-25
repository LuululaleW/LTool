"""Bundle all release reports from 0.3.42 through the current version for handoff."""
from pathlib import Path
import argparse
import hashlib
import json
import re
import zipfile

ROOT = Path(__file__).resolve().parents[1]
REPORT_RE = re.compile(r"^RELEASE_REPORT_(\d+)\.(\d+)\.(\d+)\.md$")


def parse_version(text: str):
    parts = text.strip().split(".")
    return tuple(int(p) for p in parts)


def current_version() -> str:
    props = dict(
        line.split("=", 1)
        for line in (ROOT / "module/module.prop").read_text(encoding="utf-8").splitlines()
        if "=" in line
    )
    return props["version"].strip()


def collect_reports(min_version=(0, 3, 42)):
    found = []
    for path in ROOT.iterdir():
        if not path.is_file():
            continue
        m = REPORT_RE.match(path.name)
        if not m:
            continue
        ver = (int(m.group(1)), int(m.group(2)), int(m.group(3)))
        if ver >= min_version:
            found.append((ver, path))
    found.sort(key=lambda item: item[0])
    return found


def build_consolidated_markdown(reports, version_str: str) -> str:
    first_ver = ".".join(str(x) for x in reports[0][0])
    lines = [
        f"# LibTool AI — Consolidated Change Reports ({first_ver} → {version_str})",
        "",
        f"This handoff document consolidates every release report from **{first_ver}** through **{version_str}** (`{len(reports)}` releases).",
        "",
        "## Included Releases",
        "",
        "| Version | Report File | Scope Summary |",
        "|---|---|---|",
    ]
    for ver, path in reports:
        ver_s = ".".join(str(x) for x in ver)
        text = path.read_text(encoding="utf-8", errors="replace")
        scope = ""
        for ln in text.splitlines():
            s = ln.strip()
            if s.startswith("- **Scope**:"):
                scope = s[len("- **Scope**:"):].strip()
                break
            if s.startswith("## Summary of Completed Tasks"):
                scope = s.lstrip("#").strip()
                break
        if not scope:
            scope = f"Release {ver_s} changes and verification"
        scope = scope.replace("|", "\\|")
        lines.append(f"| `{ver_s}` | `{path.name}` | {scope} |")

    lines.append("")
    for ver, path in reports:
        ver_s = ".".join(str(x) for x in ver)
        lines.append("---")
        lines.append("")
        lines.append(f"<!-- BEGIN {path.name} ({ver_s}) -->")
        lines.append("")
        lines.append(path.read_text(encoding="utf-8", errors="replace").rstrip())
        lines.append("")
        lines.append(f"<!-- END {path.name} -->")
        lines.append("")

    return "\n".join(lines).rstrip() + "\n"


def digest(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--from-version", default="0.3.42")
    parser.add_argument("--version", default="")
    args = parser.parse_args()

    ver_str = args.version.strip() or current_version()
    min_ver = parse_version(args.from_version)
    reports = collect_reports(min_ver)
    if not reports:
        raise SystemExit(f"No release reports found >= {args.from_version}")

    first_str = ".".join(str(x) for x in reports[0][0])
    consolidated_name = f"RELEASE_REPORTS_{first_str}_to_{ver_str}.md"
    consolidated_text = build_consolidated_markdown(reports, ver_str)
    consolidated_path = ROOT / consolidated_name
    consolidated_path.write_text(consolidated_text, encoding="utf-8", newline="\n")

    artifacts_dir = ROOT / "artifacts"
    artifacts_dir.mkdir(parents=True, exist_ok=True)
    zip_path = artifacts_dir / f"LibTool-AI-{first_str}-to-{ver_str}-reports.zip"

    entries = {
        consolidated_name: consolidated_text.encode("utf-8"),
        "CHANGELOG.md": (ROOT / "module/CHANGELOG.md").read_bytes(),
    }
    for _, path in reports:
        entries[f"individual/{path.name}"] = path.read_bytes()

    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for arcname, data in sorted(entries.items()):
            info = zipfile.ZipInfo(arcname, (2026, 11, 20, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o100644 << 16
            zf.writestr(info, data)

    with zipfile.ZipFile(zip_path, "r") as zf:
        if zf.testzip() is not None:
            raise ValueError("Reports ZIP CRC failure")

    sha = digest(zip_path.read_bytes())
    (zip_path.parent / (zip_path.name + ".sha256")).write_text(f"{sha}  {zip_path.name}\n", encoding="utf-8")

    print(
        json.dumps(
            {
                "consolidated_md": str(consolidated_path),
                "reports_zip": str(zip_path),
                "from_version": first_str,
                "to_version": ver_str,
                "report_count": len(reports),
                "included_reports": [p.name for _, p in reports],
                "bytes": zip_path.stat().st_size,
                "sha256": sha,
                "crc": "pass",
            },
            indent=2,
        )
    )


if __name__ == "__main__":
    main()
