#ifndef TT_COUNTER_H
#define TT_COUNTER_H
#include <stdint.h>
/* Valid only when every actual interval between reads is below 60000 us.
 * An interval >=65536 us can alias and cannot be detected from CNT alone. */
typedef struct {
  uint32_t elapsed, long_gaps;
  uint16_t previous, max_gap;
} tt_counter;
uint32_t tt_counter_read(tt_counter *clock,uint16_t raw);
#endif
