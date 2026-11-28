#ifndef TT_FREERTOS_CONFIG_H
#define TT_FREERTOS_CONFIG_H
#include <stdint.h>
extern uint32_t SystemCoreClock;
void tt_assert_failed(unsigned line);
void tt_trace_switch(void *task);
void tt_tick_enter(void);
void tt_tick_leave(void);
uint32_t tt_runtime_counter(void);
#ifndef TT_TICK_HZ
#define TT_TICK_HZ 1000
#endif
#ifndef TT_OS_HEAP
#define TT_OS_HEAP 5504
#endif
#ifndef TT_STACK_CHECK
#define TT_STACK_CHECK 2
#endif
#define configENABLE_MPU 0
#define configUSE_PREEMPTION 1
#define configUSE_TIME_SLICING 1
#define configCPU_CLOCK_HZ SystemCoreClock
#define configTICK_RATE_HZ TT_TICK_HZ
#define configTICK_TYPE_WIDTH_IN_BITS TICK_TYPE_WIDTH_32_BITS
#define configMAX_PRIORITIES 6
#define configMINIMAL_STACK_SIZE 96
#define configMAX_TASK_NAME_LEN 12
#define configTOTAL_HEAP_SIZE TT_OS_HEAP
#if TT_DIAG
#if TT_DIAG==6 || TT_DIAG==7
#define configSUPPORT_STATIC_ALLOCATION 1
#else
#define configSUPPORT_STATIC_ALLOCATION 0
#endif
#define configSUPPORT_DYNAMIC_ALLOCATION 1
#else
#define configSUPPORT_STATIC_ALLOCATION 1
#define configSUPPORT_DYNAMIC_ALLOCATION 0
#endif
#if TT_QP && !TT_PORT_PROBE
void tt_queue_receive(void const *queue,unsigned waiting);
#define traceQUEUE_RECEIVE(q) tt_queue_receive((q),(q)->uxMessagesWaiting)
#endif
#define configUSE_MUTEXES (!TT_QP)
#define configUSE_RECURSIVE_MUTEXES 0
#define configUSE_COUNTING_SEMAPHORES 0
#define configUSE_TASK_NOTIFICATIONS 1
#define configUSE_TIMERS 0
#define configUSE_IDLE_HOOK 0
#define configUSE_TICK_HOOK TT_QP
#define configUSE_TICKLESS_IDLE 0
#define configUSE_MALLOC_FAILED_HOOK 1
#define configCHECK_FOR_STACK_OVERFLOW TT_STACK_CHECK
#define configUSE_TRACE_FACILITY 1
#define configGENERATE_RUN_TIME_STATS 1
#define configUSE_STATS_FORMATTING_FUNCTIONS 0
#define portCONFIGURE_TIMER_FOR_RUN_TIME_STATS() ((void)0)
#define portGET_RUN_TIME_COUNTER_VALUE() tt_runtime_counter()
#define traceTASK_SWITCHED_IN() tt_trace_switch((void *)pxCurrentTCB)
#define traceENTER_xTaskIncrementTick() tt_tick_enter()
#define traceRETURN_xTaskIncrementTick(value) tt_tick_leave()
#define configASSERT(x) do { if (!(x)) tt_assert_failed(__LINE__); } while(0)
#define INCLUDE_vTaskDelay 1
#define INCLUDE_xTaskDelayUntil 1
#define INCLUDE_vTaskSuspend 1
#define INCLUDE_xTaskGetSchedulerState 1
#define INCLUDE_uxTaskGetStackHighWaterMark 1
#define INCLUDE_xTaskGetCurrentTaskHandle 1
#define INCLUDE_vTaskPrioritySet 1
#define SysTick_Handler tt_kernel_tick
#endif
