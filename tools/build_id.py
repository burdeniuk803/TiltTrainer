#!/usr/bin/env python3
"""Hash the effective source inventory. Deliberately excludes generated outputs."""
from pathlib import Path
import hashlib
import json
import subprocess
import shutil
import argparse
parser=argparse.ArgumentParser()
parser.add_argument('--wokwi',choices=['0','1'],default='1')
args=parser.parse_args()
root=Path(__file__).resolve().parents[1]
paths=[]
for name in ('firmware','tools'):
    for path in (root/name).rglob('*'):
        if not path.is_file() or any(x in path.parts for x in ('build','__pycache__')):
            continue
        if path.name=='build_id.h' or path.suffix not in ('.c','.h','.s','.ld','.py','.ioc'):
            continue
        paths.append(path)
paths += [root/'Makefile',root/'docker/Dockerfile',root/'firmware/Makefile',root/'diagram.json',root/'wokwi.toml']
inventory={str(p.relative_to(root)):hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(paths)}
configuration={'TT_WOKWI':args.wokwi,'optimization':'-Os -flto','target':'cortex-m0plus'}
digest=hashlib.sha256(json.dumps({'inventory':inventory,'configuration':configuration},sort_keys=True).encode()).hexdigest()
header=root/'firmware/Board/build_id.h'
text='#define TT_BUILD_ID "'+digest[:16]+'"\n'
if not header.exists() or header.read_text()!=text:
    header.write_text(text)
output=root/'docs/metrics/lab3/source-manifest.json'
output.parent.mkdir(parents=True,exist_ok=True)
base=None
if shutil.which('git'):
    result=subprocess.run(['git','rev-parse','HEAD'],cwd=root,text=True,capture_output=True)
    if result.returncode==0: base=result.stdout.strip()
    elif output.exists(): base=json.loads(output.read_text()).get('base_commit')
elif output.exists():
    base=json.loads(output.read_text()).get('base_commit')
output.write_text(json.dumps({'source_id':digest,'base_commit':base,'configuration':configuration,'inventory':inventory},indent=2)+'\n')
print('TiltTrainer source_id='+digest[:16])
