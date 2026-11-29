#!/usr/bin/env python3
"""Versioned, no-overwrite Windows 7-Zip SFX firmware packager for HeadRush Gigboard.

Packages a verified patched `Update.img` into a stock 7-Zip SFX updater with
PE32 Authenticode stripping, strict archive & byte-exact SHA-256 verification,
semantic version auto-bumping, collision-safe filenames, and JSON/Markdown
release history tracking (`RELEASES.json` + `HISTORY.md`).
"""

from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys

SFX_MARKER = b";!@InstallEnd@!"
ARCHIVE_ENTRIES = [
    "Background.png",
    "Config.json",
    "FirmwareUpdater.exe",
    "Update.img",
    "libusb-1.0.dll",
]
SEMVER_RE = re.compile(r"^v?(\d+)\.(\d+)\.(\d+)$")


def run_git(args: list[str], fallback: str = "nogit") -> str:
    """Return stripped stdout from git or `fallback` if git metadata is unavailable."""
    try:
        res = subprocess.run(
            ["git", *args],
            capture_output=True,
            text=True,
            check=True,
        )
        val = res.stdout.strip()
        return val if val else fallback
    except (OSError, subprocess.CalledProcessError):
        return fallback


def parse_semver(raw: str) -> tuple[int, int, int]:
    """Parse a semantic version string like `1.0.0` or `v1.0.0` into a 3-tuple."""
    m = SEMVER_RE.match(raw.strip())
    if not m:
        raise ValueError(f"Invalid semantic version '{raw}' (expected X.Y.Z)")
    return int(m.group(1)), int(m.group(2)), int(m.group(3))


def bump_semver(ver: tuple[int, int, int], part: str) -> tuple[int, int, int]:
    """Bump major, minor, or patch component of a semantic version tuple."""
    major, minor, patch = ver
    if part == "major":
        return major + 1, 0, 0
    if part == "minor":
        return major, minor + 1, 0
    if part == "patch":
        return major, minor, patch + 1
    raise ValueError(f"Unsupported bump level: {part}")


def sha256_file(path: str) -> str:
    """Compute hex SHA-256 digest of a file in 1 MiB chunks."""
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def load_releases(json_path: str) -> list[dict]:
    """Load existing release history entries from `RELEASES.json`."""
    if not os.path.exists(json_path):
        return []
    with open(json_path, "r", encoding="utf-8") as f:
        data = json.load(f)
    if not isinstance(data, list):
        raise ValueError(f"Expected a JSON list in {json_path}")
    return data


def resolve_version(history: list[dict], explicit: str | None, bump: str) -> str:
    """Resolve `X.Y.Z` version from explicit flag or by bumping the latest release."""
    if explicit is not None:
        return "%d.%d.%d" % parse_semver(explicit)
    if not history:
        return "1.0.0"
    latest = history[-1].get("version", "1.0.0")
    return "%d.%d.%d" % bump_semver(parse_semver(latest), bump)


def unique_exe_path(release_dir: str, stem: str) -> str:
    """Return a non-existent `.exe` path inside `release_dir`, appending `_rN` on collision."""
    candidate = os.path.join(release_dir, f"{stem}.exe")
    if not os.path.exists(candidate):
        return candidate
    rev = 2
    while True:
        candidate = os.path.join(release_dir, f"{stem}_r{rev}.exe")
        if not os.path.exists(candidate):
            return candidate
        rev += 1


def strip_pe32_authenticode(sfx_prefix: bytearray) -> None:
    """Zero out `IMAGE_DIRECTORY_ENTRY_SECURITY` in a PE32 SFX stub header."""
    e_lfanew = struct.unpack("<I", sfx_prefix[0x3C:0x40])[0]
    if sfx_prefix[e_lfanew : e_lfanew + 4] != b"PE\x00\x00":
        raise ValueError("PE signature mismatch in stock SFX header")
    opt_off = e_lfanew + 24
    magic = struct.unpack("<H", sfx_prefix[opt_off : opt_off + 2])[0]
    if magic != 0x10B:
        raise ValueError(f"Expected PE32 magic 0x10b, got {magic:#x}")
    sec_entry_off = opt_off + 92 + 4 + 4 * 8
    sfx_prefix[sec_entry_off : sec_entry_off + 8] = b"\x00" * 8


