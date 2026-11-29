#!/usr/bin/env python3
"""Generate core/user_pedals_png_patch.h from assets/pedals/*.png.

Dynamically parses the Qt RCC resource tree inside the stock HeadRush ELF
binary to discover each target PNG's exact offset, byte length, and header
needle under /Pages/ModuleEditors/img/, then normalizes each source artwork to
a 286x442 RGBA-quantized PNG padded with an ancillary `paDd` chunk to match
the exact original byte length.
"""

import argparse
import io
import os
import re
import struct
import zlib
from PIL import Image

NEEDLE_LEN = 48
PALETTE_STEPS = (256, 224, 192, 160, 128, 96, 64, 48, 32)
RCC_DIR_FLAG = 0x02
PNG_MAGIC = b"\x89PNG\r\n\x1a\n"
DEFAULT_ELF = "scratch/Evil_gigboard"
DEFAULT_ASSETS_DIR = "assets/pedals"
DEFAULT_OUT_HEADER = "core/user_pedals_png_patch.h"


def parse_name_table(data: bytes, name_base: int, limit: int) -> dict[int, str]:
    """Parse a Qt RCC qt_resource_name table starting at `name_base`."""
    names: dict[int, str] = {}
    pos = name_base
    while pos + 6 <= limit:
        length = struct.unpack_from(">H", data, pos)[0]
        if length == 0 or length > 200 or pos + 6 + length * 2 > limit:
            break
        raw = data[pos + 6 : pos + 6 + length * 2]
        text = raw.decode("utf-16-be", errors="strict")
        names[pos - name_base] = text
        pos += 6 + length * 2
    return names


def find_module_editors_img_rcc(elf: bytes) -> dict[str, tuple[int, int]]:
    """Locate /Pages/ModuleEditors/img/*.png entries in Qt RCC tables."""
    # Find all "Pages" + "ModuleEditors" + "img" name-table candidates.
    pages_pat = b"\x00\x05" + b"\x00\x56\x7d\xc3" + "Pages".encode("utf-16-be")
    candidate_name_bases: list[int] = []
    pos = 0
    while True:
        hit = elf.find(pages_pat, pos)
        if hit == -1:
            break
        names = parse_name_table(elf, hit, min(len(elf), hit + 0x10000))
        vals = set(names.values())
        if "ModuleEditors" in vals and "img" in vals and "Multi Chorus.png" in vals:
            candidate_name_bases.append(hit)
        pos = hit + 2

    if not candidate_name_bases:
        raise RuntimeError("Could not locate qt_resource_name table for /Pages/ModuleEditors/img")
    name_base = candidate_name_bases[0]
    names = parse_name_table(elf, name_base, min(len(elf), name_base + 0x10000))

    # Locate the matching qt_resource_struct root: name_off=0, flags=2, c1=1, c2=1
    root_marker = struct.pack(">IHII", 0, RCC_DIR_FLAG, 1, 1)
    # Find a known PNG name offset in the name table to validate the tree root.
    probe_name_off = next(off for off, nm in names.items() if nm == "Anxiety OD.png")
    tree_root = None
    search_start = name_base
    while True:
        cand = elf.find(root_marker, search_start)
        if cand == -1:
            break
        # Check whether probe_name_off appears as a file node within 200 nodes.
        for idx in range(1, 200):
            np = cand + idx * 22
            if np + 22 > len(elf):
                break
            no, fl, c1, c2, _ts = struct.unpack_from(">IHIIQ", elf, np)
            if no == probe_name_off and fl == 0 and c1 == 1:
                tree_root = cand
                break
        if tree_root is not None:
            break
        search_start = cand + 2

    if tree_root is None:
        raise RuntimeError("Could not locate qt_resource_struct root for /Pages/ModuleEditors/img")

    # Collect leaf nodes via recursive tree traversal.
    leaves: list[tuple[str, int]] = []

    def walk(idx: int, path: str) -> None:
        node_pos = tree_root + idx * 22
        no, fl, c1, c2, _ts = struct.unpack_from(">IHIIQ", elf, node_pos)
        name = "" if idx == 0 else names.get(no, "")
        cur_path = f"{path}/{name}" if path or name else ""
        if fl & RCC_DIR_FLAG:
            for child_idx in range(c2, c2 + c1):
                walk(child_idx, cur_path)
        else:
            leaves.append((cur_path, c2))

    walk(0, "")
    # Find data_base by matching the first sorted leaf (c2 == 0) + consecutive spacing.
    sorted_c2 = sorted(c2 for _p, c2 in leaves)
    if len(sorted_c2) < 2:
        raise RuntimeError("Unexpectedly few entries in ModuleEditors/img RCC tree")
    first_c2, second_c2 = sorted_c2[0], sorted_c2[1]
    expected_delta = second_c2 - first_c2

    data_base = None
    scan_pos = 0
    while True:
        png_pos = elf.find(PNG_MAGIC, scan_pos, name_base)
        if png_pos == -1:
            break
        if png_pos >= 4:
            cand_base = (png_pos - 4) - first_c2
            p0 = cand_base + first_c2
            p1 = cand_base + second_c2
            if p1 + 12 <= len(elf) and elf[p1 + 4 : p1 + 12] == PNG_MAGIC:
                len0 = struct.unpack_from(">I", elf, p0)[0]
                if 4 + len0 == expected_delta:
                    data_base = cand_base
                    break
        scan_pos = png_pos + 8

    if data_base is None:
        raise RuntimeError("Could not resolve qt_resource_data base address")

    result: dict[str, tuple[int, int]] = {}
    prefix = "/Pages/ModuleEditors/img/"
    for full_path, data_off in leaves:
        if not full_path.startswith(prefix):
            continue
        fname = full_path[len(prefix) :]
        entry_pos = data_base + data_off
        entry_len = struct.unpack_from(">I", elf, entry_pos)[0]
        png_start = entry_pos + 4
        if elf[png_start : png_start + 8] != PNG_MAGIC:
            raise RuntimeError(f"Resource {fname} @ 0x{png_start:x} is not a valid PNG")
        result[fname] = (png_start, entry_len)
    return result


