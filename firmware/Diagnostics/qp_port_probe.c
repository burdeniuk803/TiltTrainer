/* Independent port bring-up target. Four names match the product resource roles. */
#include "qpc.h"
#include "main.h"
#include "measure.h"
#include "rtos_support.h"
#include "runtime.h"

typedef struct {
    QActive super;
    QTimeEvt clock;
    uint32_t releases;
} PortProbe;
static PortProbe probes[4];
static QEvtPtr queues[4][4];
static StackType_t stacks[4][128];
static char const *const names[] = {"Store", "Console", "Trainer", "Motion"};
static QState running(PortProbe *const me, QEvt const *const e) {
    if (e->sig == Q_USER_SIG) {
        ++me->releases;
        return Q_HANDLED();
    }
    return Q_SUPER(&QHsm_top);
}
static QState initial(PortProbe *const me, QEvt const *const e) {
    (void)e;
    QTimeEvt_armX(&me->clock, 20U, 20U);
    return Q_TRAN(&running);
}
void tt_board_start(void) {
    tt_trace_init();
    QF_init();
    for (unsigned i = 0; i < 4; ++i) {
        PortProbe *p = &probes[i];
        QActive_ctor(&p->super, Q_STATE_CAST(&initial));
        QTimeEvt_ctorX(&p->clock, &p->super, Q_USER_SIG, 0U);
        QActive_setAttr(&p->super, TASK_NAME_ATTR, names[i]);
        QActive_start(&p->super, i + 1U, queues[i], 4U, stacks[i], sizeof stacks[i], NULL);
        tt_task_identity(i + 1U, p->super.thread);
    }
}
void tt_board_poll(void) { (void)QF_run(); }
void QF_onStartup(void) { tt_os_running = 1; }
void QF_onCleanup(void) {}
void Q_onError(char const *const module, int_t const id) {
    (void)id;
    tt_fatal(module);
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
void tt_uart_rx_irq(void) {}
void tt_base_irq(void) {}
