#include "app.h"
#include "rtos_support.h"
#include "runtime.h"
#include "build_id.h"
#include <stdarg.h>

extern TimedActor motion, training, console, store;
QActive *const actors[] = {&store.super, &console.super, &training.super, &motion.super};
char const *const role_names[] = {"Store", "Console", "Trainer", "Motion"};
static QEvtPtr store_q[12], console_q[32], training_q[16], motion_q[8];
static StackType_t store_stack[176], console_stack[240], training_stack[208], motion_stack[160];
uint16_t const queue_sizes[] = {Q_DIM(store_q), Q_DIM(console_q), Q_DIM(training_q),
                                Q_DIM(motion_q)};
static uint16_t peaks[ROLE_COUNT];
static QF_MPOOL_EL(MotionEvent) samples[16];
static QF_MPOOL_EL(LineEvent) lines[7];
static QEvt const signals[] = {
#define SIGNAL(s) [s] = QEVT_INITIALIZER(s)
    SIGNAL(ACQUIRE_SIG),  SIGNAL(ADVANCE_SIG), SIGNAL(WAKE_SENSOR_SIG), SIGNAL(INJECT_SIG),
    SIGNAL(WORK_END_SIG), SIGNAL(LAST_SIG),    SIGNAL(CHECK_SIG),       SIGNAL(DUMP_SIG),
    SIGNAL(STEP_SIG),     SIGNAL(TASKS_SIG),   SIGNAL(STATS_SIG),       SIGNAL(FLASH_SIG),
    SIGNAL(STATUS_SIG),   SIGNAL(EDGE_SIG),    SIGNAL(UART_DONE_SIG)};
