#include "session.h"
#include <string.h>
static void put(uint8_t *p,uint32_t v,unsigned n)
{ for(unsigned i=0;i<n;++i) p[i]=(uint8_t)(v>>(8U*i)); }
static uint32_t get(const uint8_t *p,unsigned n)
{ uint32_t v=0; for(unsigned i=0;i<n;++i) v|=(uint32_t)p[i]<<(8U*i); return v; }
uint32_t tt_crc32(const uint8_t *data,unsigned length)
{
  uint32_t crc=0xffffffffU;
  for(unsigned i=0;i<length;++i) {
    crc^=data[i];
    for(unsigned b=0;b<8;++b) crc=(crc>>1)^((0U-(crc&1U))&0xedb88320U);
  }
  return ~crc;
}
void tt_encode(const tt_session *s,uint8_t out[TT_RECORD_BYTES])
{
  memset(out,0,TT_RECORD_BYTES);
  put(out,s->sequence,4); put(out+4,s->time_ms,4);
  for(unsigned i=0;i<3;++i) put(out+8+2*i,(uint16_t)s->base_mg[i],2);
  put(out+14,s->adc,2); put(out+16,s->peak_ddeg,2);
  put(out+18,s->departures,2); put(out+20,s->calibrations,2); put(out+22,s->invalid,2);
  put(out+24,tt_crc32(out,24),4); put(out+28,0x00030001U,4);
  /* Last doubleword is the commit marker, programmed only after payload. */
  put(out+32,0x54494c54U,4); put(out+36,~s->sequence,4);
}
bool tt_decode(const uint8_t in[TT_RECORD_BYTES],tt_session *s)
{
  if(get(in+32,4)!=0x54494c54U || get(in+28,4)!=0x00030001U ||
     get(in+36,4)!=~get(in,4) || get(in+24,4)!=tt_crc32(in,24)) return false;
  *s=(tt_session){.sequence=get(in,4),.time_ms=get(in+4,4)};
  for(unsigned i=0;i<3;++i) s->base_mg[i]=(int16_t)get(in+8+2*i,2);
  s->adc=(uint16_t)get(in+14,2); s->peak_ddeg=(uint16_t)get(in+16,2);
  s->departures=(uint16_t)get(in+18,2); s->calibrations=(uint16_t)get(in+20,2);
  s->invalid=(uint16_t)get(in+22,2);
  return (s->adc<=4095 || s->adc==65535U) && s->peak_ddeg<=1800;
}
static unsigned address(unsigned slot)
{ return slot/TT_JOURNAL_SLOTS*TT_JOURNAL_PAGE+slot%TT_JOURNAL_SLOTS*TT_RECORD_BYTES; }
static bool blank(const uint8_t *p)
{ for(unsigned i=0;i<TT_RECORD_BYTES;++i) if(p[i]!=255) return false; return true; }
void tt_journal_open(tt_journal *j,tt_storage storage)
{
  *j=(tt_journal){.storage=storage};
  for(unsigned slot=0;slot<2*TT_JOURNAL_SLOTS;++slot) {
    uint8_t data[TT_RECORD_BYTES]; tt_session s;
    storage.read(storage.context,address(slot),data,sizeof data);
    if(tt_decode(data,&s)) {
      ++j->valid;
      if(!j->found || (int32_t)(s.sequence-j->latest.sequence)>0) {
        j->latest=s; j->latest_slot=slot; j->found=true;
      }
    } else if(!blank(data)) ++j->damaged;
  }
}
bool tt_journal_save(tt_journal *j,const tt_session *session)
{
  if(j->busy) return false;
  unsigned page=j->found?j->latest_slot/TT_JOURNAL_SLOTS:0;
  unsigned first=j->found?j->latest_slot%TT_JOURNAL_SLOTS+1:0;
  j->erase_first=false;
  for(unsigned i=first;;++i) {
    if(i==TT_JOURNAL_SLOTS) {
      page=1U-page; j->destination=page*TT_JOURNAL_SLOTS; j->erase_first=true; break;
    }
    uint8_t data[TT_RECORD_BYTES];
    unsigned slot=page*TT_JOURNAL_SLOTS+i;
    j->storage.read(j->storage.context,address(slot),data,sizeof data);
    if(blank(data)) { j->destination=slot; break; }
  }
  tt_session copy=*session; copy.sequence=j->found?j->latest.sequence+1U:1U;
  tt_encode(&copy,j->pending); j->busy=true; j->failed=false; j->word=0;
  return true;
}
void tt_journal_step(tt_journal *j)
{
  if(!j->busy) return;
  if(j->erase_first) {
    j->failed=!j->storage.erase(j->storage.context,j->destination/TT_JOURNAL_SLOTS);
    j->erase_first=false;
  } else {
    j->failed=!j->storage.program(j->storage.context,address(j->destination)+j->word*8U,j->pending+j->word*8U);
    if(!j->failed && ++j->word==TT_RECORD_BYTES/8) {
      uint8_t check[TT_RECORD_BYTES]; tt_session s;
      j->storage.read(j->storage.context,address(j->destination),check,sizeof check);
      j->failed=!tt_decode(check,&s) || memcmp(check,j->pending,sizeof check)!=0;
      if(!j->failed) { j->latest=s; j->latest_slot=j->destination; j->found=true; }
      j->busy=false;
    }
  }
  if(j->failed) j->busy=false;
}
