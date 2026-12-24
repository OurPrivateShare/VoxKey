"""Developer-only: fetch public, pinned build inputs, never replace existing files."""
import argparse, hashlib, os, pathlib, shutil, tempfile, urllib.request
ROOT=pathlib.Path(__file__).resolve().parents[1]
FILES={
 "earshot":("Data/models/earshot-v1.2.2.weights","https://raw.githubusercontent.com/pykeio/earshot/c400f15bd232dda30a297eec90235bd09066cab7/src/weights.bin",
            39940,"27d6a6640685ac694a359cf2d55cca3b10dd70417d15fab82c10bbb2fcafdd19"),
 "silero":("engine/assets/silero-vad-v6.2-F32.gguf","https://huggingface.co/handy-computer/silero-vad-v6.2-gguf/resolve/97bbd75179f535e4708bccdf61e9278b8b60dfc7/silero-vad-v6.2-F32.gguf",
           1241056,"0d871a800c420fdd5d1b17a3aea4296d1c39608f0ff4a9295eb76457eb1c88e6")}
def fetch(key):
 rel,url,size,want=FILES[key];out=ROOT/rel
 if not out.resolve().is_relative_to(ROOT) or any(p.is_symlink() or getattr(p,"is_junction",lambda:False)() for p in [out,*out.parents] if p!=ROOT and p.is_relative_to(ROOT)):
  raise RuntimeError("Refusing indirect project seed path")
 out.parent.mkdir(parents=True,exist_ok=True)
 if out.exists():
  if out.stat().st_size!=size or hashlib.sha256(out.read_bytes()).hexdigest()!=want:raise RuntimeError("Existing file differs; refusing overwrite: "+rel)
  print("Verified",rel);return
 with urllib.request.urlopen(url,timeout=45) as r:
  if not r.geturl().startswith("https://"):raise RuntimeError("HTTPS required")
  data=r.read(size+1)
 if len(data)!=size or hashlib.sha256(data).hexdigest()!=want:raise RuntimeError("Unexpected public model payload: "+key)
 with out.open("xb") as f:f.write(data)
 print("Fetched and verified",rel)
if __name__=="__main__":
 p=argparse.ArgumentParser(description=__doc__);p.add_argument("seed",choices=sorted(FILES),nargs="+")
 for k in p.parse_args().seed:fetch(k)
