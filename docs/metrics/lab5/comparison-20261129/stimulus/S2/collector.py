#!/usr/bin/env python3
"""Pinned ordinary collector copied from TiltTrainer tools/collect_lab4.py.
Changes: explicit FR journal commands, bounded 48-byte line check after UART bursts,
transport exception record. MCU validation remains the repository method.
"""
import argparse
import datetime
import hashlib
import json
import re
import time
from pathlib import Path
import serial


def save(path, value):
    staged = path.with_suffix(path.suffix + '.tmp')
    staged.write_text(json.dumps(value, ensure_ascii=False, indent=2) + '\n')
    staged.replace(path)


def validate(text, target_ms, expected_build=None):
    stamps = [int(x) for x in re.findall(r'^DATA t_ms=(\d+)', text, re.M)]
    gaps = [b-a for a,b in zip(stamps, stamps[1:])]
    boots = re.findall(r'^BOOT[^\r\n]*', text, re.M)
    builds = re.findall(r'^BOOT[^\r\n]*build=(\w+)', text, re.M)
    fatal = re.findall(r'FATAL[^\r\n]*', text, re.M)
    span = stamps[-1]-stamps[0] if stamps else 0
    # Serial reconnects/resets or a gap invalidate a claimed continuous interval.
    issues = []
    if span < target_ms: issues.append('insufficient_MCU_interval')
    if len(boots) != 1: issues.append('BOOT_count_not_one')
    if expected_build and builds != [expected_build]: issues.append('build_mismatch')
    if fatal: issues.append('fatal')
    if any(g <= 0 or g > 1000 for g in gaps): issues.append('MCU_continuity_gap')
    errors = len(re.findall(r'^STORE[^\r\n]*result=ERROR',text,re.M))
    return {'valid_interval': not issues, 'target_mcu_ms': target_ms,
            'mcu_interval_ms': span, 'data_count': len(stamps),
            'max_data_gap_ms': max(gaps, default=None), 'boot_count': len(boots),
            'builds': builds, 'fatal': fatal, 'issues': issues,
            'store_errors': errors,
            'persistence_pass': errors == 0 and bool(re.search(r'^STORE[^\r\n]*result=OK',text,re.M)),
            'first_mcu_ms': stamps[0] if stamps else None,
            'last_mcu_ms': stamps[-1] if stamps else None}


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--stand',type=Path,required=True)
    p.add_argument('--out',type=Path,required=True)
    p.add_argument('--port',type=int,default=48502)
    p.add_argument('--scenario',choices=['S1','S2','S3','FR','fault','boundary','startup','UART','burst-work20','extra','diagnostic'],required=True)
    p.add_argument('--target-ms',type=int,required=True)
    p.add_argument('--build',required=True)
    p.add_argument('--host-limit',type=float,default=14400)
    a = p.parse_args(); a.out.mkdir(parents=True,exist_ok=False)
    inputs = {f.name:hashlib.sha256(f.read_bytes()).hexdigest() for f in a.stand.iterdir() if f.is_file()}
    save(a.out/'inputs.json',{'stand':str(a.stand),'hashes':inputs,'args':vars(a)|{'stand':str(a.stand),'out':str(a.out)}})
    start=time.monotonic(); link=None
    while time.monotonic()-start<90:
        try:
            link=serial.serial_for_url(f'rfc2217://127.0.0.1:{a.port}',baudrate=115200,timeout=.1)
            break
        except (OSError,serial.SerialException): time.sleep(.2)
    if link is None:
        save(a.out/'result.json',{'valid_interval':False,'issues':['connection_failed']});return
    pending=b''; text=''; stamp=None; first=None; next_stats=1000; next_rare=30000; count=0; finished=False; warm=False; last_burst=None; restored=0; fr_save=False; fr_readback=False; long_line_sent=False
    def send(command):
        payload=(command+'\n').encode('ascii');link.write(payload);link.flush()
        events.write(json.dumps({'kind':'send','command':command,'mcu_observed_ms':stamp,'host_monotonic':time.monotonic()})+'\n');events.flush()
    transport_error=None
    with (a.out/'uart.raw').open('wb') as raw,(a.out/'events.jsonl').open('w') as events:
        try:
            connected_at=time.monotonic()
            previous_stamp=None
            last_data_wall=connected_at
            frozen_input=inputs["firmware.elf"]
            while time.monotonic()-start<a.host_limit:
                if a.scenario!='diagnostic' and ('FATAL ' in text[-4096:] or (stamp is None and time.monotonic()-connected_at>25)):
                    break
                data=link.read(65536)
                if data:
                    raw.write(data);raw.flush();pending+=data
                    events.write(json.dumps({'kind':'receive','bytes':len(data),'host_monotonic':time.monotonic()})+'\n');events.flush()
                    while b'\n' in pending:
                        line,pending=pending.split(b'\n',1);line=line.decode(errors='replace')+'\n';text+=line
                        m=re.match(r'DATA t_ms=(\d+)',line)
                        if m:
                            stamp=int(m[1])
                            eligible=a.scenario not in ['S1','S2'] or 'mode=TRAINING' in line
                            if first is None and eligible: first=stamp
                        if a.scenario=='diagnostic' and ('DIAG done=1' in line or line.startswith('FATAL')): finished=True
                        if line.startswith('STATS_END') and a.scenario=='S3' and stamp and stamp<first+a.target_ms: send('STATS')
                if stamp != previous_stamp:
                    previous_stamp=stamp
                    last_data_wall=time.monotonic()
                elif time.monotonic()-last_data_wall>75:
                    break
                if stamp is not None:
                    if first is not None and not warm and stamp-first>=180000:
                        warm_result=validate(text,180000,a.build)
                        warm_result.update(training_start_ms=first,training_interval_ms=stamp-first,elf_sha256=frozen_input)
                        save(a.out/'first3min.json',warm_result);warm=True
                        if not warm_result['valid_interval']:break
                    if a.scenario=='S3' and count==0 and stamp>=5000:
                        send('WORK 20000');send('STATS');count+=1
                    if a.scenario=='S2' and stamp>=next_rare:
                        send(['SAVE','LAST','CHECK'][count%3]);count+=1;next_rare+=30000
                    if stamp>=next_stats and a.scenario not in ['S3','diagnostic']:
                        send('STATS');
                        if 'diagnostic' not in a.scenario: send('TASKS')
                        next_stats=stamp+60000
                    if a.scenario=='FR' and not fr_save and stamp>=36000:
                        send('SAVE');fr_save=True
                    if a.scenario=='FR' and not fr_readback and stamp>=110000:
                        for command in ['SAVE','LAST','CHECK','DUMP','STATS','HELP']:
                            send(command)
                        fr_readback=True
                    if a.scenario=='fault' and count<30 and stamp>=5000+count*5000: send('FAULT');count+=1
                    if a.scenario=='startup' and count==0 and stamp>=10000: send('RESET');count+=1
                    if a.scenario=='extra' and stamp>=25000 and count==0:
                        send('PERIOD 10');send('QUIET 1')
                        time.sleep(.6)
                        send('QUIET 0');send('PERIOD 20');send('Q'*47);send('Z'*48);send('CLOCK')
                        send('SAVE');send('LAST');send('CHECK');send('DUMP');send('STATS')
                        count=1
                    if a.scenario=='burst-work20':
                        if stamp>=5000 and count==0:
                            send('WORK 20000');send('STATS');count=1
                        if 1<=count<=40 and stamp>=6000+(count-1)*2000:
                            payload=b'LAST\n'*40
                            link.write(payload);link.flush()
                            events.write(json.dumps(dict(kind='burst40LAST',index=count,mcu_observed_ms=stamp,bytes=len(payload)))+'\n');events.flush()
                            count+=1
                    if a.scenario=='UART' and count<30 and stamp>=5000+count*5000:
                        send('WORK 50000')
                        payload=b'LAST\n'*40
                        link.write(payload);link.flush()
                        events.write(json.dumps({'kind':'flood','bytes':len(payload),'sha256':hashlib.sha256(payload).hexdigest(),'mcu_observed_ms':stamp})+'\n');events.flush()
                        last_burst=stamp;restored=0;long_line_sent=False;count+=1
                    if a.scenario=='UART' and last_burst is not None and not long_line_sent and stamp-last_burst>=600:
                        send('Z'*48);long_line_sent=True
                    if a.scenario=='UART' and last_burst is not None and restored<2 and stamp-last_burst>=1000+restored*1000:
                        send('');send('WORK 0');send('STATS');restored+=1
                    if a.scenario=='boundary' and stamp>=5000+count*60000:
                        values=[0,1000,5000,10000,20000,30000,50000]
                        if count<len(values): send('WORK '+str(values[count]));send('STATS');count+=1
                    if first is not None and stamp-first>=a.target_ms: finished=True
                if finished:
                    send('FAULT')
                    if a.scenario!='diagnostic': send('WORK 0');send('STATS');send('TASKS');send('FLASH')
                    # Tail captures final statistics without counting host time toward duration.
                    tail=time.monotonic()+6
                    while time.monotonic()<tail:
                        data=link.read(65536)
                        if data: raw.write(data);raw.flush();text+=data.decode(errors='replace')
                    break
        except (OSError, serial.SerialException) as error:
            transport_error=type(error).__name__
            events.write(json.dumps({'kind':'transport_error','type':transport_error})+'\n')
        finally: link.close()
    result=validate(text,a.target_ms,a.build)
    if a.scenario=='S2':
        interval=(stamp-first) if stamp is not None and first is not None else 0
        result.update(training_start_ms=first,training_interval_ms=interval,elf_sha256=inputs['firmware.elf'])
        if interval<a.target_ms:
            result['issues'].append('insufficient_interval_after_calibration')
            result['valid_interval']=False
    if transport_error:
        result['issues'].append('serial_transport_error')
        result['valid_interval']=False
    if a.scenario=='diagnostic': result={'done':'DIAG done=1' in text,'fatal':re.findall(r'^FATAL[^\n]*',text,re.M),'build_match':a.build in text}
    result.update({'finished_utc':datetime.datetime.now(datetime.timezone.utc).isoformat(),'host_elapsed_s':time.monotonic()-start,'host_time_is_not_MCU_time':True,'uart_sha256':hashlib.sha256((a.out/'uart.raw').read_bytes()).hexdigest(),'native_stop_required':True,'vcd_validation_pending':True})
    save(a.out/('S2.result.json' if a.scenario=='S2' else 'result.json'),result)
    save(a.out/'collector-finished.json',{'finished':True,'native_stop_required':True})


if __name__=='__main__': main()
