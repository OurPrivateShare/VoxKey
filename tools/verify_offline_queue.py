"""Run Qt file queue with an explicitly supplied redistributable model and sample."""
import argparse, hashlib, json, os, shutil, subprocess, tempfile, time
from pathlib import Path

def digest(file):
 h=hashlib.sha256()
 with file.open("rb") as f:
  for b in iter(lambda:f.read(1024*1024),b""):h.update(b)
 return h.hexdigest()

def main():
 p=argparse.ArgumentParser()
 for name in ["package","test","worker","model","sample","report"]:p.add_argument("--"+name,required=True,type=Path)
 for name in ["worker-sha256","model-id","expected-text"]:p.add_argument("--"+name,required=True)
 p.add_argument("--media",type=Path,help="Optional newly verified project-built media helper for development candidates");p.add_argument("--media-sha256")
 p.add_argument("--gui",type=Path,help="Optional new development GUI/CLI overlay; leave unset when validating the final distribution")
 p.add_argument("--check-relocation",action="store_true",help="Reopen the populated schema-3 Data after a real move; exercise a read-only packaged CLI failure")
 a=p.parse_args();base=Path(__file__).resolve().parents[1]/".build-tools";base.mkdir(exist_ok=True)
 if digest(a.worker)!=a.worker_sha256:raise ValueError("Unverified worker")
 try:import psutil
 except ImportError:psutil=None
 report={"worker_sha256":a.worker_sha256,"model":a.model.name,"sample_sha256":digest(a.sample),"worker_process_observation_available":psutil is not None}
 with tempfile.TemporaryDirectory(prefix="queue-proof-",dir=base) as tmp:
  tmp=Path(tmp);app=tmp/"独立 队列";profile=tmp/"profile";cwd=tmp/"other";profile.mkdir();cwd.mkdir()
  shutil.copytree(a.package,app,ignore=shutil.ignore_patterns("licenses","docs","pe-imports.json"))
  for src,filename in ((a.test,"queue-test.exe"),(a.worker,"VoxKeyEngine.exe")):
   before=digest(src);shutil.copy2(src,app/filename);assert before==digest(src)==digest(app/filename)
  if a.gui:
   got=digest(a.gui);shutil.copy2(a.gui,app/"VoxKey.exe");assert got==digest(a.gui)==digest(app/"VoxKey.exe")
   report["development_gui_sha256"]=got
  if a.media or a.media_sha256:
   if not a.media or digest(a.media)!=a.media_sha256:raise ValueError("Unverified media helper")
   dest=app/"media";dest.mkdir(exist_ok=True);shutil.copy2(a.media,dest/"VoxKeyMedia.exe")
   assert digest(dest/"VoxKeyMedia.exe")==a.media_sha256
   report["media_helper_sha256"]=a.media_sha256
  shutil.copy2(a.model,app/"Data"/"models"/a.model.name)
  win=Path(os.environ["SystemRoot"])
  env={k:v for k,v in os.environ.items() if not k.startswith(("QT_","QML","GGML","HF_","TRANSCRIBE_"))}
  env.update({"PATH":str(win/"System32")+";"+str(win),"QT_QPA_PLATFORM":"offscreen","USERPROFILE":str(profile),"HOME":str(profile),
              "APPDATA":str(profile/"Roaming"),"LOCALAPPDATA":str(profile/"Local"),"TEMP":str(tmp),"TMP":str(tmp)})
  sample_before=digest(a.sample)
  with subprocess.Popen([str(app/"queue-test.exe"),a.model_id,str(a.sample.resolve(strict=True)),a.expected_text],
        cwd=cwd,env=env,stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.PIPE) as proc:
   parent=psutil.Process(proc.pid) if psutil else None;observed={};started=time.monotonic()
   while proc.poll() is None:
    if time.monotonic()-started>370:proc.kill();raise TimeoutError("Qt queue test exceeded deadline")
    if parent:
     try:
      for child in parent.children(recursive=False):
       try:
        if child.name().lower()=="voxkeyengine.exe":
         args=child.cmdline()[1:]
         role=next((v for v in ("--serve","--devices","--list-devices","--probe","--version","--help","--stream") if v in args),"one-shot-or-other")
         if args:observed[child.pid]=role
       except (psutil.NoSuchProcess,psutil.AccessDenied):pass
     except psutil.NoSuchProcess:pass
    time.sleep(.04)
   out,err=proc.communicate()
  assert sample_before==digest(a.sample)
  report.update({"exit":proc.returncode,"result":out.decode("utf-8","replace").strip(),"stderr_bytes":len(err),
          "observed_worker_process_count":len(observed),"observed_warm_process_count":list(observed.values()).count("--serve"),"observed_worker_roles":list(observed.values()),
          "elapsed_s":round(time.monotonic()-started,3),"sample_unchanged":True})
  if a.check_relocation and proc.returncode==0:
   from verify_relocation import verify
   report["relocation"]=verify(app,cwd,profile,env,a.model_id,a.model.name,digest(a.model))
  a.report.write_text(json.dumps(report,indent=2),encoding="utf-8")
  print(json.dumps(report,indent=2))
  if proc.returncode or b"queue_history=2 exit=0" not in out:raise SystemExit("Qt queue proof failed")
  if parent and (list(observed.values()).count("--serve")!=1 or any(role not in {"--serve","--probe","--devices","--list-devices","--version","--help"} for role in observed.values())):raise SystemExit("Queue output correct, but single warm recognition worker reuse was not established.")
if __name__=="__main__":main()
