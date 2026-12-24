"""Derive small local codec fixtures from the already-licensed spoken excerpt.
Never bundled. Uses only previously validated test tool, not the delivery helper."""
from pathlib import Path
import hashlib, subprocess
base=Path(__file__).resolve().parent
src=base.parents[1]/"engine"/".fixtures"/"beijing.wav"
ff=base.parents[1]/"engine"/".fixtures"/"tools"/"imageio_ffmpeg"/"binaries"/"ffmpeg-win-x86_64-v7.1.exe"
if hashlib.sha256(ff.read_bytes()).hexdigest()!="2ce797a0f88d7f067180338fb227f7b1928ea727bd9a4d7a1d022f7c52af71a3":raise SystemExit("test converter digest mismatch")
d=base/"fixtures"/"formats";d.mkdir(exist_ok=True,parents=True)
formats={"wav":("wav","pcm_s16le"),"mp3":("mp3","libmp3lame"),"flac":("flac","flac"),"m4a":("mp4","aac"),"aac":("adts","aac"),
"ogg":("ogg","libvorbis"),"oga":("ogg","libvorbis"),"opus":("opus","libopus"),"aif":("aiff","pcm_s16be"),"aiff":("aiff","pcm_s16be"),
"mp4":("mp4","aac"),"m4v":("mp4","aac"),"mov":("mov","aac"),"webm":("webm","libopus"),"mkv":("matroska","libopus")}
for ext,(container,encoder) in formats.items():
    out=d/("excerpt."+ext)
    if out.exists(): continue
    subprocess.run([str(ff),"-nostdin","-hide_banner","-loglevel","error","-protocol_whitelist","file,pipe","-i",str(src),"-map","0:a:0","-t","2","-vn","-ac","1","-ar","16000","-c:a",encoder,"-f",container,str(out)],check=True)
print(len(formats),"derived local spoken fixtures (2s each); CC BY-SA 4.0, Caq, use only in development, not bundled.")