uint32_t lost_lines;
uint32_t app_ticks(uint32_t ms) { return (ms * TT_TICK_HZ + 999U) / 1000U; }
void app_post(enum Roles role, enum TrainerSignals sig) {
    QACTIVE_POST(actors[role], &signals[sig], NULL);
}
void app_number(enum Roles role, enum TrainerSignals sig, uint32_t value) {
    NumberEvent *e = Q_NEW(NumberEvent, sig);
    e->value = value;
    QACTIVE_POST(actors[role], &e->super, NULL);
}
/* Keep slots for autonomous polls, responses and the current Store slice. */
bool app_try_post(enum Roles role, enum TrainerSignals sig) {
    return QACTIVE_POST_X(actors[role], &signals[sig], 4U, NULL);
}
bool app_try_number(enum Roles role, enum TrainerSignals sig, uint32_t value) {
    NumberEvent *e = Q_NEW_X(NumberEvent, 4U, sig);
    if (!e) return false;
    e->value = value;
    return QACTIVE_POST_X(actors[role], &e->super, 4U, NULL);
}
void app_log(char const *format, ...) {
    LineEvent *e = Q_NEW_X(LineEvent, 1U, LOG_SIG);
    if (!e) {
        ++lost_lines;
        return;
    }
    va_list args;
    va_start(args, format);
    tt_wire_format(e->line, sizeof e->line, format, args);
    va_end(args);
    if (!QACTIVE_POST_X(actors[CONSOLE], &e->super, 1U, NULL))
        ++lost_lines;
}
void tt_queue_receive(void const *queue, unsigned waiting) {
    for (unsigned i = 0; i < ROLE_COUNT; ++i) {
        if (actors[i]->eQueue == queue && waiting > peaks[i])
            peaks[i] = waiting;
    }
}
void app_task_stats(void) {
    TaskStatus_t tasks[ROLE_COUNT + 1];
    uint32_t total = 0;
    unsigned n = uxTaskGetSystemState(tasks, Q_DIM(tasks), &total);
    for (unsigned i = 0; i < n; ++i) {
        console_reply("TASK name=%s runtime_ms=%lu total_ms=%lu free_min_words=%u priority=%u\r\n",
                tasks[i].pcTaskName, (unsigned long)tasks[i].ulRunTimeCounter, (unsigned long)total,
                (unsigned)tasks[i].usStackHighWaterMark, (unsigned)tasks[i].uxCurrentPriority);
    }
}
void app_pool_stats(void) {
    console_reply("QSTAT Store=%u/%u Console=%u/%u Trainer=%u/%u Motion=%u/%u pool_sample=%u "
            "pool_line=%u lost_lines=%lu msp=%u\r\n",
            peaks[STORE], queue_sizes[STORE], peaks[CONSOLE], queue_sizes[CONSOLE], peaks[TRAINER],
            queue_sizes[TRAINER], peaks[MOTION], queue_sizes[MOTION], QF_getPoolMin(1),
            QF_getPoolMin(2), (unsigned long)lost_lines, tt_stack_used());
}
void tt_board_start(void) {
    tt_trace_init();
    GPIO_InitTypeDef marker = {.Pin = GPIO_PIN_7, .Mode = GPIO_MODE_OUTPUT_PP, .Pull = GPIO_NOPULL};
    HAL_GPIO_Init(GPIOA, &marker);
    QF_init();
    QF_poolInit(samples, sizeof samples, sizeof samples[0]);
    QF_poolInit(lines, sizeof lines, sizeof lines[0]);
    store_ctor();
    console_ctor();
    training_ctor();
    motion_ctor();
    struct ActorMemory {
        QEvtPtr *queue;
        StackType_t *stack;
        uint16_t bytes;
    };
    struct ActorMemory const mem[] = {{store_q, store_stack, sizeof store_stack},
                                      {console_q, console_stack, sizeof console_stack},
                                      {training_q, training_stack, sizeof training_stack},
                                      {motion_q, motion_stack, sizeof motion_stack}};
    for (unsigned i = 0; i < ROLE_COUNT; ++i) {
        QActive_setAttr(actors[i], TASK_NAME_ATTR, role_names[i]);
        QActive_start(actors[i], i + 1U, mem[i].queue, queue_sizes[i], mem[i].stack, mem[i].bytes,
                      NULL);
        tt_task_identity(i + 1U, actors[i]->thread);
    }
    app_log("BOOT product=TiltTrainer lab=5 build=%s core_hz=%lu timer=HAL_tick_1ms "
            "timing_resolution_us=1000\r\n",
            TT_BUILD_ID, (unsigned long)SystemCoreClock);
}
void QF_onStartup(void) {
    GPIO_InitTypeDef input = {
        .Pin = GPIO_PIN_0, .Mode = GPIO_MODE_IT_RISING_FALLING, .Pull = GPIO_PULLUP};
    HAL_GPIO_Init(GPIOB, &input);
    HAL_NVIC_SetPriority(EXTI0_1_IRQn, 3, 0);
    HAL_NVIC_EnableIRQ(EXTI0_1_IRQn);
    HAL_NVIC_SetPriority(USART2_IRQn, 3, 0);
    HAL_NVIC_EnableIRQ(USART2_IRQn);
    SET_BIT(USART2->CR1, USART_CR1_RXNEIE_RXFNEIE);
    tt_os_running = 1;
}
void tt_board_poll(void) { (void)QF_run(); }
void QF_onCleanup(void) {}
void Q_onError(char const *const module, int_t const id) {
    char error[96];
    if (id == 630 && actors[STORE]->eQueue && actors[MOTION]->eQueue) {
        tt_wire_print(error, sizeof error, "%s:%d q_store=%u q_console=%u q_trainer=%u q_motion=%u",
                      module, id, (unsigned)uxQueueMessagesWaitingFromISR(actors[STORE]->eQueue),
                      (unsigned)uxQueueMessagesWaitingFromISR(actors[CONSOLE]->eQueue),
                      (unsigned)uxQueueMessagesWaitingFromISR(actors[TRAINER]->eQueue),
                      (unsigned)uxQueueMessagesWaitingFromISR(actors[MOTION]->eQueue));
    } else {
        tt_wire_print(error, sizeof error, "%s:%d", module, id);
    }
    tt_fatal(error);
    for (;;) {
    }
}
void vApplicationTickHook(void) {
    BaseType_t wake = pdFALSE;
    QTIMEEVT_TICK_FROM_ISR(0U, &wake, NULL);
    portYIELD_FROM_ISR(wake);
}
void vApplicationGetIdleTaskMemory(StaticTask_t **control, StackType_t **stack, uint32_t *words) {
    static StaticTask_t idle;
    static StackType_t storage[configMINIMAL_STACK_SIZE];
    *control = &idle;
    *stack = storage;
    *words = configMINIMAL_STACK_SIZE;
}
void tt_uart_rx_irq(void) { app_rx_interrupt(); }
void tt_base_irq(void) { app_edge_interrupt(); }
