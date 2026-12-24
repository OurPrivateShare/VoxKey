"""Regenerate only DSP constants from the pinned official Earshot Rust source.

Model weights are not generated or embedded: one verified local runtime file in
Data/models is used. No dependency beyond Python's standard library.
"""
from pathlib import Path
import re
import struct

ROOT = Path(__file__).resolve().parent
SRC = ROOT / "reference" / "upstream" / "src"


def parse_values(text):
    fields = [field.strip() for field in text.replace("\n", " ").split(",")]
    return [struct.unpack("<f", struct.pack("<f", float(field)))[0] for field in fields if field]


def literals(values):
    # exact C++17 hex float literal of each original Rust f32 constant
    return ", ".join(value.hex() + "f" for value in values)


def lines(values, width=6):
    return "\n".join("    " + literals(values[i:i + width]) + "," for i in range(0, len(values), width))


filters = (SRC / "filters.rs").read_text(encoding="utf-8")
fft = (SRC / "fft" / "tables.rs").read_text(encoding="utf-8")
sine = parse_values(re.search(r"const SINE:[^=]+=\s*&\[(.*?)\];", fft, re.S).group(1))
hann = parse_values(re.search(r"HANN_WINDOW:[^=]+=\s*\[(.*?)\];", filters, re.S).group(1))
mels = [(int(start), parse_values(vals)) for start, vals in re.findall(r"\((\d+),\s*&\[(.*?)\]\)", filters, re.S)]
assert len(hann) == 768 and len(sine) == 255 and len(mels) == 40
result = ["// Constants translated from Earshot 1.2.2 / microfft-rs (MIT).",
          "static constexpr float hann[768] = {", lines(hann), "};",
          "static constexpr float sine[255] = {", lines(sine), "};"]
for i, (start, values) in enumerate(mels):
    assert start + len(values) <= 513
    result += [f"static constexpr float mel_{i}[] = {{", lines(values), "};"]
result += ["struct Band { int start, count; const float *values; };", "static constexpr Band mel[40] = {"]
for i, (start, values) in enumerate(mels):
    result.append(f"    {{{start}, {len(values)}, mel_{i}}},")
result += ["};", ""]
(ROOT / "tables.inc").write_text("\n".join(result), encoding="utf-8", newline="\n")
