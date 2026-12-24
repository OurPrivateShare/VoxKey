"""Real ASR and fake devices: no live microphone, foreground input or system clipboard."""
import argparse,hashlib,json,os,shutil,subprocess,tempfile,time
from pathlib import Path


def sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream,"sha256").hexdigest()


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    for name in ("package","test","worker","model","sample","report"):
        ap.add_argument("--"+name,required=True,type=Path)
    for name in ("worker-sha256","model-id","language","expected-text"):
        ap.add_argument("--"+name,required=True)
    a=ap.parse_args()
    root=Path(__file__).resolve().parents[1]; base=root/".build-tools"
    appdir=a.package.resolve(strict=True)
    if not appdir.is_relative_to((root/"dist").resolve()) or not (appdir/"VoxKey.exe").is_file():
        raise ValueError("Choose an extracted local VoxKey build in dist")
    if sha(a.worker)!=a.worker_sha256:raise ValueError("unexpected worker digest")
    if (appdir/"Data"/"voxkey.db").exists():raise ValueError("expected a clean portable package")
    model_sha=sha(a.model);audio_sha=sha(a.sample)
    with tempfile.TemporaryDirectory(prefix="dictation-",dir=base) as tmp:
        tmp=Path(tmp);app=tmp/"中文 听写";profile=tmp/"profile";cwd=tmp/"other";temp=tmp/"temp"
        for directory in (profile,cwd,temp):directory.mkdir()
        shutil.copytree(appdir,app,ignore=shutil.ignore_patterns("licenses","docs","pe-imports.json"))
        for src,dst in ((a.test,app/"dictation-test.exe"),(a.worker,app/"VoxKeyEngine.exe"),
                        (a.model,app/"Data"/"models"/a.model.name)):
            prev=sha(src);shutil.copy2(src,dst);assert sha(dst)==prev==sha(src)
        (app/".voxkey-isolated-test").write_bytes(b"")
        assert not (app/"Data"/"voxkey.db").exists()
        env={k:v for k,v in os.environ.items() if not k.startswith(("QT_","QML","GGML","HF_","TRANSCRIBE_"))}
        win=Path(os.environ["SystemRoot"])
        env.update({"PATH":str(win/"System32")+";"+str(win),"QT_QPA_PLATFORM":"offscreen","HOME":str(profile),
                    "USERPROFILE":str(profile),"APPDATA":str(profile/"Roaming"),"LOCALAPPDATA":str(profile/"Local"),
                    "TMP":str(temp),"TEMP":str(temp),"NO_PROXY":"localhost,127.0.0.1,::1"})
        start=time.monotonic()
        p=subprocess.run([str(app/"dictation-test.exe"),a.model_id,str(a.sample.resolve(strict=True)),
                          a.language,a.expected_text],cwd=cwd,env=env,stdin=subprocess.DEVNULL,capture_output=True,timeout=650)
        assert sha(a.sample)==audio_sha
        result={"exit":p.returncode,"seconds":round(time.monotonic()-start,3),"worker_sha256":a.worker_sha256,
                "model_sha256":model_sha,"sample_sha256":audio_sha,"sample_unchanged":True,
                "stdout":p.stdout.decode("utf-8","replace").strip(),"stderr_tail":p.stderr.decode("utf-8","replace")[-2000:],
                "hardware_microphone":False,"foreground_input":False,"system_clipboard":False,"mock_ai_loopback_only":True}
        if p.returncode:
            testlog=app/"Data"/"logs"/"voxkey.log"
            if testlog.exists():result["isolated_test_log_tail"]=testlog.read_text(encoding="utf-8",errors="replace").splitlines()[-18:]
        a.report.write_text(json.dumps(result,indent=2,ensure_ascii=False),encoding="utf-8")
        print(json.dumps(result,indent=2,ensure_ascii=True))
        if p.returncode:raise SystemExit(p.returncode)


if __name__=="__main__":main()
