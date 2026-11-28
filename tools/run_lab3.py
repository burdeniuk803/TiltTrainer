#!/usr/bin/env python3
"""Run one real Wokwi CLI scenario; retain stdout, UART, VCD and provenance."""
from pathlib import Path
import argparse
import datetime
import hashlib
import json
import os
import shutil
import subprocess
root=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser()
p.add_argument('scenario',choices=['S1','S2','S3','fault','sweep','startup'])
p.add_argument('--cli',default='wokwi-cli')
a=p.parse_args()
if not shutil.which(a.cli) or not os.environ.get('WOKWI_CLI_TOKEN'):
    raise SystemExit('Not run: install official Wokwi CLI and supply an existing WOKWI_CLI_TOKEN. No trial activation.')
stamp=datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%SZ')
out=root/'docs/metrics/lab3'/f'{a.scenario}-{stamp}'
out.mkdir(parents=True,exist_ok=False)
captures=root/'docs/captures/lab3'; captures.mkdir(exist_ok=True)
vcd=captures/f'{a.scenario}-{stamp}.vcd'
timeouts=json.loads((root/'tests/scenarios/timeouts.json').read_text())
command=[a.cli,str(root),'--scenario',f'tests/scenarios/{a.scenario}.yaml','--timeout',str(timeouts[a.scenario]),'--serial-log-file',str(out/'uart.txt'),'--vcd-file',str(vcd)]
manifest={'started_utc':stamp,'command':command,'scenario_sha256':hashlib.sha256((root/f'tests/scenarios/{a.scenario}.yaml').read_bytes()).hexdigest(),'source':json.loads((root/'docs/metrics/lab3/source-manifest.json').read_text()),'elf_sha256':hashlib.sha256((root/'firmware/build/firmware.elf').read_bytes()).hexdigest()}
with (out/'stdout.txt').open('w') as log:
    result=subprocess.run(command,cwd=root,stdout=log,stderr=subprocess.STDOUT)
manifest['exit_code']=result.returncode
manifest['finished_utc']=datetime.datetime.now(datetime.timezone.utc).isoformat()
manifest['files']={str(f.relative_to(root)):hashlib.sha256(f.read_bytes()).hexdigest() for f in [out/'uart.txt',out/'stdout.txt',vcd] if f.exists()}
(out/'run.json').write_text(json.dumps(manifest,indent=2)+'\n')
print(out)
raise SystemExit(result.returncode)
