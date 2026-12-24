#!/usr/bin/env python3
"""Read-only packaged inputs; use a new isolated workspace. Never opens a desktop or microphone."""
import argparse, hashlib, json, os, shutil, sqlite3, subprocess
from pathlib import Path
def sha(p):
    with p.open('rb') as f:
        h=hashlib.sha256()
        for b in iter(lambda:f.read(1<<20),b''):h.update(b)
        return h.hexdigest()
def main():
    p=argparse.ArgumentParser();p.add_argument('package',type=Path);p.add_argument('--work',type=Path,required=True)
    p.add_argument('--fixtures',type=Path,help='optional existing licensed public JFK/beijing fixtures (not distributed)')
    a=p.parse_args(); src=a.package.resolve(); wd=a.work.resolve();wd.mkdir(parents=True,exist_ok=False)
    if (src/'Data/voxkey.db').exists():raise ValueError('supply a pristine package, not a live installation')
    for line in (src/'SHA256SUMS').read_text().splitlines():
        digest,name=line.split('  ',1); f=(src/name).resolve()
        assert f.is_relative_to(src) and f.is_file() and sha(f)==digest,name
    install=wd/'便携 路径 A';other=wd/'独立 工作目录';other.mkdir()
    shutil.copytree(src,install)
    home=wd/'独立主目录';home.mkdir();env=dict(os.environ,HOME=str(home),LANG='C.UTF-8',QT_QPA_PLATFORM='offscreen')
    for key in ('DISPLAY','WAYLAND_DISPLAY','DBUS_SESSION_BUS_ADDRESS','PULSE_SERVER','QT_PLUGIN_PATH','LD_LIBRARY_PATH'):env.pop(key,None)
    def run(*args,expect=0):
        r=subprocess.run([str(install/'VoxKey'),*map(str,args)],cwd=other,env=env,capture_output=True,timeout=300)
        if r.returncode!=expect:raise ValueError((r.returncode,r.stderr.decode(errors='replace')[-1200:]))
        return r.stdout if expect==0 else r.stderr
    def jsonrun(*args):return json.loads(run(*args,'--json'))
    print('version:',run('--version').decode().strip())
    rows=jsonrun('--list-models');assert any(r['id']=='silero-vad-v6.2' and r['installed'] for r in rows)
    assert not any(r.get('role')=='asr' and r['installed'] for r in rows),'distributable must not include ASR weights'
    assert any(d['type']=='cpu' for d in jsonrun('--list-devices')['devices'])
    db=install/'Data/voxkey.db'
    assert db.is_file() and not (other/'Data').exists()
    with sqlite3.connect(db) as conn:
        conn.executemany('INSERT OR REPLACE INTO settings(key,value) VALUES(?,?)',
                         [('probe',json.dumps(['保留设置'])),('selected_language','["en"]'),('transcribe_threads','[3]')])
    moved=wd/'移动 后 B';install.rename(moved);install=moved
    with sqlite3.connect(install/'Data/voxkey.db') as conn:assert json.loads(conn.execute("select value from settings where key='probe'").fetchone()[0])==['保留设置']
    assert not (other/'Data').exists()
    if a.fixtures:
        fixtures=a.fixtures.resolve(); model=fixtures/'whisper-tiny.en-Q8_0.gguf';wav=fixtures/'jfk.wav'
        assert sha(model)=='e8c9b73c06344307d8b346e07fbe93dd88d894627854bcff31523f1ce44394fa'
        assert sha(wav)=='59dfb9a4acb36fe2a2affc14bacbee2920ff435cb13cc314a08c13f66ba7860e'
        shutil.copy2(model,install/'Data/models'/model.name)
        assert any(r['id']=='whisper-tiny.en' and r['installed'] for r in jsonrun('--list-models'))
        for filename in ('jfk.wav','jfk.m4a','jfk.ogg','jfk.opus','jfk-video.mp4','jfk-video.mkv'):
            audio=fixtures/filename
            if not audio.is_file():continue
            before=sha(audio);res=jsonrun('--transcribe-file',audio,'--model','whisper-tiny.en')
            assert 'country' in res['text'].lower(),(filename,res['text']);assert before==sha(audio)
            print(filename,'PASS',res.get('best_ms'),'ms')
    assert not (home/'.local/share/VoxKey').exists() and not (other/'Data').exists()
    print('PASS: manifest, default catalog, CPU, persistent settings, relocation, unchanged source.')
if __name__=='__main__':main()
