#!/usr/bin/env python3
"""
Extract original GameMaker: Studio 1.4 and GameMaker 8.1 visual and data assets
from analysis/ into resources/ for 1:1 faithful Qt6 IDE rendering:
  - 337 GMS icons (iconresources.dll) -> resources/icons/gms/
  - 337 GM8 icons (skins/GM8.dll)     -> resources/icons/gm8/
  - VCLSkin archives (GMGreen.skn, GMHTML5.skn) + .col palettes -> resources/skins/
  - PE bitmaps, app icons, and custom cursors (with hotspot JSON)
  - Native .lib action libraries (gm8 & gms), fnames, snippets, KeyBindings, Shaders
"""

import io
import json
import shutil
import struct
from pathlib import Path
from PIL import Image


# ---------------------------------------------------------------------------
# LZHUF Decompressor (exact VCLSkin WinSkinStream algorithm)
# ---------------------------------------------------------------------------

_D_CODE = (
    [0] * 32
    + [i for i in range(1, 4) for _ in range(16)]
    + [i for i in range(4, 12) for _ in range(8)]
    + [i for i in range(12, 24) for _ in range(4)]
    + [i for i in range(24, 48) for _ in range(2)]
    + list(range(48, 64))
)
_D_LEN = [3] * 32 + [4] * 48 + [5] * 64 + [6] * 48 + [7] * 48 + [8] * 16


def lzhuf_decompress(data: bytes) -> bytes:
    out_size = struct.unpack_from("<I", data, 0)[0]
    src = data[4:]
    spos = 0
    getbuf = 0
    getlen = 0

    def getbit():
        nonlocal spos, getbuf, getlen
        while getlen <= 8:
            b = src[spos] if spos < len(src) else 0
            spos += 1
            getbuf |= (b << (8 - getlen)) & 0xFFFF
            getlen += 8
        bit = (getbuf >> 15) & 1
        getbuf = (getbuf << 1) & 0xFFFF
        getlen -= 1
        return bit

    def getbyte():
        nonlocal spos, getbuf, getlen
        while getlen <= 8:
            b = src[spos] if spos < len(src) else 0
            spos += 1
            getbuf |= (b << (8 - getlen)) & 0xFFFF
            getlen += 8
        val = (getbuf >> 8) & 0xFF
        getbuf = (getbuf << 8) & 0xFFFF
        getlen -= 8
        return val

    N, F, THRESHOLD = 4096, 60, 2
    N_CHAR = 256 - THRESHOLD + F  # 314
    T = N_CHAR * 2 - 1  # 627
    R = T - 1  # 626
    MAX_FREQ = 0x8000

    freq = [0] * (T + 1)
    prnt = [0] * (T + N_CHAR)
    son = [0] * T
    for i in range(N_CHAR):
        freq[i] = 1
        son[i] = i + T
        prnt[i + T] = i
    i, j = 0, N_CHAR
    while j <= R:
        freq[j] = freq[i] + freq[i + 1]
        son[j] = i
        prnt[i] = prnt[i + 1] = j
        i += 2
        j += 1
    freq[T] = 0xFFFF
    prnt[R] = 0

    def reconst():
        j_idx = 0
        for ii in range(T):
            if son[ii] >= T:
                freq[j_idx] = (freq[ii] + 1) >> 1
                son[j_idx] = son[ii]
                j_idx += 1
        ii = 0
        for jj in range(N_CHAR, T):
            kk = ii + 1
            fval = freq[jj] = freq[ii] + freq[kk]
            kk = jj - 1
            while fval < freq[kk]:
                kk -= 1
            kk += 1
            freq[kk + 1 : jj + 1] = freq[kk:jj]
            freq[kk] = fval
            son[kk + 1 : jj + 1] = son[kk:jj]
            son[kk] = ii
            ii += 2
        for ii in range(T):
            kk = son[ii]
            if kk >= T:
                prnt[kk] = ii
            else:
                prnt[kk] = prnt[kk + 1] = ii

    def update(c):
        if freq[R] == MAX_FREQ:
            reconst()
        c = prnt[c + T]
        while True:
            freq[c] += 1
            k = freq[c]
            l_idx = c + 1
            if k > freq[l_idx]:
                while k > freq[l_idx]:
                    l_idx += 1
                l_idx -= 1
                freq[c] = freq[l_idx]
                freq[l_idx] = k
                ii = son[c]
                prnt[ii] = l_idx
                if ii < T:
                    prnt[ii + 1] = l_idx
                jj = son[l_idx]
                son[l_idx] = ii
                prnt[jj] = c
                if jj < T:
                    prnt[jj + 1] = c
                son[c] = jj
                c = l_idx
            c = prnt[c]
            if c == 0:
                break

    def decode_char():
        c = son[R]
        while c < T:
            c += getbit()
            c = son[c]
        c -= T
        update(c)
        return c

    def decode_pos():
        c = getbyte()
        ii = _D_CODE[c] << 6
        jj = _D_LEN[c] - 2
        while jj > 0:
            c = ((c << 1) + getbit()) & 0xFFFF
            jj -= 1
        return ii | (c & 0x3F)

    text_buf = bytearray([0x20] * N)
    r = N - F
    out = bytearray()
    while len(out) < out_size:
        c = decode_char()
        if c < 256:
            out.append(c)
            text_buf[r] = c
            r = (r + 1) & (N - 1)
        else:
            ii = (r - decode_pos() - 1) & (N - 1)
            jj = c - 255 + THRESHOLD
            for k in range(jj):
                b = text_buf[(ii + k) & (N - 1)]
                out.append(b)
                text_buf[r] = b
                r = (r + 1) & (N - 1)
    return bytes(out)


