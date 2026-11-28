#ifndef TT_MEASURE_H
#define TT_MEASURE_H
#include <stdint.h>
void tt_measure_init(void);
uint32_t tt_now_us(void);
uint32_t tt_millis(void);
void tt_stack_paint(void);
unsigned tt_stack_used(void);
unsigned tt_heap_peak(void);
uint32_t tt_active_begin(void);
uint32_t tt_active_end(uint32_t start);
void tt_irq_enter(void);
void tt_irq_leave(void);
uint32_t tt_background_irq_us(void);
#endif
