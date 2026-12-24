"""Actual public recording, no microphone, synthesis or user files."""
from pathlib import Path
import hashlib
import json
import subprocess
import sys
import time
import wave
from test_portable import isolated

exe,fixtures,weights=[Path(x).resolve(strict=True) for x in sys.argv[1:4]]
assert hashlib.sha256(weights.read_bytes()).hexdigest()=="27d6a6640685ac694a359cf2d55cca3b10dd70417d15fab82c10bbb2fcafdd19"
silero=Path(__file__).resolve().parent/"assets/silero-vad-v6.2-F32.gguf"
moon=fixtures/"moonshine-streaming-tiny-Q8_0.gguf"
exe,(moon,silero,weights)=isolated(exe,[moon,silero,weights],fixtures)
with wave.open(str(fixtures/"jfk.wav"),"rb") as f:
    assert f.getparams()[:3]==(1,2,16000)
    pcm=f.readframes(f.getnframes())
modelargs=["--model",moon.as_posix(),"--language","auto","--threads","3","--backend","cpu","--json"]
def run(vad,weight,live,expected):
    name=vad+("/live" if live else "/pcm")
    start=time.monotonic()
    r=subprocess.run([str(exe),*modelargs,"--vad-backend",vad,"--vad-model",weight.as_posix(),
                      "--live" if live else "--pcm-stdin"],cwd=fixtures,input=pcm,
                     stdout=subprocess.PIPE,stderr=subprocess.PIPE,timeout=300)
    events=[json.loads(x) for x in r.stderr.splitlines() if x.startswith(b"{")]
    out=r.stdout.decode("utf8")
    previews=sum(x.get("phase")=="preview" for x in events)
    if expected:
        assert r.returncode==0 and "country" in json.loads(out)["text"].lower(),(name,r.returncode,events,out)
        if live: assert previews>=1,(name,events)
    else:
        assert r.returncode and not out and any("error" in x for x in events),name
    print(f"PASS {name}: status={r.returncode} previews={previews} time={time.monotonic()-start:.2f}s",flush=True)
run("silero",silero,True,True)
run("earshot",weights,False,True)
run("earshot",weights,True,True)
run("earshot",silero,False,False) # valid portable path, wrong file for this fixed detector