def build_and_verify_sfx(
    stock_exe: str,
    input_img: str,
    sevenzip: str,
    work_dir: str,
    out_filename: str,
) -> tuple[str, int, int, str]:
    """Pack `input_img` into a temp SFX `.exe`, verify `7z t` and SHA-256, and return stats."""
    if os.path.exists(work_dir):
        shutil.rmtree(work_dir)
    payload_dir = os.path.join(work_dir, "payload")
    verify_dir = os.path.join(work_dir, "verify")
    os.makedirs(payload_dir, exist_ok=True)
    os.makedirs(verify_dir, exist_ok=True)

    with open(stock_exe, "rb") as f:
        stock_data = f.read()

    marker_idx = stock_data.find(SFX_MARKER)
    if marker_idx == -1:
        raise RuntimeError(f"7-Zip SFX marker not found in {stock_exe}")
    archive_start = marker_idx + len(SFX_MARKER)

    sfx_prefix = bytearray(stock_data[:archive_start])
    strip_pe32_authenticode(sfx_prefix)

    stock_7z = os.path.join(work_dir, "stock.7z")
    with open(stock_7z, "wb") as f:
        f.write(stock_data[archive_start:])

    subprocess.run([sevenzip, "x", f"-o{payload_dir}", stock_7z, "-y"], check=True)
    shutil.copyfile(input_img, os.path.join(payload_dir, "Update.img"))

    new_7z = os.path.abspath(os.path.join(work_dir, "new.7z"))
    subprocess.run([sevenzip, "a", new_7z, *ARCHIVE_ENTRIES], cwd=payload_dir, check=True)

    tmp_exe = os.path.abspath(os.path.join(work_dir, out_filename))
    with open(new_7z, "rb") as f_7z, open(tmp_exe, "wb") as f_out:
        f_out.write(sfx_prefix)
        f_out.write(f_7z.read())

    test_res = subprocess.run(
        [sevenzip, "t", tmp_exe],
        capture_output=True,
        text=True,
        check=True,
    )
    if "Everything is Ok" not in test_res.stdout:
        raise RuntimeError(f"7z integrity check failed:\n{test_res.stdout}")

    subprocess.run(
        [sevenzip, "x", f"-o{verify_dir}", tmp_exe, "Update.img", "-y"],
        check=True,
    )
    img_bytes = os.path.getsize(input_img)
    src_sha = sha256_file(input_img)
    dst_sha = sha256_file(os.path.join(verify_dir, "Update.img"))
    if src_sha != dst_sha:
        raise RuntimeError(f"Round-trip Update.img SHA-256 mismatch: {src_sha} != {dst_sha}")

    exe_bytes = os.path.getsize(tmp_exe)
    return tmp_exe, exe_bytes, img_bytes, dst_sha


