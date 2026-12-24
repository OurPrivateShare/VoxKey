#!/usr/bin/env python3
"""Download corresponding Debian source packages named in a generated portable package (never install)."""
import argparse,csv,re,subprocess
from pathlib import Path
p=argparse.ArgumentParser();p.add_argument('manifest',type=Path);p.add_argument('--out',type=Path,required=True)
a=p.parse_args();out=a.out.resolve();out.mkdir(parents=True,exist_ok=False)
sources=set()
with a.manifest.open(encoding='utf-8',newline='') as stream:
    for r in csv.DictReader(stream,delimiter='\t'):
        source,version=r['source'],r['source_version']
        if not re.fullmatch(r'[a-z0-9][a-z0-9+.-]+',source) or not re.fullmatch(r'[0-9][a-zA-Z0-9:+.~-]*',version):raise ValueError('invalid source row')
        sources.add((source,version))
for source,version in sorted(sources):
    target=out/source;target.mkdir()
    subprocess.run(['apt-get','source','--download-only','--only-source',source+'='+version],cwd=target,check=True)
