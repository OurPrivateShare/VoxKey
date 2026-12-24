#!/usr/bin/env python3
"""Bundle a real native Debian amd64 build; no network, installers or host configuration changes."""
import argparse, collections, hashlib, json, os, platform, re, shutil, subprocess, sys, tarfile
from pathlib import Path
from urllib.parse import quote

def run(*args):
    return subprocess.check_output([str(x) for x in args],text=True)
def digest(p):
    h=hashlib.sha256()
    with p.open('rb') as stream:
        for chunk in iter(lambda:stream.read(1<<20),b''):h.update(chunk)
    return h.hexdigest()
def names(name,p):
    return re.findall(r'\(NEEDED\).*?\[(.*?)\]',run('readelf','-d',p))
def cp(src,dst):
    if not src.is_file():raise RuntimeError(f"missing required file: {src}")
    dst.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(src,dst)
def apt_archive_map(folder):
    # Derive attribution from the verified input packages, not the build host.
    out={}; meta={}
    for deb in sorted(folder.glob('*.deb')):
        vals=run('dpkg-deb','-W','--showformat=${Package}\t${Version}\t${Source}',deb).strip().split('\t')
        package,version=vals[:2]; source=vals[2] if len(vals)>2 and vals[2] else package
        if ' (' in source: source,sv=source[:-1].split(' (',1)
        else: sv=re.sub(r'\+b\d+$','',version)
        meta[package]=[version,source,sv]
        with subprocess.Popen(['dpkg-deb','--fsys-tarfile',str(deb)],stdout=subprocess.PIPE) as proc:
            with tarfile.open(fileobj=proc.stdout,mode='r|') as t:
                for f in t:
                    name=f.name.removeprefix('./')
                    if '.so' in name or name.endswith(('gst-plugin-scanner','/xdotool')):out['/'+name]=package
            if proc.wait():raise RuntimeError(f'cannot read Debian package {package}')
    return {'files':out,'meta':meta}
