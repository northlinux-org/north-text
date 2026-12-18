"""Generate deterministic font fixtures without a font-engine dependency."""

from pathlib import Path
from struct import pack
import zlib


OUTPUT = Path(__file__).resolve().parents[2] / "tests/fonts/synthetic"


def checksum(data):
    return sum(int.from_bytes(data[i:i + 4].ljust(4, b"\0"), "big")
               for i in range(0, len(data), 4)) & 0xFFFFFFFF


def directory(count, flavor):
    power = 1 << (count.bit_length() - 1)
    return pack(">IHHHH", flavor, count, power * 16, power.bit_length() - 1,
                (count - power) * 16)


def tables():
    head = pack(">IIIIHHqqhhhhHHhhh", 65536, 65536, 0, 0x5F0F3CF5, 0, 1000,
                0, 0, 0, 0, 300, 400, 0, 8, 2, 0, 0)
    hhea = pack(">IhhhHhhh8hH", 65536, 800, -200, 100, 600, 0, 0, 300,
                1, 0, 0, 0, 0, 0, 0, 0, 2)
    maxp = pack(">I14H", 65536, 2, 3, 1, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0)
    glyph = pack(">5hHH", 1, 0, 0, 300, 400, 2, 0) + b"\x31\x21\x01"
    glyph += pack(">hhh", 300, -150, 400) + b"\0"
    cmap4 = pack(">14H", 4, 32, 0, 4, 4, 1, 0, 65, 65535, 0, 65, 65535, 65472, 1)
    cmap4 += pack(">HH", 0, 0)
    cmap12 = pack(">HHIIIIII", 12, 0, 28, 0, 1, 65, 65, 1)
    cmap14 = (pack(">HII", 14, 38, 1) + bytes([0, 0xFE, 0x0F]) + pack(">2I", 21, 29)
              + pack(">I4B", 1, 0, 0, 65, 0) + pack(">I3BH", 1, 0, 0, 66, 1))
    name = "North Fixture".encode("utf-16-be")
    stat = (pack(">HHHHIHIH", 1, 2, 8, 1, 20, 1, 28, 2) + pack(">4sHHH", b"wght", 256, 0, 2)
            + pack(">HHHHi", 1, 0, 0, 257, 400 << 16))
    script_list = (pack(">H4sH", 1, b"latn", 8) + pack(">HH4sH", 10, 1, b"ENG ", 18)
                   + pack(">4H", 0, 0xFFFF, 1, 0) + pack(">4H", 0, 0xFFFF, 1, 0))
    feature_list = pack(">H4sHHH", 1, b"liga", 8, 0, 0)
    gsub = pack(">IHHH", 65536, 10, 10 + len(script_list), 10 + len(script_list) + len(feature_list))
    gsub += script_list + feature_list + pack(">H", 0)
    base = (pack(">4H", 1, 0, 8, 0) + pack(">3H", 4, 10, 1) + b"romn" +
            pack(">H4sH", 1, b"latn", 8) + pack(">3H", 6, 0, 0) + pack(">3H", 0, 1, 6) +
            pack(">Hh", 1, -8))
    return {
        b"head": head, b"hhea": hhea, b"maxp": maxp,
        b"hmtx": pack(">HhHh", 500, 0, 600, 0),
        b"loca": pack(">HHH", 0, 0, len(glyph) // 2), b"glyf": glyph,
        b"cmap": (pack(">HHHHIHHIHHI", 0, 3, 0, 5, 28 + len(cmap4) + len(cmap12),
                       3, 1, 28, 3, 10, 28 + len(cmap4)) + cmap4 + cmap12 + cmap14),
        b"name": pack(">9H", 0, 1, 18, 3, 1, 0x409, 1, len(name), 0) + name,
        b"post": pack(">8I5H", 0x20000, 0, 0, 0, 0, 0, 0, 0, 2, 0, 258, 0, 0)[:-4] + b"\x05north",
        b"STAT": stat, b"BASE": base, b"GSUB": gsub,
    }


def sfnt(values, collection=False, flavor=65536):
    prefix = pack(">4sIIII", b"ttcf", 0x10000, 2, 20, 32 + 16 * len(values)) if collection else b""
    header = directory(len(values), flavor)
    length = len(header) + 16 * len(values)
    offset = len(prefix) + length * (2 if collection else 1)
    records = bytearray()
    body = bytearray()
    head = 0
    for tag, data in sorted(values.items()):
        if tag == b"head":
            head = len(body)
        records += pack(">4sIII", tag, checksum(data), offset + len(body), len(data))
        body += data.ljust((len(data) + 3) & ~3, b"\0")
    dirs = (header + records) * (2 if collection else 1)
    if not collection:
        body[head + 8:head + 12] = pack(">I", (0xB1B0AFBA - checksum(dirs + body)) & 0xFFFFFFFF)
    return prefix + dirs + body


def woff(values):
    offset = 44 + 20 * len(values)
    records = bytearray()
    body = bytearray()
    for tag, data in sorted(values.items()):
        compressed = zlib.compress(data)
        stored = compressed if len(compressed) < len(data) else data
        records += pack(">4sIIII", tag, offset + len(body), len(stored), len(data), checksum(data))
        body += stored.ljust((len(stored) + 3) & ~3, b"\0")
    header = pack(">4sIIHHIHHIIIII", b"wOFF", 65536, offset + len(body), len(values), 0,
                  len(sfnt(values)), 1, 0, 0, 0, 0, 0, 0)
    return header + records + body


def cff_index(items, cff2=False):
    count = pack(">I" if cff2 else ">H", len(items))
    if not items:
        return count
    offsets = [1]
    for item in items:
        offsets.append(offsets[-1] + len(item))
    return count + b"\x01" + bytes(offsets) + b"".join(items)


def cff_font(values, matrix=b""):
    cff = dict(values)
    del cff[b"glyf"], cff[b"loca"], cff[b"post"]
    cff[b"maxp"] = pack(">IH", 0x5000, 2)
    header = b"\x01\x00\x04\x01" + cff_index([b"NorthFixture"])
    global_subr = bytes([239, 139, 189, 239, 89, 239, 8, 11])
    suffix = cff_index([]) + cff_index([global_subr])
    top_size = len(cff_index([bytes(6) + matrix]))
    top = cff_index([b"\x1d" + pack(">I", len(header) + top_size + len(suffix)) + b"\x11" + matrix])
    cff[b"CFF "] = header + top + suffix + cff_index([b"\x0e", b"\x8b\x8b\x15\x20\x1d\x0e"])
    return cff


def variation_store(deltas):
    return (pack(">HIHI", 1, 12, 1, 28) + pack(">8h", 2, 1, 0, 16384, 16384, 0, 0, 0)
            + pack(">4H", len(deltas), 1, 1, 0) + pack(f">{len(deltas)}h", *deltas))


def legacy_cmaps(cmap4):
    roman = bytearray(256)
    roman[0x8E] = 1
    keys = [0] * 256
    keys[0x81] = 8
    return [
        (0, 1, 0, pack(">3H", 0, 262, 0) + roman),
        (2, 0, 0, pack(">3H256H9H", 2, 536, 0, *keys, 0, 0, 0, 0, 0x40, 1, 0, 2, 1)),
        (4, 3, 1, cmap4),
        (6, 0, 3, pack(">6H", 6, 12, 0, 65, 1, 1)),
        (10, 0, 4, pack(">2H4IH", 10, 0, 22, 0, 0x10000, 1, 1)),
        (13, 0, 6, pack(">2H6I", 13, 0, 28, 0, 1, 0x10000, 0x10001, 1)),
    ]


def composite_font(values):
    composite = pack(">5hHH6h", -1, 100, 50, 500, 350, 0x1687, 1, 500, 50,
                     0, 16384, -16384, 0)
    triangle = values[b"glyf"]
    off_curve = triangle[:14] + bytes([0x70, 0x20, 0]) + triangle[17:]
    values = dict(values)
    values[b"glyf"] = triangle + composite + off_curve
    values[b"loca"] = pack(">5H", 0, 0, len(triangle) // 2, (len(triangle) + len(composite)) // 2,
                           len(values[b"glyf"]) // 2)
    values[b"maxp"] = pack(">I14H", 65536, 4, 3, 1, 3, 1, 2, 0, 0, 0, 0, 0, 0, 1, 1)
    values[b"hhea"] = values[b"hhea"][:-2] + pack(">H", 4)
    values[b"hmtx"] += pack(">HhHh", 900, 100, 600, 0)
    values[b"head"] = values[b"head"][:40] + pack(">h", 500) + values[b"head"][42:]
    values[b"post"] = pack(">I", 0x30000) + values[b"post"][4:32]
    return values


def glyph_variations(deltas, flags):
    variation = pack(">HHHHhh", 1, 12, len(deltas), flags, 16384, 0) + deltas
    if len(variation) % 2:
        variation += b"\0"
    return (pack(">HHHHIHHI", 1, 0, 2, 0, 26, 2, 0, 26)
            + pack(">3H", 0, 0, len(variation) // 2) + variation)


def cff2_font(values):
    cff = dict(values)
    for tag in (b"glyf", b"loca", b"post", b"gvar", b"cvar", b"cvt "):
        del cff[tag]
    cff[b"maxp"] = pack(">IH", 0x5000, 2)
    glyphs = cff_index([b"", bytes([139, 139, 21, 239, 189, 140, 16, 139, 139, 247, 92, 5])],
                       cff2=True)
    store = variation_store([])
    vstore = pack(">H", len(store)) + store
    globals_index = cff_index([], cff2=True)
    glyphs_offset = 5 + 19 + len(globals_index)
    vstore_offset = glyphs_offset + len(glyphs)
    fd_offset = vstore_offset + len(vstore)
    top = (pack(">BIB", 29, glyphs_offset, 17) + pack(">BIB", 29, vstore_offset, 24)
           + pack(">BIBB", 29, fd_offset, 12, 36))
    cff[b"CFF2"] = (pack(">BBBH", 2, 0, 5, len(top)) + top + globals_index + glyphs + vstore
                    + cff_index([bytes([139, 139, 18])], cff2=True))
    return cff


def base128(value):
    digits = [value & 127]
    value >>= 7
    while value:
        digits.append(128 | (value & 127))
        value >>= 7
    return bytes(reversed(digits))


def woff2(values, flavor=65536, collection=False, transformed=False):
    records = bytearray()
    stores = bytearray()
    known = {b"cmap": 0, b"head": 1, b"hhea": 2, b"hmtx": 3, b"maxp": 4, b"name": 5,
             b"glyf": 10, b"loca": 11, b"CFF ": 13}
    transforms = {}
    if transformed:
        streams = (pack(">hh", 0, 1), b"\x03", bytes([1, 13, 122]),
                   bytes([0, 44, 0x09, 0x61, 0x90, 0]), b"", b"\0" * 4, b"")
        transforms = {b"glyf": pack(">HHHH7I", 0, 0, 2, 0, *map(len, streams)) + b"".join(streams),
                      b"loca": b"", b"hmtx": b"\x03" + pack(">HH", 500, 600)}
    table_order = sorted(values)
    if b"loca" in table_order:
        table_order.remove(b"loca")
    if b"glyf" in table_order:
        table_order.insert(table_order.index(b"glyf") + 1, b"loca")
    for tag in table_order:
        data = values[tag]
        mode = 3 if tag in (b"glyf", b"loca") and not transformed else 0
        if tag == b"hmtx" and transformed:
            mode = 1
        index = known.get(tag, 63)
        records.append((mode << 6) | index)
        if index == 63:
            records += tag
        records += base128(len(data))
        if tag in transforms:
            data = transforms[tag]
            records += base128(len(data))
        stores += data
    if collection:
        entries = pack(">BI", len(values), flavor) + bytes(range(len(values)))
        records += pack(">IB", 0x10000, 2) + entries * 2
    compressed = (0x100000 | ((len(stores) - 1) << 4)).to_bytes(3, "little") + stores + b"\x03"
    header = pack(">4sIIHHIIHHIIIII", b"wOF2", 0x74746366 if collection else flavor,
                  48 + len(records) + len(compressed), len(values), 0,
                  len(sfnt(values, collection, flavor)), len(compressed), 1, 0, 0, 0, 0, 0, 0)
    return header + records + compressed


if __name__ == "__main__":
    OUTPUT.mkdir(parents=True, exist_ok=True)
    data = tables()
    (OUTPUT / "synth_ttf.ttf").write_bytes(sfnt(data))
    (OUTPUT / "synth_composite.ttf").write_bytes(sfnt(composite_font(data)))
    for fmt, platform, encoding, subtable in legacy_cmaps(data[b"cmap"][28:60]):
        legacy = dict(data)
        legacy[b"cmap"] = pack(">4HI", 0, 1, platform, encoding, 12) + subtable
        (OUTPUT / f"synth_cmap{fmt}.ttf").write_bytes(sfnt(legacy))
    (OUTPUT / "synth_ttc.ttc").write_bytes(sfnt(data, collection=True))
    (OUTPUT / "synth_ttf.woff").write_bytes(woff(data))
    axis = lambda tag, low, default, high, name: pack(
        ">4siiiHH", tag, low << 16, default << 16, high << 16, 0, name)
    variable = dict(data)
    variable[b"fvar"] = (pack(">8H", 1, 0, 16, 2, 2, 20, 1, 14)
                         + axis(b"wght", 100, 400, 900, 256)
                         + axis(b"opsz", 8, 12, 72, 257)
                         + pack(">HHiiH", 258, 0, 700 << 16, 24 << 16, 0xFFFF))
    identity = pack(">Hhhhhhh", 3, -16384, -16384, 0, 0, 16384, 16384)
    variable[b"avar"] = pack(">4H", 1, 0, 0, 2) + identity * 2
    deltas = bytes([6, 0, 40, 0, 0, 50, 0, 0, 0x86])
    variable[b"gvar"] = glyph_variations(deltas, 0x8000)
    variable[b"cvt "] = pack(">hh", 10, 20)
    variation = bytes([1, 4, 0])
    variable[b"cvar"] = pack(">HHHHHHhh", 1, 0, 1, 16, len(variation), 0x8000, 16384, 0) + variation
    (OUTPUT / "synth_vf_ttf.ttf").write_bytes(sfnt(variable))
    interpolated = dict(variable)
    interpolated[b"gvar"] = glyph_variations(bytes([1, 0, 1, 0, 40, 0x80]), 0xA000)
    (OUTPUT / "synth_iup.ttf").write_bytes(sfnt(interpolated))
    metrics = dict(variable)
    metrics[b"gvar"] = glyph_variations(
        bytes([6, 40, 40, 40, 0, 50, 0, 0, 6, 0, 0, 0, 0, 0, 10, 0]), 0x8000)
    metrics[b"avar"] = (pack(">4H", 2, 0, 0, 2) + identity * 2
                        + pack(">2I", 0, 8 + 2 * len(identity) + 8)
                        + variation_store([0, 4096]))
    metrics[b"HVAR"] = pack(">5I", 65536, 20, 0, 0, 0) + variation_store([0, 60])
    metrics[b"VVAR"] = pack(">6I", 65536, 24, 0, 0, 0, 0) + variation_store([0, 80])
    metrics[b"MVAR"] = (pack(">6H4s2H", 1, 0, 0, 8, 1, 20, b"hasc", 0, 0)
                        + variation_store([100]))
    metrics[b"vhea"] = pack(">IhhhHhhh8hH", 65536, 500, -500, 0, 1000, 0, 0, 400,
                            0, 0, 0, 0, 0, 0, 0, 0, 2)
    metrics[b"vmtx"] = pack(">HhHh", 1000, 100, 1000, 100)
    (OUTPUT / "synth_var_metrics.ttf").write_bytes(sfnt(metrics))
    cff2 = cff2_font(variable)
    (OUTPUT / "synth_cff2.otf").write_bytes(sfnt(cff2, flavor=0x4F54544F))
    cff = cff_font(data)
    (OUTPUT / "synth_cff.otf").write_bytes(sfnt(cff, flavor=0x4F54544F))
    matrix = bytes.fromhex("1e0a002f 8b 8b 1e1c3f 1e0a01ff 1ee0a02f 0c07")
    (OUTPUT / "synth_cff_matrix.otf").write_bytes(sfnt(cff_font(data, matrix), flavor=0x4F54544F))
    (OUTPUT / "synth_cff.otc").write_bytes(sfnt(cff, collection=True, flavor=0x4F54544F))
    (OUTPUT / "synth_cff.woff2").write_bytes(woff2(cff, flavor=0x4F54544F))
    (OUTPUT / "synth_ttf.woff2").write_bytes(woff2(data, transformed=True))
    (OUTPUT / "synth_ttc.woff2").write_bytes(woff2(data, collection=True, transformed=True))
