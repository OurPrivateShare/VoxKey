"""Fetch and authenticate the official 7.1.6 maintenance release; no user keyring."""
from pathlib import Path
import hashlib, os, subprocess, tarfile, sys, urllib.request
base=Path(__file__).resolve().parent; work=base/".work";work.mkdir(exist_ok=True)
version="7.1.6"; archive=f"ffmpeg-{version}.tar.xz"; sig=archive+".asc"; key="ffmpeg-devel.asc"
fingerprint="FCF986EA15E6E293A5644F10B4322F04D67658D8"
for fname,url in ((archive,"https://ffmpeg.org/releases/"+archive),(sig,"https://ffmpeg.org/releases/"+sig),(key,"https://ffmpeg.org/"+key)):
    p=work/fname
    if not p.exists():
        with urllib.request.urlopen(url,timeout=90) as r: body=r.read(32*1024*1024+1)
        if len(body)>32*1024*1024: raise SystemExit("unexpected source size")
        p.write_bytes(body)
if hashlib.sha256((work/archive).read_bytes()).hexdigest()!="d1406dea139dba8b99409d78222272fe25fe30cc5dad7e11c70874f45e4ed17f":raise SystemExit("release archive differs from the verified build")
gpg=sys.argv[1] if len(sys.argv)>1 else "gpg"
home=work/"source-keyring";home.mkdir(exist_ok=True)
os.chdir(work)
cmd=[gpg,"--no-options","--batch","--no-autostart","--homedir","./source-keyring"]
details=subprocess.check_output(cmd+["--with-colons","--show-keys",key],stderr=subprocess.DEVNULL).decode("ascii",errors="replace")
fprs=[x.split(":")[9] for x in details.splitlines() if x.startswith("fpr:")]
if not fprs or fprs[0]!=fingerprint: raise SystemExit("wrong FFmpeg signer key")
subprocess.run(cmd+["--import",key],check=True)
verified=subprocess.check_output(cmd+["--status-fd","1","--verify",sig,archive],stderr=subprocess.DEVNULL).decode("ascii",errors="replace")
if not any(x.startswith("[GNUPG:] VALIDSIG ") and (fingerprint in x.split()) for x in verified.splitlines()):raise SystemExit("wrong release signature")
dest=work/("ffmpeg-"+version)
# A signed source tree, still reject absolute, escaping, device or link members.
if not dest.exists():
  with tarfile.open(work/archive,"r:xz") as tar:
    for member in tar:
      resolved=(work/member.name).resolve()
      if dest.resolve() not in (resolved,*resolved.parents) or not (member.isfile() or member.isdir()): raise SystemExit("unsafe archive member "+member.name)
      tar.extract(member,work,filter="data")
print("verified",archive,hashlib.sha256((work/archive).read_bytes()).hexdigest(),fingerprint,flush=True)
