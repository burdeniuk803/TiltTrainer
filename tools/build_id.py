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
parser.add_argument('--rtos',default='1')
parser.add_argument('--tick-hz',default='1000')
parser.add_argument('--build-dir',default='build-lab4')
parser.add_argument('--diag',default='0')
parser.add_argument('--heap',default='5504')
parser.add_argument('--stack-check',default='2')
parser.add_argument('--qp',default='0')
parser.add_argument('--port-probe',default='0')
parser.add_argument('--optimization',default='-Os -flto')
args=parser.parse_args()
root=Path(__file__).resolve().parents[1]
paths=[]
for name in ('firmware','tools'):
    for path in (root/name).rglob('*'):
        if not path.is_file() or any(x.startswith('build') or x=='__pycache__' for x in path.relative_to(root).parts):
            continue
        if path.name=='build_id.h' or path.suffix not in ('.c','.h','.s','.ld','.py','.ioc'):
            continue
        paths.append(path)
if args.qp=='1':
    paths.append(Path(__file__).resolve())
paths += [root/'Makefile',root/'docker/Dockerfile',root/'firmware/Makefile',root/'diagram.json',root/'wokwi.toml']
inventory={p.relative_to(root).as_posix():hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(paths)}
configuration={'RTOS':args.rtos,'tick_hz':args.tick_hz,'diagnostic':args.diag,'OS_HEAP':args.heap,'stack_check':args.stack_check,'TT_WOKWI':args.wokwi,'optimization':'-Os -flto','target':'cortex-m0plus'}
if args.qp=='1':
    configuration.update(qp='1a078e8ff21e36ab7c3a2b98a09e43712f18ec9e', port_probe=args.port_probe, optimization=args.optimization)
digest=hashlib.sha256(json.dumps({'inventory':inventory,'configuration':configuration},sort_keys=True).encode()).hexdigest()
header=root/'firmware/Board/build_id.h'
text='#define TT_BUILD_ID "'+digest[:16]+'"\n'
if not header.exists() or header.read_text()!=text:
    header.write_text(text)
lab='lab5' if args.qp=='1' else 'lab4'
output=root/'docs/metrics'/lab/args.build_dir/'source-manifest.json'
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