def main():
    a=argparse.ArgumentParser(description=__doc__)
    a.add_argument('--install',type=Path,required=True,help='fresh cmake --install prefix')
    a.add_argument('--source',type=Path,required=True,help='VoxKey source tree')
    a.add_argument('--output',type=Path,required=True,help='NEW directory for portable application')
    a.add_argument('--ui-evidence',type=Path,help='explicit Qt offscreen evidence directory from vox_ui_smoke --capture')
    a.add_argument('--sysroot',type=Path,default=Path('/'),help='Debian x86_64 root matching the compiled binaries')
    a.add_argument('--archives',type=Path,help='verified Debian .deb input pool (required for an extracted sysroot)')
    a.add_argument('--map-cache',type=Path,help='cache scanned map for an immutable .deb input pool')
    a.add_argument('--tar',type=Path,help='create a tar.xz next to output; must not already exist')
    a.add_argument('--media-program',type=Path,required=True,help='output of build_media_linux.sh')
    a.add_argument('--media-sources',type=Path,required=True,help='verified corresponding Debian FFmpeg .dsc, orig and patch archives')
    args=a.parse_args(); root=args.sysroot.resolve(); dist=args.output.resolve()
    if not args.install.is_dir() or not args.source.is_dir() or dist.exists() or (args.tar and args.tar.exists()):raise SystemExit('Use an existing install/ and a fresh output/archive name.')
    if args.map_cache and args.map_cache.is_file():pkgmap=json.loads(args.map_cache.read_text())
    elif args.archives:
        pkgmap=apt_archive_map(args.archives)
        if args.map_cache:args.map_cache.write_text(json.dumps(pkgmap))
    else:pkgmap={'files':{},'meta':{}}
    trip='x86_64-linux-gnu'
    libdirs=[root/'usr/lib'/trip,root/'lib'/trip,root/'usr/lib'/trip/'pulseaudio']
    qplugins=root/'usr/lib'/trip/'qt5/plugins'; gstdir=root/'usr/lib'/trip/'gstreamer-1.0'
    patch=shutil.which('patchelf') or str(root/'usr/bin/patchelf')
    dist.mkdir(parents=True)
    # Do not copy developer build directories, test profiles, audio, models or credentials.
    for exe in ['VoxKey','VoxKeyEngine']:cp(args.install/exe,dist/exe)
    for folder in ['licenses']:
        if (args.install/folder).is_dir():shutil.copytree(args.install/folder,dist/folder)
    for src,rel in [('docs/Handy-LICENSE.txt','Handy-LICENSE.txt'),('third_party/miniaudio/LICENSE','miniaudio-LICENSE'),('third_party/opencc/LICENSE','OpenCC-LICENSE'),('platform/sounds/HANDY-LICENSE.txt','Handy-sounds-LICENSE.txt')]:
        if (args.source/src).is_file():cp(args.source/src,dist/'licenses'/rel)
    static_vad={'silero-vad-v6.2-F32.gguf':'0d871a800c420fdd5d1b17a3aea4296d1c39608f0ff4a9295eb76457eb1c88e6','earshot-v1.2.2.weights':'27d6a6640685ac694a359cf2d55cca3b10dd70417d15fab82c10bbb2fcafdd19'}
    for name,expected in static_vad.items():
        rel='Data/models/'+name; v=args.install/rel
        if not v.is_file() or digest(v)!=expected:raise RuntimeError('missing or unexpected public VAD payload: '+name)
        cp(v,dist/rel)
    textfiles=['README.md','UPDATE.md','docs/PARITY.md','docs/storage.md','docs/engine.md','docs/platform-io.md','docs/linux.md','docs/ui.md','docs/build.md','docs/windows-compatibility.md','docs/earshot.md','docs/ACCEPTANCE.zh-CN.md','third_party/README.md']
    for f in textfiles:
        if (args.source/f).is_file():cp(args.source/f,dist/f)
    evidence = args.ui_evidence if args.ui_evidence else args.source/'ui/evidence'
    for name in ['01-workspace-light.png','02-portable-paths.png','03-settings-dark.png']:
        img=evidence/name
        if img.is_file() and not img.is_symlink():cp(img, dist/'ui/evidence'/name)
    (dist/'qt.conf').write_text('[Paths]\nPrefix=.\nPlugins=plugins\nLibraries=lib\nTranslations=translations\n')
    # System graphics drivers, glibc/loader, C++ ABI and NSS/PAM are deliberately
    # not bundled. Avoid loading an old libstdc++ into a newer host GPU driver.
    exclude=re.compile(r'^(ld-linux.*|linux-vdso.*|lib(c|m|pthread|dl|rt|util|anl|resolv|nss_[^.]*)\.so.*|libstdc\+\+\.so.*|libgcc_s\.so.*|lib(GL|GLX.*|GLdispatch|OpenGL|EGL|drm[^.]*|gbm|vulkan)\.so.*)$')
    queue=collections.deque(); copied={}; system=set(); package_files={}
    def register(src,dst):
        rel='/'+str(src.relative_to(root));relreal='/'+str(src.resolve().relative_to(root))
        package=pkgmap['files'].get(rel) or pkgmap['files'].get(relreal)
        if not package and root==Path('/'):
            try: package=run('dpkg-query','-S',rel).split(': ')[0].split(':')[0]
            except subprocess.CalledProcessError: package=run('dpkg-query','-S',relreal).split(': ')[0].split(':')[0]
        if not package: raise RuntimeError(f'no Debian source attribution for {rel}')
        package_files.setdefault(package,set()).add(str(dst.relative_to(dist)))
    def add(src,dst):
        cp(src,dst);register(src,dst);queue.append(dst)
    queue.extend((dist/'VoxKey',dist/'VoxKeyEngine'))
    cfg=run(args.media_program.resolve(),'-version')
    if '--disable-network' not in cfg or '--disable-gpl' not in cfg or '--disable-nonfree' not in cfg:
        raise RuntimeError('media binary is not the expected LGPL offline build')
    if not {'file','pipe'}==set(re.findall(r'^  (\w+)$', run(args.media_program.resolve(),'-hide_banner','-protocols'),re.M)):
        raise RuntimeError('unexpected media protocols')
    media=dist/'media/VoxKeyMedia';cp(args.media_program,media);queue.append(media)
    sourcepack=dist/'sources/FFmpeg'
    for pattern in ('*.dsc','*.orig.tar.xz','*.debian.tar.xz'):
        found=list(args.media_sources.glob(pattern))
        if len(found)!=1:raise RuntimeError('missing exact media sources: '+pattern)
        cp(found[0],sourcepack/found[0].name)
    cp(Path(__file__).with_name('build_media_linux.sh'),sourcepack/'build_media_linux.sh')
    cp(root/'usr/share/common-licenses/LGPL-2.1',dist/'licenses/FFmpeg-LGPL-2.1.txt')
    (sourcepack/'BUILD.txt').write_text('FFmpeg on Debian: verify the Debian signed Sources metadata, run dpkg-source -x *.dsc, then sh build_media_linux.sh /absolute/extracted/source new-build. The resulting VoxKeyMedia is an independent LGPL 2.1+ local-only program; it can be replaced or rebuilt from the exact sources included here. No GPL or nonfree configuration is enabled.\n'+cfg)
    add(root/'usr/bin/xdotool',dist/'libexec/xdotool')
    plist={'platforms':['libqxcb.so','libqwayland-generic.so','libqwayland-egl.so','libqoffscreen.so'],
      'bearer':['libqgenericbearer.so'],
      'platforminputcontexts':['libcomposeplatforminputcontextplugin.so','libibusplatforminputcontextplugin.so'],
      'audio':['libqtaudio_alsa.so','libqtmedia_pulse.so'],'sqldrivers':['libqsqlite.so'],
      'mediaservice':['libgstmediaplayer.so','libgstaudiodecoder.so'],
      'imageformats':['libqico.so','libqgif.so','libqjpeg.so'],
      'xcbglintegrations':['libqxcb-glx-integration.so','libqxcb-egl-integration.so'],
      'wayland-shell-integration':['libxdg-shell.so'],'wayland-graphics-integration-client':['libqt-plugin-wayland-egl.so']}
    # qt_*.qm is an index: QTranslator rejects the whole translator if any catalog
    # listed by that index cannot be loaded. Include only the actual
    # official zh_CN/zh_TW dependency closure.
    for lang,bundles in {'zh_CN':('qt','qtbase','qtmultimedia','qtscript','qtxmlpatterns'),
                         'zh_TW':('qt','qtbase','qtmultimedia','qtxmlpatterns')}.items():
        for bundle in bundles:
            name=bundle+'_'+lang+'.qm'
            cp(root/'usr/share/qt5/translations'/name,dist/'translations'/name)
            package_files.setdefault('qttranslations5-l10n',set()).add('translations/'+name)
    for category,files in plist.items():
        for f in files:add(qplugins/category/f,dist/'plugins'/category/f)
    for f in ['coreelements','app','playback','audioconvert','audioresample','volume','typefindfunctions','autodetect','wavparse','flac','mpg123','pulseaudio','audioparsers']:
        name=f'libgst{f}.so';add(gstdir/name,dist/'gstreamer-1.0'/name)
    scanner='gst-plugin-scanner';add(root/'usr/lib'/trip/'gstreamer1.0/gstreamer-1.0'/scanner,dist/'libexec'/scanner)
    def lib(name):
        if name in copied:return
        if exclude.match(name):system.add(name);return
        for d in libdirs:
            f=d/name
            if f.is_file():
                out=dist/'lib'/name;copied[name]=out;add(f,out);return
        raise RuntimeError(f'missing distributable or undeclared system dependency: {name}')
    for extra in ['libXtst.so.6','libssl.so.3','libcrypto.so.3']:lib(extra)
    processed=[]
    while queue:
        f=queue.popleft();processed.append(f)
        for dep in names(None,f):lib(dep)
    for exe in processed:
        r=os.path.relpath(dist/'lib',exe.parent)
        subprocess.run([patch,'--set-rpath','$ORIGIN'+('/'+r if r!='.' else ''),str(exe)],check=True)
    lic=dist/'licenses/debian';lic.mkdir(parents=True)
    rows=['binary_package\tversion\tsource\tsource_version\tcorresponding_source\tbundled_files']
    for pkg,files in sorted(package_files.items()):
        meta=pkgmap['meta'].get(pkg)
        if not meta:meta=run('dpkg-query','-W','-f=${Version}\t${source:Package}\t${source:Version}',pkg).split('\t')
        v,src,sv=meta
        notice=root/'usr/share/doc'/pkg/'copyright'
        if not notice.is_file():raise RuntimeError(f'missing exact license file for {pkg}')
        cp(notice,lic/(pkg+'-copyright'))
        rows.append('\t'.join([pkg,v,src,sv,'https://sources.debian.org/src/'+quote(src,safe='')+'/'+quote(sv,safe='')+'/',','.join(sorted(files))]))
    (lic/'sources.tsv').write_text('\n'.join(rows)+'\n')
    for name in ('GPL-2','GPL-3','LGPL-2','LGPL-2.1','LGPL-3','Apache-2.0','Artistic','GFDL-1.3','BSD'):
        f=root/'usr/share/common-licenses'/name
        if f.is_file():cp(f,lic/('COPYING-'+name))
    (dist/'system-libraries.txt').write_text('\n'.join(sorted(system))+'\n')
    (dist/'licenses/README.txt').write_text('Qt is dynamically linked. You may replace the bundled shared libraries with compatible modified versions, and reverse-engineer to debug those modifications as permitted by the applicable licenses. See debian/sources.tsv for exact source package versions and corresponding Debian sources with patches/build rules; debian/*-copyright and COPYING-* contain notices/terms. Review all licenses and source-delivery obligations before redistribution.\n')
    # Offline usability and file integrity can be checked without executing the binaries.
    manifest=''.join(f'{digest(f)}  {f.relative_to(dist)}\n' for f in sorted(dist.rglob('*')) if f.is_file())
    (dist/'SHA256SUMS').write_text(manifest)
    if args.tar:
        with tarfile.open(args.tar,'w:xz',preset=5) as t:t.add(dist,arcname=dist.name)
        print(args.tar,args.tar.stat().st_size,digest(args.tar))
    print('Qt/native libraries:',len(copied),'source packages:',len(package_files),'system libs:',len(system))
if __name__=='__main__':main()
