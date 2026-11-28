#!/usr/bin/env python3
"""Prepare deterministic Wokwi inputs. Generating a file is not a test run."""
from pathlib import Path
import json
import random
root=Path(__file__).resolve().parents[1]
destination=root/'tests/scenarios'
destination.mkdir(exist_ok=True)
def serial(text): return {'write-serial':text+'\n'}
def delay(ms): return {'delay':f'{ms}ms'}
def control(part,name,value): return {'set-control':{'part-id':part,'name':name,'value':value}}
def press(ms=80): return [control('base','pressed',1),delay(ms),control('base','pressed',0)]
def save(name,steps,timeout):
    (destination/(name+'.yaml')).write_text(json.dumps({'version':1,'name':'TiltTrainer '+name,'author':'TiltTrainer','steps':steps},indent=2)+'\n')
    return timeout
timeouts={}
timeouts['S1']=save('S1',[delay(120000),serial('STATS'),delay(1000)],123000)
s2=[delay(500),*press(),delay(1500)]
for minute in range(60):
    s2 += [serial('SAVE'),delay(250),serial('LAST'),delay(250),serial('CHECK'),delay(59500)]
s2 += [serial('STATS'),delay(1500)]
timeouts['S2']=save('S2',s2,3606000)
rng=random.Random(3303)
s3=[delay(500),*press(),delay(1500),serial('WORK 20000'),delay(200)]
for event in range(30):
    s3 += [delay(rng.randint(1,19)),serial('SAVE\nDUMP\n'+'LAST\n'*40),*press(110),delay(2000)]
s3 += [serial('\nWORK 0'),delay(500),serial('STATS'),delay(2000)]
timeouts['S3']=save('S3',s3,75000)
fault=[delay(500),*press(),delay(1500),serial('FAULT'),delay(1500),serial('STATS'),delay(1000)]
timeouts['fault']=save('fault',fault,6000)
sweep=[delay(500),*press(),delay(1500)]
for cost in [0,1000,5000,10000,20000,30000,50000]:
    sweep += [serial('WORK '+str(cost)),delay(60000),serial('\nWORK 0'),delay(500),serial('STATS'),delay(1500)]
timeouts['sweep']=save('sweep',sweep,440000)
startup=[delay(500),serial('LAST\nCHECK\nSAVE'),delay(1000),serial('RESET'),delay(500),serial('LAST\nCHECK\nSTATS'),delay(1500)]
timeouts['startup']=save('startup',startup,6000)
(destination/'timeouts.json').write_text(json.dumps(timeouts,indent=2)+'\n')
print('Prepared '+', '.join(timeouts)+'. None executed by this generator.')
