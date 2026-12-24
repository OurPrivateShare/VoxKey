"""Assemble a Windows developer candidate using explicit redistributable sources."""
import argparse
import hashlib
import json
import os
import shutil
import tempfile
import uuid
import zipfile
from pathlib import Path
from pe_audit import inspect
from windows7_audit import audit

QT_PLUGINS = {
    "platforms":["qwindows","qoffscreen"],
    "sqldrivers":["qsqlite"],
    "audio":["qtaudio_windows"],
    "mediaservice":["dsengine","wmfengine","qtmedia_audioengine"],
    "styles":["qwindowsvistastyle"],
    "imageformats":["qjpeg","qico","qgif"],
}
QT_MODULES=("Core","Gui","Widgets","Network","Sql","Multimedia")
SOURCE_PINS={"qttranslations":"d5788e86257b21d5323f1efd94376a213e091d1e5e03b45a95dd052b5f570db8","qtbase":"909fad2591ee367993a75d7e2ea50ad4db332f05e1c38dd7a5a274e156a4e0f8",
             "qtmultimedia":"0c3758810e5131aabcf76e4965e4c18b8911af54d9edd9305d2a8278d8346df5"}
def digest(path):
    h=hashlib.sha256()
    with path.open("rb") as src:
        for block in iter(lambda:src.read(1024*1024),b""):h.update(block)
    return h.hexdigest()

def qt_translation_dependencies(qm):
    # Qt QM Dependencies block: QDataStream (big-endian) UTF-16 QString entries.
    b=qm.read_bytes()
    if b[:16]!=bytes.fromhex("3cb86418caef9c95cd211cbf60a1bddd"):raise ValueError("Invalid QM magic: "+qm.name)
    start=16
    while start<len(b):
        if start+5>len(b):raise ValueError("Truncated QM block")
        tag=b[start];size=int.from_bytes(b[start+1:start+5],"big");start+=5
        if start+size>len(b):raise ValueError("Truncated QM payload")
        if tag==0x96:
            pos=start;end=start+size
            while pos<end:
                if pos+4>end:raise ValueError("Truncated QM requirement")
                n=int.from_bytes(b[pos:pos+4],"big");pos+=4
                if n%2 or n>200 or pos+n>end:raise ValueError("Bad QM requirement size")
                dep=b[pos:pos+n].decode("utf-16be");pos+=n
                if not dep or not all(c.isascii() and (c.isalnum() or c in "_-") for c in dep):raise ValueError("Unexpected QM catalog name")
                yield dep+".qm"
        start+=size

def zip_tree(root,out):
    with zipfile.ZipFile(out,"x",compression=zipfile.ZIP_DEFLATED,compresslevel=6) as z:
        for f in sorted(root.rglob("*")):
            if f.is_file():z.write(f,root.name+"/"+f.relative_to(root).as_posix())

