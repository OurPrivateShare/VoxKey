"""Build a reviewed, source-only snapshot for an independent OS build."""
import argparse, hashlib, os, pathlib, zipfile
ROOT=pathlib.Path(__file__).resolve().parents[1]
DIRS=("src","tests","platform","engine","ui","storage","recommend","earshot","tools","docs","third_party")
EXT={".h",".hpp",".c",".cpp",".cxx",".in",".cmake",".qrc",".ps1",".py",".sh",".md",".txt",".svg",".ts"}
EXACT={"earshot/tables.inc","src/catalog.json","recommend/reference_cases.json","recommend/reference_cases.mjs",
       "platform/sounds/marimba_start.wav","platform/sounds/marimba_stop.wav",
       "platform/sounds/pop_start.wav","platform/sounds/pop_stop.wav"}
EXCLUDE={"data","dist","build","builds","cmakefiles","__pycache__","node_modules","target","bundle","fixtures"}
def files():
 selected={p.name:p for p in (ROOT/"CMakeLists.txt",ROOT/"README.md",ROOT/"UPDATE.md") if p.is_file()}
 for directory in DIRS:
  for current,dirs,names in os.walk(ROOT/directory,followlinks=False):
   base=pathlib.Path(current)
   dirs[:]=[n for n in dirs if not (base==ROOT/"earshot" and n=="reference") and not n.startswith((".","build-")) and n.lower() not in EXCLUDE and not (base/n).is_symlink()]
   for n in names:
    p=base/n;rel=p.relative_to(ROOT).as_posix()
    if p.is_symlink() or n.startswith(".") or not p.is_file():continue
    if p.suffix.lower() in EXT or n in {"CMakeLists.txt","LICENSE","COPYING","NOTICE"} or rel in EXACT:
     if p.stat().st_size>12*1024*1024:raise ValueError("Unexpectedly large source: "+rel)
     selected[rel]=p
 scores=ROOT/"earshot"/"reference"/"scores.json"
 if scores.is_file() and not scores.is_symlink() and scores.stat().st_size<2*1024*1024:
  selected["earshot/reference/scores.json"]=scores
 # Never enumerate Data/. Include exactly the two pinned public build seeds;
 # putting a different weight, recording or DB into the project cannot expose it.
 pins={"Data/models/earshot-v1.2.2.weights":(39940,"27d6a6640685ac694a359cf2d55cca3b10dd70417d15fab82c10bbb2fcafdd19"),
       "engine/assets/silero-vad-v6.2-F32.gguf":(1241056,"0d871a800c420fdd5d1b17a3aea4296d1c39608f0ff4a9295eb76457eb1c88e6")}
 for n,(size,digest) in pins.items():
  p=ROOT/n
  if p.is_file() and not p.is_symlink() and p.resolve().is_relative_to(ROOT) and p.stat().st_size==size and hashlib.sha256(p.read_bytes()).hexdigest()==digest:
   selected[n]=p
  else:raise ValueError("Missing or mismatched pinned public seed: "+n)
 return selected
def main():
 parser=argparse.ArgumentParser();parser.add_argument("--tag",required=True);tag=parser.parse_args().tag
 if not tag or any(c not in "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-" for c in tag):raise SystemExit("invalid tag")
 to=ROOT/".build-tools"/"handoff";to.mkdir(parents=True,exist_ok=True);out=to/("VoxKey-source-"+tag+".zip")
 selected=files();manifest={}
 with zipfile.ZipFile(out,"x",zipfile.ZIP_DEFLATED) as z:
  for n,p in sorted(selected.items()):
   data=p.read_bytes();manifest[n]=hashlib.sha256(data).hexdigest();z.writestr(n,data)
  z.writestr("SOURCE-SHA256SUMS.txt","".join(f"{v}  {k}\n" for k,v in manifest.items()))
 now=files()
 if set(now)!=set(manifest) or any(hashlib.sha256(p.read_bytes()).hexdigest()!=manifest[n] for n,p in now.items()):
  raise SystemExit("Sources changed while packaging; do not transfer. Generate a new tagged snapshot after freeze.")
 print(out,hashlib.sha256(out.read_bytes()).hexdigest(),out.stat().st_size)
if __name__=="__main__":main()