def normalize_pedal_image(
    src_path: str,
    width: int,
    height: int,
    margin: int,
    alpha_threshold: int,
) -> Image.Image:
    """Crop stray low-alpha border pixels, scale proportionally, and center."""
    im = Image.open(src_path).convert("RGBA")

    # Zero out faint background haze below alpha_threshold before cropping.
    r, g, b, a = im.split()
    cleaned_a = a.point(lambda v: v if v > alpha_threshold else 0)
    im = Image.merge("RGBA", (r, g, b, cleaned_a))

    bbox = cleaned_a.getbbox()
    if bbox is None:
        raise RuntimeError(f"{src_path} is completely transparent")
    cropped = im.crop(bbox)

    inner_w = width - 2 * margin
    inner_h = height - 2 * margin
    scale = min(inner_w / cropped.width, inner_h / cropped.height)
    new_w = max(1, round(cropped.width * scale))
    new_h = max(1, round(cropped.height * scale))
    resized = cropped.resize((new_w, new_h), Image.Resampling.LANCZOS)

    canvas = Image.new("RGBA", (width, height), (0, 0, 0, 0))
    paste_x = (width - new_w) // 2
    paste_y = (height - new_h) // 2
    canvas.paste(resized, (paste_x, paste_y), resized)
    return canvas


def encode_and_pad_png(canvas: Image.Image, target_len: int) -> tuple[bytes, int]:
    """Quantize PNG at highest color step that fits `target_len`, padded with `paDd`."""
    for colors in PALETTE_STEPS:
        quantized = canvas.quantize(
            colors=colors,
            method=Image.Quantize.FASTOCTREE,
            dither=Image.Dither.NONE,
        )
        buf = io.BytesIO()
        quantized.save(buf, format="PNG", optimize=True)
        raw = buf.getvalue()
        if len(raw) == target_len:
            return raw, colors
        if len(raw) <= target_len - 12:
            iend_pos = raw.rfind(b"IEND")
            if iend_pos < 4:
                raise RuntimeError("Encoded PNG missing IEND chunk")
            iend_start = iend_pos - 4
            payload_len = (target_len - len(raw)) - 12
            chunk_type = b"paDd"
            payload = b"\x00" * payload_len
            crc = zlib.crc32(chunk_type + payload) & 0xFFFFFFFF
            chunk = struct.pack(">I", payload_len) + chunk_type + payload + struct.pack(">I", crc)
            padded = raw[:iend_start] + chunk + raw[iend_start:]
            if len(padded) != target_len:
                raise RuntimeError(f"Padded length {len(padded)} != {target_len}")
            return padded, colors

    raise RuntimeError(f"Could not fit PNG into {target_len} bytes at any palette step")


def verify_png_bytes(png_bytes: bytes, expected_len: int, expected_size: tuple[int, int]) -> None:
    """Verify exact byte size and full PIL decode integrity."""
    if len(png_bytes) != expected_len:
        raise RuntimeError(f"Length mismatch: {len(png_bytes)} != {expected_len}")
    im = Image.open(io.BytesIO(png_bytes))
    im.load()
    if im.size != expected_size:
        raise RuntimeError(f"Dimension mismatch: {im.size} != {expected_size}")


def sanitize_ident(filename: str) -> str:
    stem = os.path.splitext(filename)[0]
    ident = re.sub(r"[^A-Za-z0-9]+", "_", stem).strip("_").upper()
    return ident


