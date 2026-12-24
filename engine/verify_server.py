"""Offline resident-worker IPC, RAM privacy and session isolation using public test speech only."""
import base64
import json
import os
from pathlib import Path
import queue
import subprocess
import sys
import tempfile
import threading
import time
import wave

exe, fixtures = [Path(p).resolve(strict=True) for p in sys.argv[1:3]]
model = fixtures / "whisper-tiny.en-Q8_0.gguf"
from test_portable import isolated
exe, (model,) = isolated(exe,[model],fixtures)
wav = fixtures / "jfk.wav"
with wave.open(str(wav),"rb") as f:
    data=f.readframes(f.getnframes())


class Host:
    def __init__(self, stack, cwd, *opts):
        self.start = time.monotonic()
        self.phases=[]
        self.proc = subprocess.Popen([str(exe),"--serve","--model",model.as_posix(),"--backend","cpu",
                                      "--threads","3","--language","auto","--json",*opts],
                                     stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                     cwd=cwd)
        stack.append(self.proc)
        self.out=queue.Queue()
        self.ready=threading.Event()
        def read(stream, callback):
            for line in stream:
                try: callback(json.loads(line))
                except Exception as ex:self.out.put(ex)
        def event(item):
            self.phases.append(item.get("phase",""))
            if item.get("phase")=="ready": self.ready.set()
        for stream,fn in ((self.proc.stdout,self.out.put),(self.proc.stderr,event)):
            threading.Thread(target=read,args=(stream,fn),daemon=True).start()
        assert self.ready.wait(timeout=90),self.phases

    def send(self, line, body=b""):
        self.proc.stdin.write(line.encode("ascii")+b"\n"+body)
        self.proc.stdin.flush()

    def result(self, id, success=True):
        o=self.out.get(timeout=180);assert isinstance(o,dict) and o["id"]==id,o
        if success:
            assert "country" in o["text"].lower(),o
            assert "error" not in o,o
            assert (o["language"],o["languageSource"],o["translated"])==("en","single",False),o
        else: assert "error" in o and "text" not in o,o
        return o


processes=[]
try:
    with tempfile.TemporaryDirectory(dir=fixtures,prefix="server fixture ") as tmp:
        root=Path(tmp)
        with tempfile.TemporaryDirectory(dir=root,prefix="\u5f55\u97f3 ") as nested:
            alternate=Path(nested)/"\u6d4b\u8bd5 voice.wav"
            alternate.write_bytes(wav.read_bytes())
            snapshot={p.relative_to(root) for p in root.rglob("*")}
            h=Host(processes,root,"--hint-word","country")
            h.send("FILE 1001 "+base64.b64encode(str(alternate).encode("utf8")).decode("ascii"))
            a=h.result("1001")
            h.send("PCM 1002 "+str(len(data)),data)
            b=h.result("1002")
            assert a["text"]==b["text"],(a,b)
            h.send("QUIT")
            assert h.proc.wait(timeout=30)==0
            assert h.phases.count("loading")==1 and h.phases.count("ready")==1,h.phases
            assert {p.relative_to(root) for p in root.rglob("*")}==snapshot, "worker wrote a file"
            print("PASS: FILE then RAM on one model, identical output, no files; one ready/loading",flush=True)
            broken=Host(processes,root)
            broken.send("PCM 2003 48000",data[:6400])
            broken.proc.stdin.close()
            broken.result("2003",False)
            assert broken.proc.wait(timeout=20)!=0
            fresh=Host(processes,root)
            fresh.send("PCM 3004 "+str(len(data)),data)
            fresh.result("3004")
            fresh.send("QUIT");assert fresh.proc.wait(timeout=15)==0
            print("PASS: premature EOF is an error; fresh process completes subsequent job",flush=True)
            # Model deletion/OS foreground state never touched by this test.
            cancel=Host(processes,root)
            cancel.send("PCM 4005 "+str(len(data)),data[:3200])
            cancel.proc.kill();cancel.proc.wait(timeout=15)
            assert cancel.out.empty(), "canceled process produced stale final output"
            print("PASS: cancel between body fragments yields no output",flush=True)
finally:
    for p in processes:
        if p.poll() is None:p.kill()
        p.wait()