def main():
    p=argparse.ArgumentParser(description=__doc__)
    for s in ("gui","worker","qt","vc-crt","ucrt","asr-source"):
        p.add_argument("--"+s,required=True,type=Path)
    p.add_argument("--mingw-bin",type=Path)
    p.add_argument("--media-bundle",type=Path,help="Verified project-built optional offline FFmpeg helper and its corresponding-source licenses")
    p.add_argument("--media-sha256",help="Required with --media-bundle")
    p.add_argument("--worker-sha256",required=True,help="Digest of the separately verified, fully linked worker")
    p.add_argument("--tag",default="development")
    a=p.parse_args();root=Path(__file__).resolve().parents[1]
    if not a.tag or not all(c.isalnum() or c in ".-_" for c in a.tag):p.error("Invalid package tag")
    dist=root/"dist";dist.mkdir(exist_ok=True)
    name=f"VoxKey-{a.tag}-windows-x64"
    target=dist/name
    if target.exists() or (dist/(name+".zip")).exists():raise SystemExit("Output exists. Choose a new --tag; never overwrite user Data.")
    # Temporary staging under the project only; publish after validation.
    tmp_parent=root/".build-tools";tmp_parent.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="package-",dir=tmp_parent) as temp:
        stage=Path(temp)/name;stage.mkdir()
        copy=lambda src,dst: shutil.copy2(src,dst)
        if digest(a.worker).lower()!=a.worker_sha256.lower():raise ValueError("Worker does not match the verified build")
        for src,label in ((a.gui,"VoxKey.exe"),(a.worker,"VoxKeyEngine.exe")):
            before=digest(src)
            if src.stat().st_size<4096:raise ValueError(f"Unfinished binary: {src.name}")
            copy(src,stage/label)
            if digest(stage/label)!=before or digest(src)!=before:raise ValueError(f"Concurrent relink: {src.name}")
        if bool(a.media_bundle)!=bool(a.media_sha256):raise ValueError("Specify both media bundle and its tested SHA-256, or neither")
        if a.media_bundle:
            media=a.media_bundle/"media"/"VoxKeyMedia.exe"
            if digest(media).lower()!=a.media_sha256.lower():raise ValueError("Unverified media helper")
            (stage/"media").mkdir();copy(media,stage/"media"/media.name)
            if digest(stage/"media"/media.name).lower()!=a.media_sha256.lower():raise ValueError("Media helper changed during copy")
        for family,basenames in QT_PLUGINS.items():
            out=stage/"plugins"/family;out.mkdir(parents=True,exist_ok=True)
            for base in basenames:copy(a.qt/"plugins"/family/(base+".dll"),out)
        translationdir=stage/"translations";translationdir.mkdir()
        for catalog_name in ("qt_zh_CN.qm","qtbase_zh_CN.qm","qtmultimedia_zh_CN.qm","qt_zh_TW.qm","qtbase_zh_TW.qm","qtmultimedia_zh_TW.qm"):
            tf=a.qt/"translations"/catalog_name
            if tf.exists():
                required=[tf];included=set()
                for catalog in required:
                    if catalog.name in included:continue
                    if not catalog.is_file():raise ValueError("Missing referenced Qt translation: "+catalog.name)
                    included.add(catalog.name);copy(catalog,translationdir)
                    required.extend(catalog.parent/n for n in qt_translation_dependencies(catalog))
        if not any((translationdir/n).exists() for n in ("qt_zh_CN.qm","qtbase_zh_CN.qm")):raise ValueError("Missing official Qt Chinese translations")
        for mod in QT_MODULES:copy(a.qt/"bin"/("Qt5"+mod+".dll"),stage)
        # Microsoft SDK application-local UCRT redist, never System32.
        if not (a.ucrt/"ucrtbase.dll").is_file():raise ValueError("Missing x64 UCRT redist")
        for f in a.ucrt.glob("*.dll"):copy(f,stage)
        queue=[*stage.rglob("*.exe"),*stage.rglob("*.dll")];seen=set();external=set();report={}
        for f in queue:
            key=f.relative_to(stage).as_posix()
            if key in seen:continue
            seen.add(key);record=inspect(f);report[key]=record
            if record["machine"]!="0x8664":raise ValueError(f"Wrong architecture: {key}")
            for dep in record["imports"]:
                if (stage/dep).is_file():continue
                if dep.startswith("qt5"):
                    src=a.qt/"bin"/dep
                    if any(x in dep for x in ("webkit","webengine","qml","quick")):raise ValueError(f"Forbidden UI dependency: {dep}")
                elif dep.startswith(("msvcp","vcruntime","concrt","vccorlib")):
                    src=a.vc_crt/dep
                elif dep.startswith(("libgcc","libstdc++","libwinpthread","libgomp")):
                    if not a.mingw_bin:raise ValueError(f"MinGW runtime path required for {dep}")
                    src=a.mingw_bin/dep
                else:
                    external.add(dep);continue
                copy(src,stage/dep);queue.append(stage/dep)
        (stage/"qt.conf").write_text("[Paths]\nPrefix=.\nPlugins=plugins\nTranslations=translations\n",encoding="ascii")
        notices=stage/"licenses";notices.mkdir()
        if a.media_bundle:
            media_licenses=a.media_bundle/"licenses"
            if not media_licenses.is_dir() or not any(f.is_file() and f.name.lower().endswith((".tar.xz",".tar.gz",".tar.bz2",".zip")) for f in media_licenses.rglob("*")):
                raise ValueError("Missing matching full media library source archive")
            for f in media_licenses.rglob("*"):
                if f.is_symlink() or (f.is_file() and f.suffix.lower() in {".exe",".dll",".key",".wav",".gguf",".db"}):raise ValueError("Unexpected media license payload")
            shutil.copytree(media_licenses,notices/"ffmpeg")
            # The nested helper needs its own app-local downlevel runtime
            # on an unpatched old system. Do not rely on the user's PATH.
            helper_record=inspect(stage/"media"/"VoxKeyMedia.exe")
            if any(n.startswith("api-ms-win-crt-") or n=="ucrtbase.dll" for n in helper_record["imports"]):
                for f in a.ucrt.glob("*.dll"):copy(f,stage/"media")
            for n in helper_record["imports"]:
                if n.startswith(("libgcc","libstdc++","libwinpthread","libgomp","msvcp","vcruntime")) and (stage/n).is_file():
                    copy(stage/n,stage/"media")
            for f in (stage/"media").glob("*.dll"):
                report[f.relative_to(stage).as_posix()]=inspect(f)
        for fname in ("LICENSE","THIRD-PARTY-LICENSES.md"):copy(a.asr_source/fname,notices/("transcribe-cpp-"+fname))
        if (a.asr_source/"ggml"/"LICENSE").exists():copy(a.asr_source/"ggml"/"LICENSE",notices/"ggml-LICENSE")
        if (root/"docs"/"Handy-LICENSE.txt").exists():copy(root/"docs"/"Handy-LICENSE.txt",notices)
        if (stage/"libwinpthread-1.dll").is_file():
            for label in ("winpthreads-COPYING.txt","gcc-COPYING.RUNTIME.txt","gcc-COPYING3.txt"):
                copy(root/"tools"/"licenses"/label,notices)
        rec=root/"recommend"
        if rec.is_dir():
            dest=notices/"recommend";dest.mkdir()
            for n in ("LICENSE-Handy.txt","LICENSE-MIT.txt","README.md"):copy(rec/n,dest)
        for f in (root/"third_party").glob("**/*"):
            if f.is_file() and f.name.lower().startswith(("license","copying","notice")):
                path=notices/"project"/f.relative_to(root/"third_party");path.parent.mkdir(parents=True,exist_ok=True);copy(f,path)
        # Both corresponding Qt sources are included, not just a volatile URL.
        srcdir=notices/"qt-source";srcdir.mkdir()
        for mod,h in SOURCE_PINS.items():
            f=root/".build-tools"/"qt-sources"/(mod+"-everywhere-src-5.15.2.tar.xz")
            if not f.is_file() or digest(f)!=h:raise ValueError("Run tools/fetch-qt-sources.ps1 to obtain "+mod)
            copy(f,srcdir)
        text=("VoxKey uses dynamically linked Qt 5.15.2 (Qt Company and contributors). "
              "Qt base and multimedia can be replaced with ABI-compatible builds; "
              "source archives with license texts and bundled third-party notices are in qt-source/. "
              "The MSVC and Universal CRT files are Microsoft's redistributable runtime components. "
              "The native inference code has separate MIT/third-party licenses. No transcription weights are bundled; only pinned, redistributable auxiliary VAD weights are included.\n")
        (notices/"README.txt").write_text(text,encoding="utf-8")
        if not (root/"README.md").is_file():raise ValueError("Missing project README.md for the distributable")
        copy(root/"README.md",stage)
        copy(root/"UPDATE.md",stage)
        documentation=stage/"docs";documentation.mkdir()
        for f in sorted((root/"docs").glob("*.md")):copy(f,documentation)
        copy(root/"docs"/"Handy-LICENSE.txt",documentation)
        thirdparty=stage/"third_party";thirdparty.mkdir()
        copy(root/"third_party"/"README.md",thirdparty)
        for component in ("opencc","miniaudio"):
            (thirdparty/component).mkdir()
            copy(root/"third_party"/component/"LICENSE",thirdparty/component/"LICENSE")
        # Only these authorized images from isolated test widgets; no personal screenshots.
        evidence=stage/"ui"/"evidence";evidence.mkdir(parents=True)
        for shot in ("00-home.png","01-workspace-light.png","02-portable-paths.png","03-settings-dark.png",
                     "04-history-details.png","05-ai-providers.png","06-models.png"):
            screenshot=root/"ui"/"evidence"/shot
            if screenshot.is_symlink() or not screenshot.is_file() or screenshot.stat().st_size>4*1024*1024:
                raise ValueError("Missing or invalid synthetic UI evidence: "+shot)
            copy(screenshot,evidence/shot)
        # Keep license texts directly accessible as well as the complete sources.
        import tarfile
        with tarfile.open(srcdir/"qtbase-everywhere-src-5.15.2.tar.xz","r:xz") as tar:
            wanted={"LICENSE.GPL3","LICENSE.LGPL3","LGPL_EXCEPTION.txt"}
            for entry in tar:
                parts=entry.name.split("/")
                if entry.isfile() and len(parts)==2 and parts[-1] in wanted:
                    (notices/("Qt-"+parts[-1])).write_bytes(tar.extractfile(entry).read())
        if not (notices/"Qt-LICENSE.LGPL3").exists():raise ValueError("Qt LGPL text missing")
        w7=audit(report)
        (stage/"win7-static-audit.json").write_text(json.dumps(w7,ensure_ascii=False,indent=2),encoding="utf-8")
        if w7["known_blocking_static"]:raise ValueError("Known newer-OS static imports: "+str(w7["known_blocking_static"][:5]))
        (stage/"pe-imports.json").write_text(json.dumps(report,ensure_ascii=False,indent=1),encoding="utf-8")
        (stage/"system-dependencies.txt").write_text(
            "External imports (not certification against an older system):\n"+"\n".join(sorted(external))+"\n",encoding="utf-8")
        aux=root/"engine"/"assets"/"silero-vad-v6.2-F32.gguf"
        if not aux.is_file() or digest(aux)!="0d871a800c420fdd5d1b17a3aea4296d1c39608f0ff4a9295eb76457eb1c88e6":raise ValueError("Missing or incorrect public Silero VAD asset")
        modeldir=stage/"Data"/"models";modeldir.mkdir(parents=True);copy(aux,modeldir)
        silero=notices/"silero";silero.mkdir();copy(aux.parent/"Silero-LICENSE.txt",silero);copy(aux.parent/"README.md",silero)
        allowed_weights={modeldir/aux.name}
        if (root/"earshot"/"CMakeLists.txt").is_file():
            ear=root/"Data"/"models"/"earshot-v1.2.2.weights"
            if not ear.is_file() or ear.stat().st_size!=39940 or digest(ear)!="27d6a6640685ac694a359cf2d55cca3b10dd70417d15fab82c10bbb2fcafdd19":
                raise ValueError("Missing public Earshot developer seed; tools/fetch_auxiliary.py earshot")
            copy(ear,modeldir);allowed_weights.add(modeldir/ear.name)
            earlic=notices/"earshot";earlic.mkdir()
            copy(root/"earshot"/"LICENSE-MIT.txt",earlic)
            if (root/"earshot"/"README.md").is_file():copy(root/"earshot"/"README.md",earlic)
        if any(f.suffix.lower() in {".db",".wav",".gguf",".bin",".weights"} and f not in allowed_weights for f in stage.rglob("*") if f.is_file()):
            raise ValueError("Unexpected database, recording or model in release")
        manifest="\n".join(f"{digest(f)}  {f.relative_to(stage).as_posix()}" for f in sorted(stage.rglob("*")) if f.is_file())
        (stage/"SHA256SUMS.txt").write_text(manifest+"\n",encoding="utf-8")
        archive=Path(temp)/(name+".zip");zip_tree(stage,archive)
        # A Windows TemporaryDirectory has a private ACL. Copy into dist so
        # the extracted directory and ZIP inherit the enclosing project's ACL,
        # rather than moving that ACL from the build account into a release.
        token=uuid.uuid4().hex
        ready=dist/(".candidate-"+token);zipready=dist/(".archive-"+token)
        # Exercise the artifact the recipient really gets, rather than a separate staging tree.
        ready.mkdir();expected={f.relative_to(stage).as_posix():digest(f) for f in stage.rglob("*") if f.is_file()}
        with zipfile.ZipFile(archive,"r") as z:
            names=set()
            for entry in z.infolist():
                prefix=name+"/"
                if not entry.filename.startswith(prefix) or entry.is_dir():raise ValueError("Invalid archive root")
                rel=entry.filename[len(prefix):]
                if rel not in expected or rel in names:raise ValueError("Unexpected or repeated archive entry")
                names.add(rel);dst=ready/rel;dst.parent.mkdir(parents=True,exist_ok=True)
                with z.open(entry) as inp,dst.open("xb") as out:shutil.copyfileobj(inp,out)
                if digest(dst)!=expected[rel]:raise ValueError("Extracted file differs from verified staging: "+rel)
            if names!=set(expected):raise ValueError("Missing extracted archive files")
        shutil.copyfile(archive,zipready)
        if digest(zipready)!=digest(archive):raise RuntimeError("Final archive copy failed")
        ready.rename(target);zipready.rename(dist/archive.name)
        print(f"{dist/archive.name}\nSHA-256: {digest(dist/archive.name)}")

if __name__=="__main__":main()
