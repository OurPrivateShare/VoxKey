"""Development only. Compare an installed fixture converter byte-for-byte to
the independently fetched imageio-ffmpeg 0.6.0 Windows wheel from PyPI.
Nothing here is packaged, installed on the system, played or recorded."""
import hashlib, io, json, pathlib, sys, urllib.request, zipfile
root=pathlib.Path(__file__).resolve().parents[2]
metadata=json.load(urllib.request.urlopen("https://pypi.org/pypi/imageio-ffmpeg/0.6.0/json",timeout=45))
asset=next(x for x in metadata["urls"] if x["filename"].endswith("win_amd64.whl"))
if not asset["url"].startswith("https://files.pythonhosted.org/"):
    raise SystemExit("unexpected artifact host")
body=urllib.request.urlopen(asset["url"],timeout=65).read()
digest=hashlib.sha256(body).hexdigest()
if digest!=asset["digests"]["sha256"]: raise SystemExit("wheel did not match PyPI's SHA-256")
with zipfile.ZipFile(io.BytesIO(body)) as z:
    member=next(n for n in z.namelist() if n.startswith("imageio_ffmpeg/binaries/ffmpeg-") and n.endswith(".exe"))
    wanted=hashlib.sha256(z.read(member)).hexdigest()
tool=root/"engine"/".fixtures"/"tools"/member
if hashlib.sha256(tool.read_bytes()).hexdigest()!=wanted: raise SystemExit("local executable differs from PyPI wheel")
print("artifact:",asset["filename"],"wheel sha256:",digest,"executable sha256:",wanted)
if "--make-m4a" in sys.argv:
    import subprocess
    src=root/"engine"/".fixtures"/"beijing.wav"
    target=pathlib.Path(__file__).parent/"fixtures"/"beijing.m4a"
    target.parent.mkdir(exist_ok=True)
    if target.exists(): raise SystemExit("fixture exists; not overwriting")
    subprocess.run([str(tool),"-nostdin","-nostats","-loglevel","error","-protocol_whitelist","file,pipe","-i",str(src),"-vn","-map","0:a:0","-c:a","aac","-b:a","64k",str(target)],check=True)
    print("Derived local CC BY-SA speech for a decoder test:",target.name,target.stat().st_size)
