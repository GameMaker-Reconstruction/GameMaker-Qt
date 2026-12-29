#!/usr/bin/env python3
"""
Dump all Delphi TPF0 binary DFM forms from GameMaker-Studio.exe (GMS 1.4)
and GameMaker.exe (GM 8.1) into structured JSON layout blueprints, and
extract embedded TImageList / Picture / Glyph bitmaps.
"""

import io
import json
import os
import struct
import sys
from pathlib import Path
from PIL import Image, ImageFile

ImageFile.LOAD_TRUNCATED_IMAGES = True


def parse_pe_rcdata(exe_path: Path):
    """Return list of (name_str, raw_bytes) for all RT_RCDATA (type 10) entries."""
    data = exe_path.read_bytes()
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
        return str(nid)

    entries = []
    nn, ni = struct.unpack_from("<HH", data, base + 12)
    for i in range(nn + ni):
        nid, sub = struct.unpack_from("<II", data, base + 16 + i * 8)
        if not (nid & 0x80000000) and nid == 10:  # RT_RCDATA
            so = base + (sub & 0x7FFFFFFF)
            nn2, ni2 = struct.unpack_from("<HH", data, so + 12)
            for j in range(nn2 + ni2):
                nid2, sub2 = struct.unpack_from("<II", data, so + 16 + j * 8)
                rname = read_name(nid2)
                s2 = base + (sub2 & 0x7FFFFFFF)
                _, de = struct.unpack_from("<II", data, s2 + 16)
                drva, dsz, _, _ = struct.unpack_from("<IIII", data, base + de)
                doff = rva2off(drva)
                if doff is not None:
                    entries.append((rname, data[doff : doff + dsz]))
    return entries


class DfmParser:
    def __init__(self, data: bytes, on_binary=None):
        self.d = data
        self.p = 4  # skip 'TPF0'
        self.on_binary = on_binary

    def ru8(self):
        v = self.d[self.p]
        self.p += 1
        return v

    def ri8(self):
        v = struct.unpack_from("<b", self.d, self.p)[0]
        self.p += 1
        return v

    def ri16(self):
        v = struct.unpack_from("<h", self.d, self.p)[0]
        self.p += 2
        return v

    def ri32(self):
        v = struct.unpack_from("<i", self.d, self.p)[0]
        self.p += 4
        return v

    def ru32(self):
        v = struct.unpack_from("<I", self.d, self.p)[0]
        self.p += 4
        return v

    def ri64(self):
        v = struct.unpack_from("<q", self.d, self.p)[0]
        self.p += 8
        return v

    def rsstr(self):
        n = self.ru8()
        s = self.d[self.p : self.p + n].decode("latin1", "replace")
        self.p += n
        return s

    def rval(self, prop_path=""):
        t = self.ru8()
        if t == 0:
            return None
        if t == 1:  # vaList
            lst = []
            while self.d[self.p] != 0:
                lst.append(self.rval(prop_path))
            self.p += 1
            return lst
        if t == 2:
            return self.ri8()
        if t == 3:
            return self.ri16()
        if t == 4:
            return self.ri32()
        if t == 5:  # vaExtended
            raw = self.d[self.p : self.p + 10]
            self.p += 10
            return {"_type": "extended", "hex": raw.hex()}
        if t == 6:
            return self.rsstr()
        if t == 7:
            return self.rsstr()
        if t == 8:
            return False
        if t == 9:
            return True
        if t == 10:  # vaBinary
            n = self.ru32()
            raw = self.d[self.p : self.p + n]
            self.p += n
            if self.on_binary:
                self.on_binary(prop_path, raw)
            return {"_type": "binary", "size": n, "magic": raw[:4].hex()}
        if t == 11:  # vaSet
            s = []
            while True:
                nm = self.rsstr()
                if not nm:
                    break
                s.append(nm)
            return s
        if t == 12:  # vaLString
            n = self.ru32()
            s = self.d[self.p : self.p + n].decode("latin1", "replace")
            self.p += n
            return s
        if t == 13:
            return None
        if t == 14:  # vaCollection
            items = []
            while self.d[self.p] != 0:
                if self.d[self.p] in (2, 3, 4):
                    self.rval(prop_path)
                assert self.ru8() == 1
                props = {}
                while self.d[self.p] != 0:
                    pn = self.rsstr()
                    props[pn] = self.rval(f"{prop_path}.{pn}")
                self.p += 1
                items.append(props)
            self.p += 1
            return items
        if t == 15:
            v = struct.unpack_from("<f", self.d, self.p)[0]
            self.p += 4
            return v
        if t == 16:
            return self.ri64() / 10000.0
        if t == 17:
            v = struct.unpack_from("<d", self.d, self.p)[0]
            self.p += 8
            return v
        if t == 18:  # vaWString
            n = self.ru32()
            s = self.d[self.p : self.p + n * 2].decode("utf-16le", "replace")
            self.p += n * 2
            return s
        if t == 19:
            return self.ri64()
        if t == 20:  # vaUTF8String
            n = self.ru32()
            s = self.d[self.p : self.p + n].decode("utf-8", "replace")
            self.p += n
            return s
        if t == 21:
            v = struct.unpack_from("<d", self.d, self.p)[0]
            self.p += 8
            return v
        raise ValueError(f"Unknown DFM value type {t} at offset {self.p - 1}")

    def robj(self, path=""):
        if self.d[self.p] & 0xF0 == 0xF0:
            flags = self.ru8() & 0x0F
            if flags & 2:
                self.rval(path)
        cls = self.rsstr()
        name = self.rsstr()
        cur_path = f"{path}/{cls}:{name}" if path else f"{cls}:{name}"
        props = {}
        while self.d[self.p] != 0:
            pn = self.rsstr()
            props[pn] = self.rval(f"{cur_path}.{pn}")
        self.p += 1
        children = []
        while self.d[self.p] != 0:
            children.append(self.robj(cur_path))
        self.p += 1
        return {"class": cls, "name": name, "props": props, "children": children}


