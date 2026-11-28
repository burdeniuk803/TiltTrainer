#include "measure.h"
#include "main.h"
/* SysTick is a coarse scheduler clock, not a WCET or CPU-load clock.
 * Ticks masked by disabled interrupts cannot be recovered. */
void tt_measure_init(void) { }
uint32_t tt_now_us(void) { return HAL_GetTick() * 1000U; }
uint32_t tt_millis(void) { return HAL_GetTick(); }
uint32_t tt_active_begin(void) { return tt_now_us(); }
uint32_t tt_active_end(uint32_t start) { return tt_now_us() - start; }
/* No shared IRQ accounting: nesting cannot corrupt the scheduler clock. */
void tt_irq_enter(void) {
#if !TT_DIAG
  GPIOB->BSRR=GPIO_PIN_7;
#endif
}
void tt_irq_leave(void) {
#if !TT_DIAG
  GPIOB->BSRR=(uint32_t)GPIO_PIN_7<<16;
#endif
}
uint32_t tt_background_irq_us(void) { return 0; }
extern uint8_t _estack;
#define TT_STACK_BYTES 1024U
#define TT_PAINT 0xe7a54d39U
void tt_stack_paint(void)
{
  uint32_t *p=(uint32_t *)((uintptr_t)&_estack-TT_STACK_BYTES);
  uint32_t *safe=(uint32_t *)__get_MSP()-32;
  while(p<safe) *p++=TT_PAINT;
}
unsigned tt_stack_used(void)
{
  uint32_t *p=(uint32_t *)((uintptr_t)&_estack-TT_STACK_BYTES);
  while((uintptr_t)p<(uintptr_t)&_estack && *p==TT_PAINT) ++p;
  return (unsigned)((uintptr_t)&_estack-(uintptr_t)p);
}
