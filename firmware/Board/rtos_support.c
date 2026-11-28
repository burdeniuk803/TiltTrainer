#include "main.h"
#include "rtos_support.h"
#include "wire.h"
#if TT_RTOS
#include "FreeRTOS.h"
#include "task.h"
#endif
volatile unsigned tt_os_running;
static void *identities[6];
void tt_trace_init(void)
{
  GPIO_InitTypeDef pin={.Pin=GPIO_PIN_1|GPIO_PIN_3|GPIO_PIN_4|GPIO_PIN_5|GPIO_PIN_6|GPIO_PIN_7,.Mode=GPIO_MODE_OUTPUT_PP,.Pull=GPIO_NOPULL,.Speed=GPIO_SPEED_FREQ_HIGH};
  HAL_GPIO_Init(GPIOB,&pin);
  pin.Pin=GPIO_PIN_8|GPIO_PIN_9|GPIO_PIN_10; HAL_GPIO_Init(GPIOA,&pin);
}
void tt_trace_code(unsigned code)
{
  unsigned bits=(code&7U)<<3;
  GPIOB->BSRR=bits|((0x38U^bits)<<16);
}
void tt_task_identity(unsigned code,void *handle) { if(code<6) identities[code]=handle; }
void tt_trace_switch(void *task)
{
  unsigned code=0;
  for(unsigned i=1;i<6;++i) if(identities[i]==task) { code=i; break; }
  tt_trace_code(code);
}
uint32_t tt_runtime_counter(void) { return HAL_GetTick(); }
void tt_tick_enter(void) { GPIOB->BSRR=GPIO_PIN_6; }
void tt_tick_leave(void) { GPIOB->BSRR=(uint32_t)GPIO_PIN_6<<16; }
void tt_fatal(const char *reason)
{
  __disable_irq();
  const char *prefix="FATAL ";
  while(*prefix) { while(!(USART2->ISR&USART_ISR_TXE_TXFNF)) {} USART2->TDR=(uint8_t)*prefix++; }
  while(*reason) { while(!(USART2->ISR&USART_ISR_TXE_TXFNF)) {} USART2->TDR=(uint8_t)*reason++; }
  while(!(USART2->ISR&USART_ISR_TXE_TXFNF)) {} USART2->TDR='\n';
  for(;;) {}
}
void tt_assert_failed(unsigned line) {
  char reason[48];
  tt_wire_print(reason,sizeof reason,"kernel line=%u caller=0x%08X",line,
                (unsigned)(uintptr_t)__builtin_return_address(0));
  tt_fatal(reason);
}
#if TT_RTOS
void vApplicationMallocFailedHook(void) { tt_fatal("heap"); }
void vApplicationStackOverflowHook(TaskHandle_t task,char *name) { (void)task; (void)name; tt_fatal("stack"); }
#endif
