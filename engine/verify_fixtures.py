"""Optional maintainer test. Explicit directory holds only the documented public fixtures."""
from pathlib import Path
import hashlib
import json
import subprocess
import sys
import wave
import time

exe, root = [Path(x).resolve(strict=True) for x in sys.argv[1:3]]
vad = Path(__file__).resolve().parent / "assets/silero-vad-v6.2-F32.gguf"
en, zh, moon, lid = [root / f for f in ("whisper-tiny.en-Q8_0.gguf","whisper-tiny-Q8_0.gguf",
                                        "moonshine-streaming-tiny-Q8_0.gguf","lang-id-voxlingua107-ecapa-Q8_0.gguf")]


from test_portable import isolated
exe, (en,zh,moon,vad,lid) = isolated(exe,[en,zh,moon,vad,lid],root)


def call(name, *args, payload=None, ok=True, expected=None):
    start = time.monotonic()
    r = subprocess.run([str(exe), *(x.as_posix() if isinstance(x,Path) else str(x) for x in args)],input=payload,capture_output=True,timeout=300,cwd=root)
    out = r.stdout.decode("utf-8", errors="strict")
    errors = [s for s in r.stderr.decode("utf-8", errors="replace").splitlines() if s.startswith("{")]
    trace = [json.loads(s) for s in errors]
    print(json.dumps({"test":name,"seconds":round(time.monotonic()-start,3),"returncode":r.returncode,
                      "previews":sum(i.get("phase")=="preview" for i in trace),
                      "error":[i.get("error") for i in trace if "error" in i],
                      "result":out.strip()},ensure_ascii=True),flush=True)
    if ok:
        assert not r.returncode and len(out.splitlines())==1, (name,r.returncode)
        o=json.loads(out)
        if expected: assert expected.casefold() in o["text"].casefold(),(name,o)
        return o
    assert r.returncode and any("error" in i for i in trace) and not out,name


def args(m,language="auto"):
    return ["--model",m,"--threads","3","--language",language,"--backend","cpu","--json"]


def pcm(file):
    with wave.open(str(root/file),"rb") as f:
        assert f.getparams()[:3] == (1,2,16000)
        return f.readframes(f.getnframes())


def digest(path): return hashlib.sha256(path.read_bytes()).hexdigest()
assert digest(root/"jfk.wav")=="59dfb9a4acb36fe2a2affc14bacbee2920ff435cb13cc314a08c13f66ba7860e"
en_bytes, zh_bytes = pcm("jfk.wav"), pcm("beijing.wav")
call("devices","--devices","--json")
for model in (en,zh,moon,vad,lid): call("probe "+model.name,"--model",model,"--probe","--json")
out=call("Whisper file",*args(en),"--input",root/"jfk.wav",expected="country")
assert (out["language"],out["languageSource"],out["translated"])==("en","single",False),out
out=call("Whisper RAM",*args(en),"--pcm-stdin",payload=en_bytes,expected="country")
assert (out["language"],out["languageSource"])==("en","single"),out
out=call("Whisper no optional long-form",*args(en),"--no-long-form","--pcm-stdin",payload=en_bytes,expected="country")
assert (out["language"],out["languageSource"])==("en","single"),out
call("Whisper invalid odd PCM",*args(en),"--pcm-stdin",payload=b"\x00",ok=False)
call("Whisper unsupported live",*args(en),"--live",payload=en_bytes,ok=False)
out=call("Whisper zh",*args(zh,"zh"),"--input",root/"beijing.wav",expected="\u5317\u4eac")
assert (out["language"],out["languageSource"])==("zh","selected"),out
out=call("Whisper zh+VAD+LangID RAM",*args(zh),"--vad-model",vad,"--langid-model",lid,
         "--allow-language","en","--allow-language","zh","--pcm-stdin",payload=zh_bytes,expected="\u5317\u4eac")
assert (out["language"],out["languageSource"])==("zh","detected"),out
call("VAD rejects ASR model",*args(en),"--vad-model",zh,"--pcm-stdin",payload=en_bytes,ok=False)
call("Moonshine strict vocabulary",*args(moon),"--word","country","--pcm-stdin",payload=en_bytes,ok=False)
call("Moonshine batch",*args(moon),"--hint-word","country","--pcm-stdin",payload=en_bytes,expected="country")
out=call("Moonshine native stream",*args(moon),"--live",payload=en_bytes,expected="country")

assert (out["language"],out["languageSource"])==("en","single"),out
