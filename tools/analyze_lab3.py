#!/usr/bin/env python3
"""Analyze actual UART/VCD inputs; absence of a metric is reported as None."""
from pathlib import Path
import argparse
import bisect
import hashlib
import json
import re
import statistics
from vcd_trace import read,uart
p=argparse.ArgumentParser()
p.add_argument('uart',type=Path)
p.add_argument('--vcd',type=Path)
p.add_argument('--output',type=Path,required=True)
a=p.parse_args()
text=a.uart.read_text(errors='replace')
def summary(values):
    if not values:return None
    ordered=sorted(values)
    return {'n':len(values),'min':min(values),'avg':statistics.mean(values),'max':max(values),'p99':ordered[min(len(ordered)-1,int(.99*len(ordered)))]}
result={'uart':str(a.uart.resolve()),'uart_sha256':hashlib.sha256(a.uart.read_bytes()).hexdigest(),'build_ids':sorted(set(re.findall(r'build=([a-f0-9]+)',text)))}
result['button_isr_to_accept_us']=summary([(int(end)-int(start))&0xffffffff for start,end in re.findall(r'BUTTON edge_us=(\d+) accepted_us=(\d+)',text)])
result['command_first_byte_to_dispatch_us']=summary([(int(end)-int(start))&0xffffffff for start,end in re.findall(r'ACK n=\d+ rx_us=(\d+) start_us=(\d+)',text)])
result['stat_snapshots']=[dict(re.findall(r'(\w+)=([^\s]+)',line)) for line in text.splitlines() if line.startswith(('STAT ','SCHED ','RESOURCE ','IO ','CLOCK ','FLASH '))]
result['store_results']=re.findall(r'STORE t_us=\d+ result=(\w+) seq=(\d+)',text)
result['first_samples_us']={device:int(stamp) for device,stamp in re.findall(r'FIRST device=(\w+) t_us=(\d+)',text)}
times=[int(v) for v in re.findall(r'DATA t_ms=(\d+)',text)]
segments=re.split(r'(?=BOOT product=TiltTrainer)',text)
intervals=[]
for segment in segments:
    stamps=[int(v) for v in re.findall(r'DATA t_ms=(\d+)',segment)]
    intervals.extend((b-a)&0xffffffff for a,b in zip(stamps,stamps[1:]))
result['telemetry_interval_ms']=summary(intervals)
result['telemetry_discontinuities_ms']=[v for v in intervals if v>=100000]
result['telemetry_span_ms']=((times[-1]-times[0])&0xffffffff) if len(times)>1 else None
result['boot_count']=text.count('BOOT product=TiltTrainer')
if result['boot_count']>1:result['telemetry_span_ms']=None
if a.vcd:
    header,names,edges,end=read(a.vcd)
    scale=re.search(r'\$timescale\s+(\d+)\s*(s|ms|us|ns|ps|fs)\s+\$end',' '.join(header))
    if not scale:raise SystemExit('Unsupported or absent VCD timescale; no inferred nanoseconds')
    factor=int(scale[1])*{'s':1e6,'ms':1e3,'us':1,'ns':.001,'ps':1e-6,'fs':1e-9}[scale[2]]
    by_name={name:edges[symbol] for symbol,name in names.items()}
    labels={'D0':'BASE_ACCEPT','D3':'BASE','D4':'ADC_MARK','D6':'MPU_MARK','D7':'STORE'}
    by_channel={key:by_name.get(label,by_name.get(key)) for key,label in labels.items()}
    result['vcd']={'path':str(a.vcd.resolve()),'sha256':hashlib.sha256(a.vcd.read_bytes()).hexdigest(),'end_us':end*factor,'names':list(by_name)}
    # Accept configured channel labels or explicit Dn names, never positional guesses.
    for channel in ['D4','D6','D7']:
        values=by_channel.get(channel)
        if values is None:continue
        rise=None; widths=[];starts=[]
        for t,level in values:
            if level:rise=t;starts.append(t)
            elif rise is not None:widths.append((t-rise)*factor);rise=None
        result['vcd'][channel]={'width_us':summary(widths),'start_interval_us':summary([(b-a)*factor for a,b in zip(starts,starts[1:])])}
    accepted=[t for t,v in (by_channel.get('D0') or []) if v]
    low_edges=[t for t,v in (by_channel.get('D3') or []) if not v]
    latency=[]
    for t in accepted:
        pos=bisect.bisect_right(low_edges,t)-1
        if pos>=0:latency.append((t-low_edges[pos])*factor)
    result['vcd']['physical_base_to_accept_us']=summary(latency)
    def serial_lines(name):
        frames=uart([(t*factor*1000,v) for t,v in by_name.get(name,[])])
        lines=[]; data=bytearray(); first=None
        for stamp,byte in frames:
            if first is None:first=stamp/1000
            if byte==10:
                lines.append((data.decode('ascii',errors='replace').strip(),first,stamp/1000+10e6/115200))
                data.clear();first=None
            elif byte!=13:data.append(byte)
        return lines
    wire_data=[]
    for line,first,last in serial_lines('UART_TX'):
        match=re.search(r'^DATA t_ms=(\d+)',line)
        if match:wire_data.append((int(match[1]),first))
    if wire_data:
        origin,wire_origin=wire_data[0]
        errors=[((stamp-origin)&0xffffffff)*1000-(first-wire_origin) for stamp,first in wire_data]
        result['vcd']['telemetry_clock_disagreement_us']=summary(errors)
        result['vcd']['clock_comparison_note']='Relative DATA timestamp versus UART first-bit time; UART queue/formatting delay contributes. Large disagreements invalidate time claims and are not CPU latency.'
    received=[r for r in serial_lines('UART_RX') if r[0] and len(r[0])<=47 and all(32<=ord(c)<=126 for c in r[0])]
    response_latencies=[]
    loss_fields=[int(v) for v in re.findall(r'(?:rx_overflow|rx_overrun|line_overflow|tx_drop)=(\d+)',text)]
    if loss_fields and not any(loss_fields) and result['boot_count']==1:
        for line,first,last in serial_lines('UART_TX'):
            ack=re.search(r'^ACK n=(\d+) .*cmd=(.*)$',line)
            if ack:
                index=int(ack[1])-1
                if index<len(received) and received[index][0]==ack[2]:response_latencies.append(last-received[index][1])
    result['vcd']['command_first_bit_to_ack_last_bit_us']=summary(response_latencies)
    result['vcd']['response_pairing_note']='ACK n maps only when all observed IO loss counters are zero; otherwise response pairing is withheld.'
result['warnings']=['No S3 acceptance verdict is inferred from host data or missing fields.','Cumulative STATS snapshots need scenario/window interpretation.','ACK logs measure dispatch, not UART response completion.']
a.output.parent.mkdir(parents=True,exist_ok=True)
a.output.write_text(json.dumps(result,ensure_ascii=False,indent=2)+'\n')
print(a.output)