def unpack_skn(skn_path: Path, out_dir: Path):
    raw = skn_path.read_bytes()
    dec = lzhuf_decompress(raw)
    ver, namelen, _, _ = struct.unpack_from("<4I", dec, 0)
    skip_map = {20000: 0, 30000: 256, 40000: 80, 50000: 48, 60000: 117, 70000: 69}
    off = 16 + skip_map.get(ver, 0)
    names = dec[off : off + namelen].decode("latin1").splitlines()
    off += namelen
    sizes = struct.unpack_from(f"<{len(names)}I", dec, off)
    off += 4 * len(names)

    ui_dir = out_dir / "ui"
    ui_dir.mkdir(parents=True, exist_ok=True)
    p = off
    for nm, sz in zip(names, sizes):
        chunk = dec[p : p + sz]
        p += sz
        low = nm.lower()
        if low.endswith(".ini"):
            (out_dir / "skin.ini").write_bytes(chunk)
        elif low.endswith(".bmp"):
            im = Image.open(io.BytesIO(chunk)).convert("RGBA")
            # Save both original PNG and magenta-keyed PNG for transparent UI widgets
            im.save(ui_dir / (Path(nm).stem + ".png"))
        else:
            (ui_dir / nm).write_bytes(chunk)
    print(f"[SKN] Unpacked {skn_path.name} -> {len(names)} files in {out_dir}")


# ---------------------------------------------------------------------------
# PE Resource Extractor (BITMAP, CURSOR, GROUP_CURSOR, ICON, GROUP_ICON)
# ---------------------------------------------------------------------------


def parse_pe_resources_by_type(path: Path):
    data = path.read_bytes()
    pe_off = struct.unpack_from("<I", data, 0x3C)[0]
    num_sec = struct.unpack_from("<H", data, pe_off + 6)[0]
    opt_sz = struct.unpack_from("<H", data, pe_off + 20)[0]
    magic = struct.unpack_from("<H", data, pe_off + 24)[0]
    dd_off = pe_off + 24 + (112 if magic == 0x20B else 96)
    rsrc_rva, _ = struct.unpack_from("<II", data, dd_off + 2 * 8)
    sec_off = pe_off + 24 + opt_sz
    sections = [
        struct.unpack_from("<IIII", data, sec_off + i * 40 + 8)
        for i in range(num_sec)
    ]

    def rva2off(rva):
        for vsz, va, rsz, roff in sections:
            if va <= rva < va + max(vsz, rsz):
                return roff + (rva - va)
        return None

    base = rva2off(rsrc_rva)

    def read_name(nid):
        if nid & 0x80000000:
            soff = base + (nid & 0x7FFFFFFF)
            slen = struct.unpack_from("<H", data, soff)[0]
            return data[soff + 2 : soff + 2 + slen * 2].decode("utf-16le", "replace")
        return nid

    by_type = {}
    nn, ni = struct.unpack_from("<HH", data, base + 12)
    for i in range(nn + ni):
        nid, sub = struct.unpack_from("<II", data, base + 16 + i * 8)
        rtype = read_name(nid)
        so = base + (sub & 0x7FFFFFFF)
        nn2, ni2 = struct.unpack_from("<HH", data, so + 12)
        items = {}
        for j in range(nn2 + ni2):
            nid2, sub2 = struct.unpack_from("<II", data, so + 16 + j * 8)
            rname = read_name(nid2)
            s2 = base + (sub2 & 0x7FFFFFFF)
            _, de = struct.unpack_from("<II", data, s2 + 16)
            drva, dsz, _, _ = struct.unpack_from("<IIII", data, base + de)
            doff = rva2off(drva)
            if doff is not None:
                items[rname] = data[doff : doff + dsz]
        by_type[rtype] = items
    return by_type


