#ifndef TT_PROFILE_H
#define TT_PROFILE_H
#include <stdbool.h>
#include <stdint.h>
typedef struct { uint32_t count,min,max; uint64_t sum; } tt_stat;
typedef struct {
  uint32_t period,release,previous,deadline,skipped,late,intervals;
  int32_t jitter_min,jitter_max;
  uint32_t histogram[5];
  bool started;
  tt_stat duration;
} tt_task;
void tt_stat_add(tt_stat *s,uint32_t value);
bool tt_task_due(tt_task *s,uint32_t now);
void tt_task_done(tt_task *s,uint32_t started,uint32_t ended);
#endif