def write_history_files(release_dir: str, history: list[dict]) -> tuple[str, str]:
    """Persist `RELEASES.json` and regenerate newest-first `HISTORY.md`."""
    json_path = os.path.join(release_dir, "RELEASES.json")
    md_path = os.path.join(release_dir, "HISTORY.md")

    with open(json_path, "w", encoding="utf-8", newline="\n") as f:
        json.dump(history, f, indent=2, ensure_ascii=False)
        f.write("\n")

    lines = [
        "# HeadRush Gigboard Firmware Release History",
        "",
        "Versioned firmware installers generated by `tools/repack_release_exe.py` (never overwritten).",
        "",
        "| Version | Date | Branch | Commit | Installer File | `Update.img` SHA-256 | Notes |",
        "| :--- | :--- | :--- | :--- | :--- | :--- | :--- |",
    ]
    for entry in reversed(history):
        notes = (entry.get("notes") or "-").replace("|", "/").replace("\n", " ").strip()
        sha_short = entry["update_img_sha256"][:16] + "..."
        lines.append(
            f"| `v{entry['version']}` | `{entry['timestamp']}` | `{entry['branch']}` | "
            f"`{entry['commit']}` | `{entry['filename']}` | `{sha_short}` | {notes} |"
        )
    lines.append("")

    with open(md_path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines))

    return json_path, md_path


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    """Parse CLI arguments."""
    p = argparse.ArgumentParser(
        description="Repack a verified Update.img into a versioned no-overwrite Windows SFX installer."
    )
    p.add_argument("--input-img", default=os.path.join("scratch", "Update_triple_crown_dev_test.img"))
    p.add_argument(
        "--stock-exe",
        default=os.path.join("release", "HeadRush gigboard Firmware Updater (stock).exe"),
    )
    p.add_argument("--sevenzip", default=os.path.join("release", "7z.exe"))
    p.add_argument("--release-dir", default="release")
    p.add_argument("--label", default="NAM + Reactive Load + Custom FX")
    p.add_argument("--version", default=None, help="Explicit semver X.Y.Z (overrides --bump)")
    p.add_argument("--bump", choices=["patch", "minor", "major"], default="patch")
    p.add_argument("--notes", default="", help="Human-readable release notes")
    p.add_argument("--work-dir", default=os.path.join("scratch", "repack_work_versioned"))
    return p.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    input_img = os.path.abspath(args.input_img)
    stock_exe = os.path.abspath(args.stock_exe)
    sevenzip = os.path.abspath(args.sevenzip)
    release_dir = os.path.abspath(args.release_dir)
    work_dir = os.path.abspath(args.work_dir)

    for required, label in ((input_img, "input-img"), (stock_exe, "stock-exe"), (sevenzip, "7z.exe")):
        if not os.path.isfile(required):
            print(f"ERROR: missing {label}: {required}", file=sys.stderr)
            return 1

    os.makedirs(release_dir, exist_ok=True)
    json_path = os.path.join(release_dir, "RELEASES.json")
    history = load_releases(json_path)

    version = resolve_version(history, args.version, args.bump)
    now = dt.datetime.now().astimezone()
    date_tag = now.strftime("%Y%m%d")
    branch = run_git(["rev-parse", "--abbrev-ref", "HEAD"])
    commit = run_git(["rev-parse", "--short", "HEAD"])

    stem = f"HeadRush gigboard Firmware Updater ({args.label}) v{version} ({date_tag}-{commit})"
    out_exe = unique_exe_path(release_dir, stem)
    out_filename = os.path.basename(out_exe)

    tmp_exe, exe_bytes, img_bytes, img_sha = build_and_verify_sfx(
        stock_exe=stock_exe,
        input_img=input_img,
        sevenzip=sevenzip,
        work_dir=work_dir,
        out_filename=out_filename,
    )

    if os.path.exists(out_exe):
        raise FileExistsError(f"Refusing to overwrite existing release: {out_exe}")
    shutil.move(tmp_exe, out_exe)

    history.append(
        {
            "version": version,
            "timestamp": now.isoformat(timespec="seconds"),
            "branch": branch,
            "commit": commit,
            "label": args.label,
            "filename": out_filename,
            "exe_bytes": exe_bytes,
            "update_img_bytes": img_bytes,
            "update_img_sha256": img_sha,
            "notes": args.notes,
        }
    )
    json_path, md_path = write_history_files(release_dir, history)

    print(f"7z t: Everything is Ok")
    print(f"Round-trip Update.img extraction byte-exact PASS (sha256={img_sha})")
    print(f"Created versioned release v{version}: {out_exe} ({exe_bytes} bytes)")
    print(f"Updated release manifest: {json_path}")
    print(f"Updated release history:  {md_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
