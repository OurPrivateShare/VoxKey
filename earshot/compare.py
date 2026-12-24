"""Compare the port with an independently compiled official default-std library.

Inputs are explicit, authorized existing 16-kHz mono PCM16LE WAV fixtures.
No device capture, playback, deposit of audio, network, or model generation.
Golden files contain only input identity hashes and derived VAD scores.
"""
import argparse
import hashlib
import json
import math
from pathlib import Path
import subprocess
import wave

p = argparse.ArgumentParser()
p.add_argument("--cpp", type=Path, required=True)
reference = p.add_mutually_exclusive_group(required=True)
reference.add_argument("--rust", type=Path)
reference.add_argument("--expected", type=Path)
p.add_argument("--write-expected", type=Path, help="store a test-only reference score manifest")
p.add_argument("--model", type=Path, required=True)
p.add_argument("wav", nargs="+", type=Path)
args = p.parse_args()
if args.write_expected and not args.rust:
    p.error("--write-expected requires the independently built official Rust probe")
assert hashlib.sha256(args.model.read_bytes()).hexdigest() == "27d6a6640685ac694a359cf2d55cca3b10dd70417d15fab82c10bbb2fcafdd19"
manifest = {"upstream": "earshot 1.2.2 std (c400f15bd232dda30a297eec90235bd09066cab7)",
            "rate": 16000, "frame_samples": 256, "fixtures": {}}
known = json.loads(args.expected.read_text(encoding="utf-8")) if args.expected else None
if known:
    assert (known["upstream"], known["rate"], known["frame_samples"]) == (manifest["upstream"], 16000, 256)
total = 0
worst = 0.0
for path in args.wav:
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    with wave.open(str(path), "rb") as wav:
        assert (wav.getnchannels(), wav.getframerate(), wav.getsampwidth()) == (1, 16000, 2)
        pcm = wav.readframes(wav.getnframes())
    pcm = pcm[:len(pcm)//512*512] # same complete original frames for both
    pcm_digest = hashlib.sha256(pcm).hexdigest()
    def invoke(argv):
        proc = subprocess.run([str(a.resolve()) for a in argv], input=pcm, stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=True)
        return [float(x) for x in proc.stdout.splitlines()]
    if args.rust:
        ref = invoke([args.rust])
    else:
        record = known["fixtures"].get(digest)
        if record is None:
            record = next((r for r in known["fixtures"].values() if r.get("pcm_sha256")==pcm_digest),None)
        assert record and record["pcm_sha256"]==pcm_digest, "Reference input PCM is different"
        ref = record["scores"]
    got = invoke([args.cpp, args.model])
    assert len(ref) == len(got) == len(pcm)//512 and len(ref)
    assert all(math.isfinite(x) and 0.0 <= x <= 1.0 for x in ref + got)
    errors = [abs(a-b) for a,b in zip(ref,got)]
    mismatch = sum((a>=0.5)!=(b>=0.5) for a,b in zip(ref,got))
    voice = sum(a>=0.5 for a in ref)
    print(f"{path.name}: frames={len(ref)} voice_frames={voice} max_abs={max(errors):.9g} mean_abs={sum(errors)/len(ref):.9g} threshold_disagreement={mismatch}", flush=True)
    assert max(errors) <= 1e-3 and mismatch == 0
    total += len(ref);worst=max(worst,max(errors))
    manifest["fixtures"][digest] = {"name":path.name, "pcm_sha256":pcm_digest, "scores":ref}
if args.write_expected:
    args.write_expected.write_text(json.dumps(manifest,ensure_ascii=False,separators=(",",":"))+"\n",encoding="utf-8")
print(f"total_frames={total} max_abs={worst:.9g}")
