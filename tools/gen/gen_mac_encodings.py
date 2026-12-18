"""Generate Macintosh name decoders from the Unicode vendor mapping directory."""

from hashlib import sha256
from pathlib import Path
import re
import sys
from urllib.request import urlopen


SOURCE = "https://www.unicode.org/Public/MAPPINGS/VENDORS/APPLE/"
OUT = Path(__file__).resolve().parents[2] / "src/font/gen/nt_mac_encodings.inc"
HASHES = {
    "arabic": "c66a997335e65f40aeee8fd63cd1d3b04b74ad50bf32fbf3e4d7214c9497d428",
    "celtic": "cbc9da3acce632533cf4b8661b4ee3ab16dc510f782aca99bad8a4fa1a0cc99e",
    "centeuro": "5f2e262a66a7d08317555835dcc8445f4666928f13f84a19951b19b42fe0b623",
    "chinsimp": "0f60d32fc7b4f026ac365ccece18b3031c03be72131ef19ee51ae566851855e3",
    "chintrad": "7e541bfa1d7774bb33cb3de558102b65e1c4dcf76acbbfc263b2288f4d993569",
    "croatian": "cd3b6a79271664df7e4a935766906961bcfc6bf85cc8b9c877381a22044cf84e",
    "cyrillic": "092ca7d0fe584b3fde176af4f2a175ceeba07b4c1a1c0b472c2016a6c92eafcc",
    "devanaga": "65ae8bfdfb279f95d075003256832927a78bd32825970f7098ee90cf503abe6a",
    "farsi": "ae9ed45404c3ecf617fbd4a910717eabe5b811a2b216c5503410c42be3616bce",
    "gaelic": "d4a4f0db7de96f2c66d929dafb55045eebdcfb77f426f4fd4b8a4ca560b33641",
    "greek": "d57b3e0644a54f33396d53f3ca63a8483e96526de0d62be1dcd6eb40399a398e",
    "gujarati": "ab820f324e5e12f6a612289401e4d4c178962c8f5e6930b93cd8de9737ab55b5",
    "gurmukhi": "da5a0002ef60c33054d9c52b934af29757f86bf2fac4669fe2e825c1b6aa2f69",
    "hebrew": "1d3e6c3ca5e0f242df9c22fd5d8ddc669f6b60015bac1c3b7cead487523bf9bf",
    "iceland": "39b8d242bd0995a3b9f205273f098c1ff9bab4505a213c4e0313a700e47f26ce",
    "japanese": "a0443474f88dd56c8de52189b8c07c9098b77a396607afe46ed05ff1e8356af4",
    "korean": "23a9bbc95c5dc668a945a6ac07fd2697d353836312df35e3398e0af4c946ebcd",
    "romanian": "a05436e00507e757e8badb5d582985b3c9d765b07609c2aeae9033dcfa02f43a",
    "symbol": "b8c529daba09a45872ec3b493e944680528206b829193594dcdd774a02d49d12",
    "thai": "ab10c28e8b2b3ee72ea67eed920d67ca8cb2ee86980294769633dc5d1cc9dbd5",
    "turkish": "afce027def8db108de0607a76f1aae00787a4b2c7a44f68a359d9053c50a30bf",
}


def read_mapping(name, digest):
    file = name.upper() + ".TXT"
    if len(sys.argv) > 1:
        raw = (Path(sys.argv[1]) / file).read_bytes()
    else:
        with urlopen(SOURCE + file, timeout=30) as response:
            raw = response.read()
    if sha256(raw).hexdigest() != digest:
        raise ValueError(f"Unexpected SHA-256 for {file}")
    codes = {}
    for line in raw.decode("ascii", errors="replace").splitlines():
        if not line.startswith("0x"):
            continue
        source, target = line.partition("#")[0].split()
        key = int("".join(re.findall(r"0x([0-9A-Fa-f]+)", source)), 16)
        scalars = tuple(int(cp, 16) for cp in re.findall(r"0x([0-9A-Fa-f]+)", target))
        if (key > 0xFFFF or key in codes or not 1 <= len(scalars) <= 5
                or any(cp > 0xFFFF or 0xD800 <= cp <= 0xDFFF for cp in scalars)):
            raise ValueError(f"Invalid mapping: {line}")
        codes[key] = scalars
    return sorted(codes.items())


def generate():
    output = [
        "/* Generated from Unicode's Apple vendor mappings.",
        " * Mapping data copyright (c) 1994-2005 Apple Computer, Inc.",
        " * https://www.unicode.org/Public/MAPPINGS/VENDORS/APPLE/",
        " * https://www.unicode.org/terms_of_use.html",
        " */",
    ]
    sequences = {}
    for name, digest in HASHES.items():
        values = []
        for key, scalars in read_mapping(name, digest):
            value = scalars[0]
            if len(scalars) > 1:
                value = 0xD800 + sequences.setdefault(scalars, len(sequences))
                if value >= 0xE000:
                    raise ValueError("Too many Unicode sequences")
            values.append(f"{{0x{key:04X}, 0x{value:04X}}}")
        output.append(f"static const NtMacMapping mac_{name}[] = {{")
        for i in range(0, len(values), 5):
            output.append("    " + ", ".join(values[i:i + 5]) + ",")
        output.append("};\n")
    output.append("static const uint16_t mac_sequences[][5] = {")
    for sequence in sequences:
        output.append("    {" + ", ".join(f"0x{cp:04X}" for cp in sequence) + "},")
    output.append("};\n")
    OUT.write_text("\n".join(output), encoding="ascii", newline="\n")


if __name__ == "__main__":
    generate()