def dib_to_rgba(dib: bytes, magenta_key: bool = True, bottom_left_key: bool = False) -> Image.Image:
    bi_size = struct.unpack_from("<I", dib, 0)[0]
    bpp = struct.unpack_from("<H", dib, 14)[0]
    clr_used = struct.unpack_from("<I", dib, 32)[0]
    palette_sz = (clr_used if clr_used else (1 << bpp)) * 4 if bpp <= 8 else 0
    off = 14 + bi_size + palette_sz
    bmp = b"BM" + struct.pack("<IHHI", 14 + len(dib), 0, 0, off) + dib
    im = Image.open(io.BytesIO(bmp)).convert("RGBA")
    if magenta_key or bottom_left_key:
        px = im.load()
        key = im.getpixel((0, im.height - 1))[:3] if bottom_left_key else (255, 0, 255)
        for y in range(im.height):
            for x in range(im.width):
                r, g, b, a = px[x, y]
                if magenta_key and (r, g, b) == (255, 0, 255):
                    px[x, y] = (0, 0, 0, 0)
                elif bottom_left_key and (r, g, b) == key:
                    px[x, y] = (0, 0, 0, 0)
    return im


def extract_icon_dll(dll_path: Path, out_dir: Path):
    out_dir.mkdir(parents=True, exist_ok=True)
    res = parse_pe_resources_by_type(dll_path)
    bmps = res.get(2, {})
    for name, dib in bmps.items():
        im = dib_to_rgba(dib, magenta_key=True, bottom_left_key=False)
        fname = f"{name}.png"
        im.save(out_dir / fname)
    print(f"[DLL] Extracted {len(bmps)} icons from {dll_path.name} -> {out_dir}")


