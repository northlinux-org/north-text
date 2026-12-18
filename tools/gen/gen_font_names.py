"""Generate MacRoman, platform language tags, and standard Macintosh and CFF glyph names."""

import ast
from hashlib import sha256
from html import unescape
import json
from locale import windows_locale
from pathlib import Path
import re
import sys
from urllib.request import urlopen


OUT = Path(__file__).resolve().parents[2] / "src/font/gen"
FONTOOLS = ("https://raw.githubusercontent.com/fonttools/fonttools/"
            "af032c141b452f47f35e93f1c5ca2004f133cdcf/Lib/fontTools")
SOURCES = [
    ("https://developer.apple.com/fonts/TrueType-Reference-Manual/RM06/Chap6post.html", None),
    (f"{FONTOOLS}/cffLib/__init__.py", "eb6be9711eeef1c138d3b91776e0309c5b6d1e7b280a90d0ec804afaa398150f"),
    (f"{FONTOOLS}/encodings/StandardEncoding.py", "128dc0184f0513fa7e215618b95d3decaa2e4ac17752b5e84513745f2bd86ebb"),
]


def read_source(index):
    url, expected = SOURCES[index]
    if len(sys.argv) > index + 1:
        raw = Path(sys.argv[index + 1]).read_bytes()
    else:
        with urlopen(url, timeout=30) as response:
            raw = response.read()
    if expected and sha256(raw).hexdigest() != expected:
        raise ValueError(f"Unexpected SHA-256 for {url}")
    return raw.decode("utf-8")


def lists(source, wanted):
    for node in ast.parse(source).body:
        if isinstance(node, ast.Assign) and isinstance(node.targets[0], ast.Name):
            name = node.targets[0].id
            if name in wanted:
                yield name, ast.literal_eval(node.value)


def array(name, ctype, entries, width):
    yield f"static const {ctype} {name}[] = {{"
    for i in range(0, len(entries), width):
        yield "    " + ", ".join(entries[i:i + width]) + ","
    yield "};\n"


def generate():
    text = read_source(0)
    matches = re.findall(r'<td>(\d+)</td>\s*<td class="description">([.A-Za-z0-9]+)</td>', text)
    start = next(i for i, match in enumerate(matches) if match == ("0", ".notdef"))
    post = matches[start:start + 258]
    if [(int(key)) for key, _ in post] != list(range(258)):
        raise ValueError("invalid standard Macintosh glyph order")
    names = ["/* Standard Macintosh glyph order, MacRoman, and Windows language identifiers. */"]
    names.extend(array("mac_post_names", "char *const", [json.dumps(unescape(n)) for _, n in post], 6))
    roman = [f"0x{ord(bytes([n]).decode('mac_roman')):04X}u" for n in range(128, 256)]
    names.extend(array("mac_roman", "uint16_t", roman, 8))
    tags = [f'{{0x{key:04X}u, "{value.replace("_", "-")}"}}'
            for key, value in sorted(windows_locale.items()) if 0 <= key <= 0xFFFF]
    names.extend(array("windows_languages", "NtLanguageId", tags, 4))
    (OUT / "nt_font_names.inc").write_text("\n".join(names), encoding="ascii", newline="\n")

    keys = ("cffStandardStrings", "cffISOAdobeStrings", "cffIExpertStrings", "cffExpertSubsetStrings")
    values = dict(lists(read_source(1), keys))
    standard = values[keys[0]]
    sid = {name: i for i, name in enumerate(standard)}
    encoding = dict(lists(read_source(2), ("StandardEncoding",)))["StandardEncoding"]
    if len(standard) != 391 or len(encoding) != 256:
        raise ValueError("invalid CFF names or encoding")
    cff = ["/* Adobe CFF specification standard strings, charsets, and StandardEncoding. */"]
    cff.extend(array("cff_standard_strings", "char *const", list(map(json.dumps, standard)), 6))
    for key, name in zip(keys[2:], ("cff_expert_charset", "cff_expert_subset")):
        cff.extend(array(name, "uint16_t", [str(sid[glyph]) for glyph in values[key]], 12))
    cff.extend(array("cff_standard_encoding", "uint16_t", [str(sid[glyph]) for glyph in encoding], 12))
    (OUT / "nt_cff_names.inc").write_text("\n".join(cff), encoding="ascii", newline="\n")


if __name__ == "__main__":
    generate()