def decode_imagelist_stream(raw: bytes, out_dir: Path):
    """
    Decode Windows ImageList_Write ('IL') binary stream embedded in Delphi TImageList.Bitmap.
    Saves each individual frame as PNG with proper mask transparency.
    """
    il_pos = raw.find(b"IL", 0, 16)
    if il_pos == -1 or len(raw) - il_pos < 28:
        return 0
    raw = raw[il_pos:]
    _ver, c_image, _c_alloc, _c_grow, cx, cy, _bk, flags = struct.unpack_from(
        "<HHHHHHHI", raw, 2
    )
    bm1 = raw.find(b"BM", 20, 64)
    if bm1 == -1 or c_image == 0 or cx == 0 or cy == 0:
        return 0
    # Windows ImageList_Write sets bfSize to header-only (54 or 62), so compute real BMP slice from DIB header
    def read_il_bmp(buf, offset):
        if offset + 54 > len(buf) or buf[offset : offset + 2] != b"BM":
            return None, offset
        bf_off = struct.unpack_from("<I", buf, offset + 10)[0]
        w, h = struct.unpack_from("<ii", buf, offset + 18)
        bpp = struct.unpack_from("<H", buf, offset + 28)[0]
        stride = ((abs(w) * bpp + 31) // 32) * 4
        total = bf_off + stride * abs(h)
        chunk = bytearray(buf[offset : offset + total])
        if len(chunk) < total:
            return None, offset + len(chunk)
        struct.pack_into("<I", chunk, 2, total)  # patch bfSize so Pillow reads full pixel data
        return Image.open(io.BytesIO(bytes(chunk))), offset + total

    color_raw, next_off = read_il_bmp(raw, bm1)
    if color_raw is None:
        return 0
    color_img = color_raw.convert("RGBA")

    mask_img = None
    bm2 = raw.find(b"BM", next_off)
    if bm2 != -1:
        m_raw, _ = read_il_bmp(raw, bm2)
        if m_raw is not None:
            mask_img = m_raw.convert("1")

    cols = max(1, color_img.width // cx)
    out_dir.mkdir(parents=True, exist_ok=True)
    saved = 0
    for idx in range(c_image):
        col = idx % cols
        row = idx // cols
        x0, y0 = col * cx, row * cy
        if y0 + cy > color_img.height or x0 + cx > color_img.width:
            break
        tile = color_img.crop((x0, y0, x0 + cx, y0 + cy))
        px = tile.load()
        mpx = mask_img.crop((x0, y0, x0 + cx, y0 + cy)).load() if mask_img is not None else None
        for y in range(cy):
            for x in range(cx):
                r, g, b, a = px[x, y]
                if (mpx is not None and mpx[x, y] != 0) or (r == 255 and g == 0 and b == 255):
                    px[x, y] = (0, 0, 0, 0)
        tile.save(out_dir / f"{idx:03d}.png")
        saved += 1
    return saved


def decode_delphi_bitmap_blob(raw: bytes):
    """Extract BMP or ICO/PNG from Delphi Glyph.Data / Picture.Data blobs."""
    # TBitmap binary format: u32 total_len + 'BM'...
    if len(raw) > 10 and raw[4:6] == b"BM":
        return ("bmp", raw[4:])
    # TPicture format: PascalString(ClassName) + u32 len + payload
    if len(raw) > 10:
        n = raw[0]
        if 1 <= n <= 32:
            cls = raw[1 : 1 + n].decode("latin1", "replace")
            if cls == "TBitmap" and raw[1 + n + 4 : 1 + n + 6] == b"BM":
                return ("bmp", raw[1 + n + 4 :])
            if cls == "TIcon":
                return ("ico", raw[1 + n + 4 :])
            if cls in ("TPngImage", "TPNGObject"):
                png_pos = raw.find(b"\x89PNG", 1 + n)
                if png_pos != -1:
                    return ("png", raw[png_pos:])
                return ("png", raw[1 + n :])
            if cls == "TJPEGImage":
                jpg_pos = raw.find(b"\xff\xd8", 1 + n)
                if jpg_pos != -1:
                    return ("jpg", raw[jpg_pos:])
                return ("jpg", raw[1 + n + 4 :])
    if raw[:2] == b"BM":
        return ("bmp", raw)
    return None


def dump_exe(exe_path: Path, dfm_out_dir: Path, il_out_dir: Path):
    dfm_out_dir.mkdir(parents=True, exist_ok=True)
    rcdata = parse_pe_rcdata(exe_path)
    form_count = 0
    il_total = 0
    img_total = 0

    for rname, raw in rcdata:
        if raw[:4] != b"TPF0":
            continue

        def handle_binary(prop_path: str, blob: bytes):
            nonlocal il_total, img_total
            if prop_path.endswith(".Bitmap") and blob.find(b"IL", 0, 16) != -1:
                parts = prop_path.split("/")
                form_part = parts[0].split(":")[0]
                comp_part = parts[-1].split(".")[0].split(":")[-1]
                try:
                    n = decode_imagelist_stream(blob, il_out_dir / f"{form_part}_{comp_part}")
                    il_total += n
                except Exception:
                    pass
            elif prop_path.endswith((".Glyph.Data", ".Picture.Data")):
                dec = decode_delphi_bitmap_blob(blob)
                if dec:
                    kind, payload = dec
                    safe = prop_path.replace("/", "_").replace(":", "_").replace(".", "_")
                    pic_dir = il_out_dir / "_pictures"
                    pic_dir.mkdir(parents=True, exist_ok=True)
                    if kind == "bmp":
                        try:
                            im = Image.open(io.BytesIO(payload)).convert("RGBA")
                            # Apply classic VCL bottom-left pixel transparency for small glyphs
                            if "Glyph" in prop_path:
                                key = im.getpixel((0, im.height - 1))
                                px = im.load()
                                for y in range(im.height):
                                    for x in range(im.width):
                                        if px[x, y][:3] == key[:3]:
                                            px[x, y] = (0, 0, 0, 0)
                            im.save(pic_dir / f"{safe}.png")
                            img_total += 1
                        except Exception:
                            pass
                    elif kind == "jpg":
                        try:
                            im = Image.open(io.BytesIO(payload)).convert("RGBA")
                            im.save(pic_dir / f"{safe}.png")
                            img_total += 1
                        except Exception:
                            (pic_dir / f"{safe}.jpg").write_bytes(payload)
                            img_total += 1
                    else:
                        (pic_dir / f"{safe}.{kind}").write_bytes(payload)
                        img_total += 1

        try:
            tree = DfmParser(raw, on_binary=handle_binary).robj()
            out_file = dfm_out_dir / f"{tree['class']}.json"
            out_file.write_text(json.dumps(tree, indent=2), encoding="utf-8")
            form_count += 1
        except Exception as exc:
            print(f"  [WARN] Failed to parse DFM {rname}: {exc}", file=sys.stderr)

    print(
        f"[{exe_path.name}] Parsed {form_count} DFM forms, "
        f"{il_total} TImageList icons, {img_total} embedded pictures."
    )


def main():
    root = Path(__file__).resolve().parent.parent
    dump_exe(
        root / "analysis" / "GameMaker Studio" / "GameMaker-Studio.exe",
        root / "docs" / "dfm_reference" / "gms",
        root / "resources" / "imagelists" / "gms",
    )
    dump_exe(
        root / "analysis" / "GameMaker 8.1" / "GameMaker.exe",
        root / "docs" / "dfm_reference" / "gm81",
        root / "resources" / "imagelists" / "gm81",
    )


if __name__ == "__main__":
    main()
