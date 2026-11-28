#include "profile.h"
void tt_stat_add(tt_stat *s,uint32_t value)
{
  if(!s->count || value<s->min) s->min=value;
  if(!s->count || value>s->max) s->max=value;
  ++s->count; s->sum+=value;
}
bool tt_task_due(tt_task *s,uint32_t now)
{
  uint32_t dt=now-s->release;
  if(dt<s->period) return false;
  uint32_t slots=dt/s->period;
  s->skipped+=slots-1U; s->release+=slots*s->period;
  if(s->started) {
    int32_t jitter=(int32_t)(now-s->previous)-(int32_t)s->period;
    if(!s->intervals || jitter<s->jitter_min) s->jitter_min=jitter;
    if(!s->intervals || jitter>s->jitter_max) s->jitter_max=jitter;
    ++s->intervals;
    uint32_t absolute=(uint32_t)(jitter<0?-jitter:jitter);
    unsigned bin=absolute<100?0:absolute<1000?1:absolute<5000?2:absolute<20000?3:4;
    ++s->histogram[bin];
  } else { s->jitter_min=0; s->jitter_max=0; }
  s->started=true; s->previous=now;
  return true;
}
void tt_task_done(tt_task *s,uint32_t started,uint32_t ended)
{
  tt_stat_add(&s->duration,ended-started);
  if((uint32_t)(ended-s->release)>s->deadline) ++s->late;
}
