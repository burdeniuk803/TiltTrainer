#include "main.h"
#include "runtime.h"
#include "rtos_support.h"
#include "measure.h"
#include "wire.h"
#include "build_id.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"
#include <stdarg.h>
extern UART_HandleTypeDef huart2;
static TaskHandle_t high_handle,medium_handle,low_handle;
static SemaphoreHandle_t resource,finished;
static volatile unsigned trials,low_progress;
static uint32_t waits[30],sent_at;
#if TT_DIAG==6 || TT_DIAG==7
/* Keep intentional underflow inside an allocated diagnostic backing buffer. */
static StackType_t pressure_storage[256+64];
static StaticTask_t pressure_control;
void vApplicationGetIdleTaskMemory(StaticTask_t **control,StackType_t **stack,uint32_t *words)
{
  static StaticTask_t idle_control;
  static StackType_t idle_stack[configMINIMAL_STACK_SIZE];
  *control=&idle_control; *stack=idle_stack; *words=configMINIMAL_STACK_SIZE;
}
#endif
void tt_diagnostic_tick(void)
{
  static unsigned ticks;
  if(TT_DIAG!=10 || !high_handle || trials>=30) return;
  if(++ticks<TT_TICK_HZ/10U) return;
  ticks=0; sent_at=HAL_GetTick(); GPIOA->BSRR=GPIO_PIN_8;
  BaseType_t woken=pdFALSE; vTaskNotifyGiveFromISR(high_handle,&woken); portYIELD_FROM_ISR(woken);
}
static void output(const char *format,...)
{
  char text[240]; va_list args; va_start(args,format);
  int n=tt_wire_format(text,sizeof text,format,args); va_end(args);
  if(n>0 && (unsigned)n<sizeof text) HAL_UART_Transmit(&huart2,(uint8_t *)text,(uint16_t)n,1000);
}
static void busy(unsigned ms)
{
  uint32_t started=HAL_GetTick();
  while(HAL_GetTick()-started<ms) { __asm volatile("nop"); }
}
void tt_uart_rx_irq(void) { if(USART2->ISR&USART_ISR_RXNE_RXFNE) (void)USART2->RDR; }
void tt_base_irq(void) { EXTI->FPR1=1; EXTI->RPR1=1; }
static void memory(void)
{
  TaskStatus_t status[6]; uint32_t total;
  UBaseType_t n=uxTaskGetSystemState(status,6,&total);
  for(UBaseType_t i=0;i<n;++i) output("TASK name=%s runtime_ms=%lu total_ms=%lu free_min_words=%u\r\n",status[i].pcTaskName,(unsigned long)status[i].ulRunTimeCounter,(unsigned long)total,(unsigned)status[i].usStackHighWaterMark);
  output("HEAP total=%u free=%u min_ever_free=%u msp_used=%u\r\n",(unsigned)configTOTAL_HEAP_SIZE,(unsigned)xPortGetFreeHeapSize(),(unsigned)xPortGetMinimumEverFreeHeapSize(),tt_stack_used());
}
static void high(void *arg)
{
  (void)arg;
  for(;;) {
    ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
    uint32_t start=HAL_GetTick();
    GPIOA->BSRR=GPIO_PIN_9;
    xSemaphoreTake(resource,portMAX_DELAY);
    GPIOB->BSRR=GPIO_PIN_1;
    unsigned i=trials; if(i<30) waits[i]=HAL_GetTick()-start;
    xSemaphoreGive(resource); GPIOB->BSRR=(uint32_t)GPIO_PIN_1<<16;
    GPIOA->BSRR=(uint32_t)GPIO_PIN_9<<16;
    xSemaphoreGive(finished);
  }
}
static void medium(void *arg)
{
  (void)arg;
  for(;;) { ulTaskNotifyTake(pdTRUE,portMAX_DELAY); GPIOB->BSRR=GPIO_PIN_7; busy(200); GPIOB->BSRR=(uint32_t)GPIO_PIN_7<<16; }
}
static void inversion(void *arg)
{
  (void)arg;
  vTaskDelay(pdMS_TO_TICKS(100));
  for(trials=0;trials<30;++trials) {
    xSemaphoreTake(resource,portMAX_DELAY);
    GPIOA->BSRR=GPIO_PIN_8; xTaskNotifyGive(high_handle);
    xTaskNotifyGive(medium_handle); busy(80);
    xSemaphoreGive(resource); GPIOA->BSRR=(uint32_t)GPIO_PIN_8<<16;
    xSemaphoreTake(finished,portMAX_DELAY);
    output("INVERSION n=%u kind=%s wait_ms=%lu\r\n",trials,TT_DIAG==1?"mutex":"binary",(unsigned long)waits[trials]);
    vTaskDelay(pdMS_TO_TICKS(250));
  }
  memory(); output("DIAG done=1 n=30 mode=%u\r\n",TT_DIAG);
  vTaskSuspend(NULL);
}
static void low(void *arg)
{
  (void)arg;
  for(;;) { ++low_progress; GPIOB->BSRR=GPIO_PIN_1; GPIOB->BSRR=(uint32_t)GPIO_PIN_1<<16; vTaskDelay(pdMS_TO_TICKS(1)>0?pdMS_TO_TICKS(1):1); }
}
static void starvation(void *arg)
{
  (void)arg;
  vTaskDelay(pdMS_TO_TICKS(100));
  for(unsigned i=0;i<30;++i) {
    unsigned before=low_progress;
    GPIOA->BSRR=GPIO_PIN_8; busy(200); GPIOA->BSRR=(uint32_t)GPIO_PIN_8<<16;
    unsigned during=low_progress-before;
    memory();
    vTaskDelay(pdMS_TO_TICKS(100));
    output("STARVE n=%u low_during=%u low_recovery=%u\r\n",i,during,low_progress-before);
  }
  output("DIAG done=1 n=30 mode=%u\r\n",TT_DIAG); vTaskSuspend(NULL);
}
static void queue_test(void *arg)
{
  (void)arg; QueueHandle_t q=xQueueCreate(4,sizeof(unsigned)); configASSERT(q);
  for(unsigned n=0;n<30;++n) {
    unsigned kept=0,lost=0,v=0;
    for(unsigned i=0;i<100;++i) { if(xQueueSend(q,&i,0)==pdTRUE) ++kept; else ++lost; }
    uint32_t start=HAL_GetTick(); BaseType_t timeout=xQueueSend(q,&v,pdMS_TO_TICKS(20));
    unsigned elapsed=HAL_GetTick()-start,drained=0;
    while(xQueueReceive(q,&v,0)==pdTRUE) ++drained;
    output("QUEUE n=%u sent=100 kept=%u lost=%u timeout=%u elapsed_ms=%u drained=%u\r\n",n,kept,lost,timeout==pdFALSE,elapsed,drained);
    vTaskDelay(pdMS_TO_TICKS(100));
  }
  memory(); output("DIAG done=1 n=30 mode=%u\r\n",TT_DIAG); vTaskSuspend(NULL);
}
__attribute__((noinline)) static unsigned stack_use(unsigned depth)
{
  volatile uint8_t bytes[160];
  for(unsigned i=0;i<sizeof bytes;++i) bytes[i]=(uint8_t)(i+depth);
  if(depth) return stack_use(depth-1)+bytes[depth];
  vTaskDelay(1); return bytes[0];
}
static void stack_test(void *arg)
{
  (void)arg;
  /* Keep formatted logging outside the intentionally tiny pressure-test stack. */
  if(TT_DIAG==5) output("STACK begin mode=%u allocated_words=256 check=%u\r\n",TT_DIAG,TT_STACK_CHECK);
  volatile unsigned result=stack_use(1); (void)result;
#if TT_DIAG==6 || TT_DIAG==7
  unsigned changed=0;
  for(unsigned i=0;i<256;++i) if(pressure_storage[i]!=0xDADADADAU) ++changed;
  output("STACK guard_changed_words=%u allocated_words=64 check=%u\r\n",changed,TT_STACK_CHECK);
#endif
  memory(); output("DIAG done=1 mode=%u\r\n",TT_DIAG); vTaskSuspend(NULL);
}
static void notify_high(void *arg)
{
  (void)arg;
  for(;;) {
    ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
    GPIOA->BSRR=GPIO_PIN_9;
    uint32_t end=HAL_GetTick();
    GPIOA->BSRR=(uint32_t)GPIO_PIN_8<<16;
    if(trials<30) waits[trials]=end-sent_at;
    GPIOA->BSRR=(uint32_t)GPIO_PIN_9<<16;
    xSemaphoreGive(finished);
  }
}
static void notifications(void *arg)
{
  (void)arg;
  for(trials=0;trials<30;++trials) {
    if(TT_DIAG!=10) {
      vTaskDelay(pdMS_TO_TICKS(100)); sent_at=HAL_GetTick();
      GPIOA->BSRR=GPIO_PIN_8; xTaskNotifyGive(high_handle);
    }
    xSemaphoreTake(finished,portMAX_DELAY);
    output("NOTIFY n=%u elapsed_ms=%lu\r\n",trials,(unsigned long)waits[trials]);
  }
  memory(); output("DIAG done=1 n=30 mode=%u\r\n",TT_DIAG); vTaskSuspend(NULL);
}
void tt_board_start(void)
{
  tt_trace_init(); output("BOOT product=TiltTrainer lab=4 diagnostic=%u build=%s tick_hz=%u\r\n",TT_DIAG,TT_BUILD_ID,TT_TICK_HZ);
}
void tt_board_poll(void)
{
  if(TT_DIAG==1 || TT_DIAG==2) {
    resource=TT_DIAG==1?xSemaphoreCreateMutex():xSemaphoreCreateBinary();
    if(TT_DIAG==2) xSemaphoreGive(resource);
    finished=xSemaphoreCreateBinary(); configASSERT(resource && finished);
    configASSERT(xTaskCreate(high,"high",192,NULL,4,&high_handle)==pdPASS); tt_task_identity(1,high_handle);
    configASSERT(xTaskCreate(medium,"medium",128,NULL,3,&medium_handle)==pdPASS); tt_task_identity(2,medium_handle);
    configASSERT(xTaskCreate(inversion,"low",320,NULL,2,&low_handle)==pdPASS); tt_task_identity(3,low_handle);
  } else if(TT_DIAG==3) {
    configASSERT(xTaskCreate(low,"low",128,NULL,1,&low_handle)==pdPASS); tt_task_identity(1,low_handle);
    configASSERT(xTaskCreate(starvation,"high",384,NULL,4,&high_handle)==pdPASS); tt_task_identity(2,high_handle);
  } else if(TT_DIAG==4) configASSERT(xTaskCreate(queue_test,"queue",384,NULL,2,NULL)==pdPASS);
  else if(TT_DIAG>=5 && TT_DIAG<=7) {
#if TT_DIAG==6 || TT_DIAG==7
    for(unsigned i=0;i<256;++i) pressure_storage[i]=0xDADADADAU;
    configASSERT(xTaskCreateStatic(stack_test,"stack",64,NULL,2,&pressure_storage[256],&pressure_control));
#else
    configASSERT(xTaskCreate(stack_test,"stack",256,NULL,2,NULL)==pdPASS);
#endif
  }
  else if(TT_DIAG==8) configASSERT(xTaskCreate(low,"heap",256,NULL,1,NULL)==pdPASS);
  else {
    finished=xSemaphoreCreateBinary(); configASSERT(finished);
    configASSERT(xTaskCreate(notify_high,"high",128,NULL,4,&high_handle)==pdPASS); tt_task_identity(1,high_handle);
    configASSERT(xTaskCreate(notifications,"low",320,NULL,1,&low_handle)==pdPASS); tt_task_identity(2,low_handle);
  }
  tt_os_running=1; vTaskStartScheduler(); tt_fatal("scheduler");
}
