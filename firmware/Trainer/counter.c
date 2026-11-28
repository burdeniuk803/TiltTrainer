#include "counter.h"
uint32_t tt_counter_read(tt_counter *clock,uint16_t raw)
{
  uint16_t gap=(uint16_t)(raw-clock->previous);
  clock->previous=raw;
  if(gap>clock->max_gap) clock->max_gap=gap;
  if(gap>=60000U) ++clock->long_gaps;
  clock->elapsed+=gap;
  return clock->elapsed;
}
