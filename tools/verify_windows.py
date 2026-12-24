"""Exercise the shipped CLI twice, isolated from developer DLL paths and user data."""
import argparse, hashlib, json, os, shutil, sqlite3, subprocess, tempfile, time
from pathlib import Path

def main():
 p=argparse.ArgumentParser();p.add_argument("package",type=Path);p.add_argument("--report",type=Path,required=True);p.add_argument("--qt-probe",type=Path,help="Optional separately built tools/qt_probe binary");a=p.parse_args()
 project=Path(__file__).resolve().parents[1]
 package=a.package.resolve(strict=True)
 if not package.is_relative_to((project/"dist").resolve()) or not (package/"VoxKey.exe").is_file():raise SystemExit("Choose a package directory inside project/dist.")
 base=project/".build-tools";base.mkdir(exist_ok=True)
 report={"source":package.name,"system_windows":str(os.sys.getwindowsversion()),"tests":[]}
 with tempfile.TemporaryDirectory(prefix="portable-check-",dir=base) as tmp:
  work=Path(tmp).resolve();assert work.is_relative_to(base.resolve())
  # Test all binaries from the installed application tree, never from the live package.
  first=work/"首次 中文";second=work/"Moved folder 移动"
  shutil.copytree(package,first,ignore=shutil.ignore_patterns("qt-source","pe-imports.json"))
  profile=work/"isolated-profile";cwd=work/"unrelated cwd";temp=work/"temp"
  for f in (profile,cwd,temp):f.mkdir()
  env={k:v for k,v in os.environ.items() if not k.startswith(("QT_","QML","GGML","HF_","TRANSCRIBE_"))}
  win=Path(os.environ["SystemRoot"]);env.update({"PATH":str(win/"System32")+";"+str(win),"QT_QPA_PLATFORM":"offscreen",
   "USERPROFILE":str(profile),"HOME":str(profile),"APPDATA":str(profile/"Roaming"),"LOCALAPPDATA":str(profile/"Local"),"TEMP":str(temp),"TMP":str(temp)})
  def run(where,exe,*args):
   start=time.monotonic()
   res=subprocess.run([str(where/exe),*args],cwd=cwd,env=env,stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.PIPE,timeout=70)
   entry={"exe":exe,"args":args,"exit":res.returncode,"elapsed_s":round(time.monotonic()-start,3),"stdout_bytes":len(res.stdout),"stderr_bytes":len(res.stderr)}
   report["tests"].append(entry)
   if res.returncode:raise RuntimeError(f"{exe} {args}: {res.returncode}: {res.stderr.decode('utf-8','replace')[:360]}")
   return res.stdout
  if a.qt_probe:
   shutil.copy2(a.qt_probe.resolve(strict=True),first/"qt-package-probe.exe")
   report["qt_plugins"]=json.loads(run(first,"qt-package-probe.exe"))
   report["qt_private_native"]=json.loads(run(first,"qt-package-probe.exe","--private-native-parent"))
  run(first,"VoxKey.exe","--version")
  run(first,"VoxKeyEngine.exe","--version")
  json.loads(run(first,"VoxKey.exe","--list-devices","--json"))
  models=json.loads(run(first,"VoxKey.exe","--list-models","--json"))
  db=first/"Data"/"voxkey.db";assert db.is_file()
  # Isolated test-only marker; do not touch or copy any user DB.
  with sqlite3.connect(db) as con:
   assert con.execute("pragma integrity_check").fetchone()==("ok",)
   con.execute("create table _portable_check(marker text)")
   con.execute("insert into _portable_check values (?)",("saved in first location",))
  con.close()
  shutil.copytree(first,second)
  models2=json.loads(run(second,"VoxKey.exe","--list-models","--json"))
  assert models==models2
  with sqlite3.connect(second/"Data"/"voxkey.db") as con:
   assert con.execute("select marker from _portable_check").fetchone()==("saved in first location",)
   assert con.execute("pragma integrity_check").fetchone()==("ok",)
  con.close()
  assert not any(f.suffix.lower() in {".db",".sqlite",".gguf",".bin"} for root in (profile,cwd,temp) for f in root.rglob("*") if f.is_file())
  report.update({"json_models_type":type(models).__name__,"relocated_existing_db":True,"sqlite_integrity":"ok",
   "external_database_or_weights_observed_in_test_profile":False,"clean_PATH":True,"same_volume":True,
   "not_tested":["Win7/8.1/11","32-bit Windows","actual cross-drive move","physical microphone","foreground keystrokes","registry/file-system-wide tracing"]})
 a.report.parent.mkdir(parents=True,exist_ok=True);a.report.write_text(json.dumps(report,indent=2,ensure_ascii=False),encoding="utf-8")
 print(json.dumps(report,indent=2,ensure_ascii=False))
if __name__=="__main__":main()