def extract_cursors_and_icons(exe_path: Path, cur_dir: Path, bmp_dir: Path, app_ico_path: Path):
    cur_dir.mkdir(parents=True, exist_ok=True)
    bmp_dir.mkdir(parents=True, exist_ok=True)
    res = parse_pe_resources_by_type(exe_path)

    # Extract main application .ico from RT_GROUP_ICON (14) + RT_ICON (3)
    groups = res.get(14, {})
    icons = res.get(3, {})
    if groups and icons:
        first_group = next(iter(groups.values()))
        _, rtype, count = struct.unpack_from("<HHH", first_group, 0)
        entries = []
        blobs = []
        for idx in range(count):
            w, h, cc, rsv, planes, bpp, sz, icon_id = struct.unpack_from(
                "<BBBBHHIH", first_group, 6 + idx * 14
            )
            blob = icons.get(icon_id)
            if blob:
                entries.append((w, h, cc, rsv, planes, bpp, len(blob)))
                blobs.append(blob)
        header = struct.pack("<HHH", 0, 1, len(entries))
        offset = 6 + 16 * len(entries)
        dir_bytes = bytearray()
        for w, h, cc, rsv, planes, bpp, sz in entries:
            dir_bytes += struct.pack("<BBBBHHII", w, h, cc, rsv, planes, bpp, sz, offset)
            offset += sz
        app_ico_path.parent.mkdir(parents=True, exist_ok=True)
        app_ico_path.write_bytes(header + bytes(dir_bytes) + b"".join(blobs))
        # Also save largest PNG icon
        try:
            im = Image.open(app_ico_path)
            im.save(app_ico_path.with_suffix(".png"))
        except Exception:
            pass

    # Extract custom cursors from RT_GROUP_CURSOR (12) + RT_CURSOR (1)
    cgroups = res.get(12, {})
    cursors = res.get(1, {})
    cur_meta = {}
    for gname, gdata in cgroups.items():
        _, _, count = struct.unpack_from("<HHH", gdata, 0)
        if count == 0:
            continue
        w, h, planes, bpp, sz, cid = struct.unpack_from("<HHHHIH", gdata, 6)
        cdata = cursors.get(cid)
        if not cdata or len(cdata) < 44:
            continue
        hx, hy = struct.unpack_from("<HH", cdata, 0)
        dib = cdata[4:]
        # Build single-entry .cur file so Pillow decodes XOR+AND mask accurately
        cur_w = w if w < 256 else 0
        cur_h = (h // 2) if (h // 2) < 256 else 0
        cur_bytes = (
            struct.pack("<HHH", 0, 2, 1)
            + struct.pack("<BBBBHHII", cur_w, cur_h, 0, 0, hx, hy, len(dib), 22)
            + dib
        )
        safe = str(gname)
        (cur_dir / f"{safe}.cur").write_bytes(cur_bytes)
        try:
            im = Image.open(io.BytesIO(cur_bytes)).convert("RGBA")
            im.save(cur_dir / f"{safe}.png")
            cur_meta[safe] = {"hotspot_x": hx, "hotspot_y": hy, "width": im.width, "height": im.height}
        except Exception:
            cur_meta[safe] = {"hotspot_x": hx, "hotspot_y": hy}

    (cur_dir / "cursors.json").write_text(json.dumps(cur_meta, indent=2), encoding="utf-8")

    # Extract named PE bitmaps
    bmps = res.get(2, {})
    for bname, dib in bmps.items():
        try:
            im = dib_to_rgba(dib, magenta_key=True, bottom_left_key=False)
            im.save(bmp_dir / f"{bname}.png")
        except Exception:
            pass
    print(
        f"[EXE] {exe_path.name}: {len(cur_meta)} cursors, {len(bmps)} bitmaps, app icon saved."
    )


def copy_data_files(root: Path):
    gms = root / "analysis" / "GameMaker Studio"
    gm8 = root / "analysis" / "GameMaker 8.1"
    res = root / "resources"

    # Skins .col palettes
    for skin_name in ("GMGreen", "GMHTML5", "GM8"):
        sdir = res / "skins" / skin_name
        sdir.mkdir(parents=True, exist_ok=True)
        shutil.copy2(gms / "skins" / f"{skin_name}.col", sdir / "palette.col")

    # Action .lib libraries (both GM8 and GMS)
    for dst_sub, src_dir in (("gm8", gm8 / "lib"), ("gms", gms / "lib")):
        dst = res / "lib" / dst_sub
        dst.mkdir(parents=True, exist_ok=True)
        for f in src_dir.glob("*.lib"):
            shutil.copy2(f, dst / f.name)

    # GML fnames, snippets, KeyBindings, Shaders
    data_dir = res / "data"
    data_dir.mkdir(parents=True, exist_ok=True)
    shutil.copy2(gm8 / "fnames", data_dir / "fnames_gm8.txt")
    shutil.copy2(gms / "fnames", data_dir / "fnames_gms.txt")
    shutil.copy2(gms / "snippets.txt", data_dir / "snippets.txt")
    shutil.copy2(gms / "KeyBindings.xml", data_dir / "KeyBindings.xml")

    shader_dst = data_dir / "shaders"
    shader_dst.mkdir(parents=True, exist_ok=True)
    for f in (gms / "Shaders").iterdir():
        if f.suffix in (".shader", "") and f.is_file():
            shutil.copy2(f, shader_dst / f.name)

    print("[DATA] Copied .col palettes, .lib action libraries, fnames, snippets, KeyBindings, shaders.")


def main():
    root = Path(__file__).resolve().parent.parent
    gms = root / "analysis" / "GameMaker Studio"
    gm8 = root / "analysis" / "GameMaker 8.1"
    res = root / "resources"

    # 1. Extract 337 icons for GMS (GMGreen/GMHTML5) and GM8
    extract_icon_dll(gms / "iconresources.dll", res / "icons" / "gms")
    extract_icon_dll(gms / "skins" / "GM8.dll", res / "icons" / "gm8")

    # 2. Unpack VCLSkin .skn archives
    unpack_skn(gms / "skins" / "GMGreen.skn", res / "skins" / "GMGreen")
    unpack_skn(gms / "skins" / "GMHTML5.skn", res / "skins" / "GMHTML5")

    # 3. Extract cursors, bitmaps, and app icons from both EXEs
    extract_cursors_and_icons(
        gms / "GameMaker-Studio.exe",
        res / "cursors" / "gms",
        res / "bitmaps" / "gms",
        res / "icons" / "app_gms.ico",
    )
    extract_cursors_and_icons(
        gm8 / "GameMaker.exe",
        res / "cursors" / "gm8",
        res / "bitmaps" / "gm8",
        res / "icons" / "app_gm8.ico",
    )

    # 4. Copy native data files
    copy_data_files(root)


if __name__ == "__main__":
    main()