def write_c_header(
    out_path: str,
    entries: list[tuple[str, str, int, bytes, bytes]],
) -> None:
    """Write C header containing UserPedalPngPatch table."""
    lines = [
        "/* Auto-generated by tools/build_user_pedals_png_patch.py */",
        "#ifndef USER_PEDALS_PNG_PATCH_H",
        "#define USER_PEDALS_PNG_PATCH_H",
        "",
        "#include <stddef.h>",
        "#include <stdint.h>",
        "",
        f"#define USER_PEDAL_NEEDLE_LEN {NEEDLE_LEN}U",
        "",
    ]

    table_rows = []
    for fname, ident, offset, needle, data in entries:
        lines.append(f"#define {ident}_PNG_OFF 0x{offset:x}U")
        lines.append(f"#define {ident}_PNG_LEN {len(data)}U")
        lines.append(f"static const uint8_t {ident}_PNG_NEEDLE[{NEEDLE_LEN}] = {{")
        for i in range(0, len(needle), 16):
            chunk = needle[i : i + 16]
            lines.append("  " + ",".join(f"0x{b:02x}" for b in chunk) + ",")
        lines.append("};")
        lines.append(f"static const uint8_t {ident}_PNG_DATA[{len(data)}] = {{")
        for i in range(0, len(data), 16):
            chunk = data[i : i + 16]
            lines.append("  " + ",".join(f"0x{b:02x}" for b in chunk) + ",")
        lines.append("};")
        lines.append("")
        table_rows.append(
            f'  {{ {ident}_PNG_OFF, {ident}_PNG_LEN, {ident}_PNG_NEEDLE, {ident}_PNG_DATA, "{fname}" }},'
        )

    lines.extend([
        "typedef struct {",
        "  uint32_t offset;",
        "  size_t len;",
        "  const uint8_t* needle;",
        "  const uint8_t* data;",
        "  const char* name;",
        "} UserPedalPngPatch;",
        "",
        f"#define USER_PEDAL_PNG_COUNT {len(entries)}U",
        "static const UserPedalPngPatch USER_PEDAL_PNG_PATCHES[USER_PEDAL_PNG_COUNT] = {",
        *table_rows,
        "};",
        "",
        "#endif /* USER_PEDALS_PNG_PATCH_H */",
        "",
    ])

    with open(out_path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines))


def main() -> None:
    parser = argparse.ArgumentParser(description="Build user_pedals_png_patch.h from pedal PNGs")
    parser.add_argument("--elf", default=DEFAULT_ELF, help="Path to stock Evil binary")
    parser.add_argument("--assets-dir", default=DEFAULT_ASSETS_DIR, help="Directory with <ResourceName>.png files")
    parser.add_argument("--out", default=DEFAULT_OUT_HEADER, help="Output C header path")
    parser.add_argument("--preview-dir", default="", help="Optional directory to write normalized PNG previews")
    parser.add_argument("--width", type=int, default=286, help="Target pedal PNG width")
    parser.add_argument("--height", type=int, default=442, help="Target pedal PNG height")
    parser.add_argument("--margin", type=int, default=11, help="Minimum transparent margin inside target canvas")
    parser.add_argument("--alpha-threshold", type=int, default=4, help="Alpha threshold for noise-free bbox crop")
    args = parser.parse_args()

    with open(args.elf, "rb") as f:
        elf = f.read()

    rcc_map = find_module_editors_img_rcc(elf)
    asset_files = sorted(fn for fn in os.listdir(args.assets_dir) if fn.lower().endswith(".png"))
    if not asset_files:
        raise RuntimeError(f"No PNG files found in {args.assets_dir}")

    if args.preview_dir:
        os.makedirs(args.preview_dir, exist_ok=True)

    entries: list[tuple[str, str, int, bytes, bytes]] = []
    for fname in asset_files:
        if fname not in rcc_map:
            raise RuntimeError(f"{fname} not found in /Pages/ModuleEditors/img/ RCC tree")
        offset, target_len = rcc_map[fname]
        needle = elf[offset : offset + NEEDLE_LEN]
        src_path = os.path.join(args.assets_dir, fname)

        canvas = normalize_pedal_image(src_path, args.width, args.height, args.margin, args.alpha_threshold)
        padded_png, colors = encode_and_pad_png(canvas, target_len)
        verify_png_bytes(padded_png, target_len, (args.width, args.height))

        if args.preview_dir:
            with open(os.path.join(args.preview_dir, fname), "wb") as pf:
                pf.write(padded_png)

        ident = sanitize_ident(fname)
        entries.append((fname, ident, offset, needle, padded_png))
        print(f"OK  {fname:20s} | off=0x{offset:07x} | len={target_len:5d} | {colors} colors")

    write_c_header(args.out, entries)
    print(f"Wrote {args.out} ({len(entries)} pedal PNG patches)")


if __name__ == "__main__":
    main()
