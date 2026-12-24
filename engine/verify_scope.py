"""Direct worker model-path tests in two disposable fixture directories, never user data."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
from test_portable import isolated

exe, fixtures = [Path(x).resolve(strict=True) for x in sys.argv[1:3]]
outside=fixtures/"whisper-tiny.en-Q8_0.gguf"
exe,(inside,)=isolated(exe,[outside],fixtures)
def run(want, *argv):
    r=subprocess.run([str(exe),*map(str,argv)], cwd=fixtures, capture_output=True, timeout=25)
    if want: assert r.returncode==0,r.stderr
    else:
        assert r.returncode!=0 and not r.stdout,r.stdout
        err=[json.loads(x) for x in r.stderr.splitlines() if x.startswith(b"{")]
        assert any(x.get("phase")=="model-path" and x.get("error") for x in err),err
def probe(p,want=False):run(want,"--probe","--json","--model",p)
probe(inside,True)
probe(inside.as_posix(),True)  # Qt supplies forward-slash paths even on Windows
probe(outside)
probe(str(inside.parent/".."/"models"/inside.name))
for option in ("--langid-model","--vad-model"):
    run(False,"--probe","--json","--model",inside,option,outside)
external=exe.parent/"outside.gguf"
shutil.copyfile(outside,external)
linked=inside.parent/"hardlink.gguf"
os.link(external,linked)
probe(linked)
linked.unlink()
soft=inside.parent/"soft.gguf"; softdir=inside.parent/"aliasdir"; symlinks=0
try:
    soft.symlink_to(external)
except OSError:
    pass
else:
    probe(soft); soft.unlink(); symlinks+=1
try:
    softdir.symlink_to(exe.parent,target_is_directory=True)
except OSError:
    pass
else:
    probe(softdir/external.name); softdir.unlink(); symlinks+=1
# Standalone audio may be external; exercise speech decoding elsewhere.
junctions=0
if os.name=="nt":
    # Junction creation does not require Windows Developer Mode.
    child_env=dict(os.environ,VOX_TEST_JUNCTION=str(softdir),VOX_TEST_TARGET=str(exe.parent))
    j=subprocess.run(["powershell.exe","-NoProfile","-NonInteractive","-Command",
        "$ErrorActionPreference='Stop'; New-Item -ItemType Junction -Path $env:VOX_TEST_JUNCTION -Target $env:VOX_TEST_TARGET | Out-Null"],
        env=child_env,capture_output=True,timeout=30)
    assert j.returncode==0,j.stderr
    try:
        probe(softdir/external.name)
        junctions=1
    finally:
        os.rmdir(softdir)
print(f"PASS: portable model, outside, parent, VAD, LangID, hardlink; symlinks={symlinks}/2; Windows junction={junctions}")
