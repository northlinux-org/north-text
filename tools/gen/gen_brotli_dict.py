"""Extract the Brotli dictionary, transforms, and context data from RFC 7932."""

import ast
from hashlib import sha256
from pathlib import Path
import re
import sys
from urllib.request import urlopen
import zlib


ROOT = Path(__file__).resolve().parents[2]
RFC = "https://www.rfc-editor.org/rfc/rfc7932.txt"
RFC_SHA256 = "394abd1879e016f4eac89512c2acaf92f7b2d67feb8ab58b6b118c213be07146"
STRING = r'"(?:\\.|[^"\\])*"'


def emit(name, data, output):
    output.append(f"static const uint8_t {name}[] = {{")
    for start in range(0, len(data), 16):
        output.append("    " + ", ".join(str(b) for b in data[start:start + 16]) + ",")
    output.append("};\n")


def generate(raw):
    if sha256(raw).hexdigest() != RFC_SHA256:
        raise ValueError("RFC 7932 SHA-256 mismatch")
    text = raw.decode("ascii")
    appendix = text.split("\nAppendix A.  Static Dictionary Data\n")[1]
    dictionary_text, appendix = appendix.split("\nAppendix B.  List of Word Transformations\n")
    dictionary = bytes.fromhex("".join(re.findall(r"^      ([0-9a-f]+)$", dictionary_text, re.M)))
    if len(dictionary) != 122784 or zlib.crc32(dictionary) != 0x5136CB04:
        raise ValueError("RFC 7932 dictionary checksum")
    transformations = bytearray()
    offsets = []
    for index, prefix, op, suffix in re.findall(
            rf"^\s*(\d+)\s+({STRING})\s+(\w+)\s+({STRING})$", appendix, re.M):
        if int(index) != len(offsets):
            raise ValueError("nonsequential transform ID")
        offsets.append(len(transformations))
        if op.startswith("OmitFirst"):
            tag = 2 + int(op[-1])
        elif op.startswith("OmitLast"):
            tag = 11 + int(op[-1])
        else:
            tag = {"Identity": 0, "FermentFirst": 1, "FermentAll": 2}[op]
        transformations.extend(ast.literal_eval(prefix).encode("latin1") + bytes((0, tag)) +
                               ast.literal_eval(suffix).encode("latin1") + b"\0")
    if len(offsets) != 121 or zlib.crc32(transformations) != 0x3D965F81:
        raise ValueError("RFC 7932 transform checksum")
    output = ["/* Generated data from RFC 7932, sections 7 and 8 and Appendices A and B. */"]
    emit("brotli_dictionary", dictionary, output)
    emit("brotli_transforms", transformations, output)
    output.append("static const uint16_t brotli_transform_offsets[] = {")
    for i in range(0, len(offsets), 12):
        output.append("    " + ", ".join(str(x) for x in offsets[i:i + 12]) + ",")
    output.append("};\n")
    for i, crc in enumerate((0x8E91EFB7, 0xD01A32F4, 0x0DD7A0D6)):
        part = text.split(f"      Lut{i} :=\n")[1]
        lines = re.findall(r"^\s+(\d+(?:,\s*\d+){15}),?$", part, re.M)[:16]
        values = bytes(int(v) for line in lines for v in line.split(","))
        if len(values) != 256 or zlib.crc32(values) != crc:
            raise ValueError(f"RFC 7932 context table {i} checksum")
        emit(f"brotli_context_{i}", values, output)
    target = ROOT / "src/font/gen/nt_brotli_dict.inc"
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text("\n".join(output), encoding="ascii", newline="\n")


if __name__ == "__main__":
    if len(sys.argv) > 1:
        generate(Path(sys.argv[1]).read_bytes())
    else:
        with urlopen(RFC, timeout=30) as response:
            generate(response.read())
