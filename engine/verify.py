"""Exercise the real executable with existing, user-authorized fixtures (no audio synthesis)."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile
import wave

parser = argparse.ArgumentParser()
parser.add_argument("engine", type=Path)
parser.add_argument("model", type=Path)
parser.add_argument("audio", type=Path)
parser.add_argument("--language", default="auto")
parser.add_argument("--contains", action="append", required=True)
parser.add_argument("--streaming", action="store_true")
args = parser.parse_args()
exe, model, audio = (x.resolve(strict=True) for x in (args.engine, args.model, args.audio))
work = Path(__file__).resolve().parent / ".fixtures"
work.mkdir(exist_ok=True)
from test_portable import isolated
outside_model=model
exe, (model,) = isolated(exe,[model],work)
env = dict(os.environ)


def run(*argv, ok=True, data=None, cwd=work):
    result = subprocess.run([str(exe), *map(str, argv)], input=data, capture_output=True,
                            timeout=300, cwd=cwd, env=env)
    out = result.stdout.decode("utf-8")
    err = result.stderr.decode("utf-8", errors="replace")
    if not ok:
        assert result.returncode and not out, (result.returncode, out, err)
        errors = [json.loads(line) for line in err.splitlines()]
        assert any("error" in obj and "phase" in obj for obj in errors), err
        return errors
    assert result.returncode == 0, err
    lines = out.splitlines()
    assert len(lines) == 1, out
    return json.loads(lines[0])


devices = run("--devices", "--json")
assert any(i["type"] == "cpu" for i in devices["devices"])
probe = run("--probe", "--model", model, "--json")
assert probe["asr"] and probe["family"] and isinstance(probe["languages"], list)
command = ("--model", model, "--language", args.language, "--threads", "3", "--backend", "cpu", "--json")
with tempfile.TemporaryDirectory(dir=work, prefix="portable path ") as tmp:
    alternate = Path(tmp) / "\u6d4b\u8bd5 audio.wav"
    # Only the explicitly supplied, already-licensed fixture is duplicated.
    alternate.write_bytes(audio.read_bytes())
    for path in (audio, alternate):
        value = run(*command, "--input", path, cwd=tmp)
        assert all(w.casefold() in value["text"].casefold() for w in args.contains), value
        assert value["backend"], value
    # Both model and input move to a non-ASCII portable path; no personal data.
    moved_model = model.parent / "\u8bed\u97f3 model.gguf"
    import shutil
    shutil.copyfile(model, moved_model)
    run("--model",outside_model,"--probe","--json",ok=False)
    linked=model.parent/"alias.gguf"
    try:
        os.link(model,linked)
    except OSError:
        pass
    else:
        run("--model",linked,"--probe","--json",ok=False)
        linked.unlink()
    try:
        linked.symlink_to(outside_model)
    except OSError:
        pass
    else:
        run("--model",linked,"--probe","--json",ok=False)
        linked.unlink()
    moved = run("--model", moved_model, "--input", alternate, "--language", args.language,
                "--threads", "3", "--backend", "cpu", "--json", cwd=tmp)
    assert all(w.casefold() in moved["text"].casefold() for w in args.contains), moved
    broken = Path(tmp) / "truncated.wav"
    broken.write_bytes(b"RIFF\xff\xff\xff\xffWAVE")
    run(*command, "--input", broken, ok=False)
    run("--model", Path(tmp) / "missing.gguf", "--input", audio, "--json", ok=False)
    run(*command, "--threads", "0", "--input", audio, ok=False)
    if not any(d["type"] == "gpu" for d in devices["devices"]):
        run(*command, "--backend", "gpu", "--input", audio, ok=False)
    if args.streaming:
        assert probe["streaming"], probe
        with wave.open(str(audio), "rb") as f:
            assert f.getparams()[:3] == (1,2,16000)
            actual = run(*command, "--live", data=f.readframes(f.getnframes()))
        assert all(w.casefold() in actual["text"].casefold() for w in args.contains), actual
    elif not probe["streaming"]:
        run(*command, "--live", data=b"", ok=False)
print(json.dumps({"family": probe["family"], "variant": probe["variant"], "device": value["backend"],
                  "audio_sha256": hashlib.sha256(audio.read_bytes()).hexdigest(),
                  "contains": args.contains,"streaming_tested": args.streaming,
                  "result": "PASS"}, ensure_ascii=True))
