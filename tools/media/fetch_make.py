"""Optional *build-only* GNU make for Windows Git Bash. Not redistributed.
Package/digest: https://packages.msys2.org/packages/make"""
import hashlib, os, pathlib, subprocess, urllib.request
base=pathlib.Path(__file__).resolve().parent/".work";base.mkdir(exist_ok=True)
asset="make-4.4.1-3-x86_64.pkg.tar.zst"
sha="af0bdba17f06fe037f0194069adaa31a8fe45f1a11381501896aea1fae37bd5d"
path=base/asset
if not path.is_file():path.write_bytes(urllib.request.urlopen("https://repo.msys2.org/msys/x86_64/"+asset,timeout=60).read(4*1024*1024))
if hashlib.sha256(path.read_bytes()).hexdigest()!=sha:raise SystemExit("MSYS2 package differs from published digest")
tar=pathlib.Path(os.environ["SystemRoot"])/"System32"/"tar.exe"
import io, tarfile
seven=pathlib.Path(os.environ.get("ProgramFiles","C:/Program Files"))/"7-Zip"/"7z.exe"
if seven.exists():
    raw=subprocess.check_output([str(seven),"x","-so",str(path)])
    with tarfile.open(fileobj=io.BytesIO(raw),mode="r:") as t: out=t.extractfile("usr/bin/make.exe").read()
else:out=subprocess.check_output([str(tar),"-xOf",str(path),"usr/bin/make.exe"])
if not out.startswith(b"MZ"):raise SystemExit("unexpected package member")
dest=base/"make.exe";dest.write_bytes(out)
print("MSYS2 make from verified archive:",dest,len(out))
