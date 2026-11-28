#include "session.h"
#include "profile.h"
#include "trainer.h"
#include "wire.h"
#include "receiver.h"
#include "counter.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static unsigned char media[4096],saved[4096];
static int allowance=-1,torn_bytes=-1;
static void read_media(void *p,unsigned a,uint8_t *d,unsigned n)
{ (void)p; assert(a+n<=sizeof media); memcpy(d,media+a,n); }
static bool erase_media(void *p,unsigned page)
{ (void)p; assert(page<2); memset(media+page*2048,255,2048); return true; }
static bool program_media(void *p,unsigned a,const uint8_t *d)
{
  (void)p; assert(a%8==0 && a+8<=sizeof media);
  if(allowance==0) {
    for(int i=0;i<torn_bytes;++i) media[a+(unsigned)i]&=d[i];
    return false;
  }
  if(allowance>0) --allowance;
  for(unsigned i=0;i<8;++i) { assert(media[a+i]==255); media[a+i]&=d[i]; }
  return true;
}
static const tt_storage storage={0,read_media,erase_media,program_media};
static tt_session entry={.base_mg={-300,200,933},.adc=2047,.peak_ddeg=610,.departures=7,.calibrations=3};
static void save(tt_journal *j)
{ assert(tt_journal_save(j,&entry)); while(j->busy) tt_journal_step(j); assert(!j->failed); }
static void test_record(void)
{
  uint8_t bytes[40],copy[40]; tt_session out;
  entry.sequence=0xfff00000U; entry.time_ms=4000000000U; tt_encode(&entry,bytes);
  assert(tt_decode(bytes,&out)); assert(out.base_mg[0]==-300 && out.peak_ddeg==610);
  tt_session unknown=entry; unknown.adc=65535U; tt_encode(&unknown,copy);
  assert(tt_decode(copy,&out) && out.adc==65535U);
  unknown.adc=4096; tt_encode(&unknown,copy); assert(!tt_decode(copy,&out));
  assert(tt_crc32((const uint8_t *)"123456789",9)==0xcbf43926U);
  for(unsigned bit=0;bit<320;++bit) {
    memcpy(copy,bytes,40); copy[bit/8]^=(uint8_t)(1U<<(bit%8)); assert(!tt_decode(copy,&out));
  }
  puts("PASS record: canonical encoding, signed base, CRC32 known vector, all 320 single-bit corruptions rejected");
}
static void test_wire(void)
{
  char out[256],reference[256];
  for(unsigned n=0;n<65536;n+=7) {
    int a=tt_wire_print(out,sizeof out,"adc=%u signed=%d hex=%02X long=%lu text=%s",n,-(int)n,n,(unsigned long)n,"TiltTrainer");
    int b=snprintf(reference,sizeof reference,"adc=%u signed=%d hex=%02X long=%lu text=%s",n,-(int)n,n,(unsigned long)n,"TiltTrainer");
    assert(a==b && !strcmp(out,reference));
  }
  char small[5]; assert(tt_wire_print(small,sizeof small,"%s","abcdef")==6 && !strcmp(small,"abcd"));
  assert(tt_wire_print(out,sizeof out,"%ld",(long)INT32_MIN)==11 && !strcmp(out,"-2147483648"));
  puts("PASS wire protocol: 9363 combinations match libc, INT32_MIN, bounded truncation; no float formatting");
}
static void test_receiver(void)
{
  tt_receiver r={0}; uint8_t byte; uint32_t stamp;
  for(unsigned i=0;i<1000;++i) tt_receive_byte(&r,(uint8_t)i,i*87U);
  assert(r.dropped==873);
  for(unsigned i=0;i<127;++i) {
    assert(tt_take_byte(&r,&byte,&stamp)); assert(byte==(uint8_t)i && stamp==i*87U);
  }
  assert(!tt_take_byte(&r,&byte,&stamp));
  for(unsigned i=0;i<10000;++i) {
    assert(tt_receive_byte(&r,(uint8_t)i,UINT32_MAX-i));
    assert(tt_take_byte(&r,&byte,&stamp)); assert(byte==(uint8_t)i && stamp==UINT32_MAX-i);
  }
  puts("PASS RX MODEL: capacity127, 1000-byte stopped-consumer burst drops873, 10000 wrap/FIFO timestamp checks");
}
static void test_cut(void)
{
  memset(media,255,sizeof media); tt_journal j; tt_journal_open(&j,storage); save(&j);
  assert(j.latest.sequence==1); memcpy(saved,media,sizeof media);
  unsigned cuts=0;
  for(int words=0;words<5;++words) for(int bytes=0;bytes<8;++bytes) {
    memcpy(media,saved,sizeof media); tt_journal_open(&j,storage);
    allowance=words; torn_bytes=bytes; assert(tt_journal_save(&j,&entry));
    while(j.busy) tt_journal_step(&j);
    assert(j.failed); tt_journal_open(&j,storage);
    assert(j.found && (j.latest.sequence==1 || j.latest.sequence==2)); ++cuts;
    uint32_t recovered=j.latest.sequence;
    allowance=-1; torn_bytes=-1; save(&j); assert(j.latest.sequence==recovered+1);
  }
  allowance=-1; torn_bytes=-1; memcpy(media,saved,sizeof media); tt_journal_open(&j,storage);
  save(&j); tt_journal_open(&j,storage); assert(j.latest.sequence==2);
  assert(tt_journal_save(&j,&entry)); assert(!tt_journal_save(&j,&entry));
  puts("PASS power-cut MODEL: 40 torn-write boundaries retain previous or fully committed new summary; retry skips torn slots; busy rejection");
  (void)cuts;
}
static void test_rotation(void)
{
  memset(media,255,sizeof media); allowance=-1; tt_journal j; tt_journal_open(&j,storage);
  for(unsigned n=1;n<=153;++n) { save(&j); assert(j.latest.sequence==n); }
  assert(j.latest_slot==50); memcpy(saved,media,sizeof media);
  for(unsigned erased=0;erased<=2048;erased+=64) {
    memcpy(media,saved,sizeof media); memset(media+2048,255,erased);
    tt_journal_open(&j,storage); assert(j.latest.sequence==153);
  }
  memcpy(media,saved,sizeof media); tt_journal_open(&j,storage);
  assert(tt_journal_save(&j,&entry)); tt_journal_step(&j); /* erase only */
  tt_journal_open(&j,storage); assert(j.latest.sequence==153); save(&j);
  assert(j.latest.sequence==154);
  puts("PASS rollover MODEL: 153 commits across pages, 33 partial erase cuts plus cut before first program retain seq153");
}
static void test_wrap(void)
{
  memset(media,255,sizeof media); uint8_t raw[40];
  entry.sequence=UINT32_MAX; tt_encode(&entry,raw); memcpy(media,raw,40);
  tt_journal j; tt_journal_open(&j,storage); save(&j); assert(j.latest.sequence==0);
  tt_journal_open(&j,storage); assert(j.latest.sequence==0);
  tt_task task={.period=20000,.deadline=20000,.release=UINT32_MAX-10000};
  uint32_t first=task.release+20001; assert(tt_task_due(&task,first)); tt_task_done(&task,first,first+50);
  assert(!tt_task_due(&task,first+10));
  uint32_t second=first+65000; assert(tt_task_due(&task,second)); tt_task_done(&task,second,second+1000);
  assert(task.skipped==2 && task.jitter_min==45000 && task.jitter_max==45000);
  assert(task.duration.count==2 && task.duration.sum==1050 && task.duration.max==1000);
  puts("PASS modulo sequence and 32-bit microsecond rollover, phase retention, skip count and signed jitter");
}
static void test_hour_model(void)
{
  tt_task t={.period=20000,.deadline=20000,.release=UINT32_MAX-500000U};
  tt_trainer trainer; tt_trainer_init(&trainer); tt_trainer_adc(&trainer,true,2048);
  tt_sample upright={.acceleration={0,0,1}}; unsigned polls=0;
  uint32_t origin=t.release;
  tt_request_base(&trainer,0);
  for(uint32_t tick=1;tick<=3600000U;++tick) {
    uint32_t us=origin+tick*1000U;
    tt_trainer_tick(&trainer,tick);
    if(tt_task_due(&t,us)) {
      tt_trainer_sample(&trainer,&upright,TT_IO_OK,tick); tt_task_done(&t,us,us+100); ++polls;
    }
  }
  assert(polls==180000 && !t.skipped && !t.late && trainer.valid && trainer.mode==TT_TRAINING);
  puts("PASS accelerated HOST model 3600s: 180000 periodic releases, timer wrap, stable calibration/training; NOT an MCU/Wokwi hour run");
}
static void test_counter(void)
{
  tt_counter c={0}; uint32_t real=0;
  for(unsigned i=0;i<3600000U;++i) {
    real+=1000U;
    assert(tt_counter_read(&c,(uint16_t)real)==real);
  }
  assert(c.max_gap==1000U && !c.long_gaps);
  c=(tt_counter){.previous=65530U,.elapsed=UINT32_MAX-2U};
  assert(tt_counter_read(&c,5U)==8U); /* 16-bit and 32-bit wrap together. */
  c=(tt_counter){0};
  assert(tt_counter_read(&c,40000U)==40000U && !c.long_gaps);
  assert(tt_counter_read(&c,(uint16_t)99999U)==99999U && !c.long_gaps);
  assert(tt_counter_read(&c,(uint16_t)159999U)==159999U && c.long_gaps==1);
  assert(tt_counter_read(&c,(uint16_t)225534U)==225534U && c.long_gaps==2);
  c=(tt_counter){0};
  assert(tt_counter_read(&c,0)==0 && !c.long_gaps); /* 65536 us aliases zero. */
  puts("PASS CNT polling MODEL: 3600s, 16/32-bit wrap, 40ms stall, 60000us guard; >=65536us alias is an explicit undetectable limit");
}
int main(void)
{ test_counter(); test_receiver(); test_wire(); test_record(); test_cut(); test_rotation(); test_wrap(); test_hour_model(); puts("PASS all TiltTrainer Lab3 portable tests"); }
