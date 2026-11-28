#!/usr/bin/env python3
"""Synthetic parser fixture, never a simulated MCU measurement."""
from pathlib import Path
import json
import subprocess
import sys
root=Path(__file__).resolve().parents[1]
work=root/'tests/build/analysis-fixture';work.mkdir(parents=True,exist_ok=True)
(work/'fixture.uart').write_text('SYNTHETIC PARSER FIXTURE\nBOOT product=TiltTrainer build=abcdef\nBUTTON edge_us=4294967290 accepted_us=20\nACK n=1 rx_us=7 start_us=27 cmd=STATS\nSTAT name=imu n=99 min_us=1 avg_us=2 max_us=3\nDATA t_ms=100\nDATA t_ms=300\n')
(work/'fixture.vcd').write_text('$timescale 2us $end\n$scope module logic $end\n$var wire 1 ! BASE $end\n$var wire 1 " BASE_ACCEPT $end\n$var wire 1 # MPU_MARK $end\n$enddefinitions $end\n#0\n1!\n0"\n0#\n#5\n0!\n#8\n1#\n#12\n0#\n#20\n1"\n#21\n0"\n')
subprocess.run([sys.executable,str(root/'tools/analyze_lab3.py'),str(work/'fixture.uart'),'--vcd',str(work/'fixture.vcd'),'--output',str(work/'parsed.json')],check=True)
r=json.loads((work/'parsed.json').read_text())
assert r['button_isr_to_accept_us']['max']==26
assert r['command_first_byte_to_dispatch_us']['max']==20
assert r['vcd']['D6']['width_us']['max']==8
assert r['vcd']['physical_base_to_accept_us']['max']==30
assert r['telemetry_interval_ms']['max']==200
print('PASS parser SYNTHETIC fixture: timestamp wrap, named channels, 2us VCD timescale; not MCU evidence')
(work/'jump.uart').write_text('BOOT product=TiltTrainer build=abcdef\nDATA t_ms=1112\nDATA t_ms=4296279\nBOOT product=TiltTrainer build=abcdef\nDATA t_ms=100\nDATA t_ms=300\nCLOCK now_us=300000 long_gaps=1\n')
subprocess.run([sys.executable,str(root/'tools/analyze_lab3.py'),str(work/'jump.uart'),'--output',str(work/'jump.json')],check=True)
r=json.loads((work/'jump.json').read_text())
assert r['telemetry_interval_ms']['max']==4295167
assert r['telemetry_discontinuities_ms']==[4295167]
assert r['telemetry_span_ms'] is None and r['boot_count']==2
assert r['stat_snapshots'][0]['long_gaps']=='1'
print('PASS parser SYNTHETIC regression: large clock jump retained, reboots segmented and CLOCK faults parsed')
