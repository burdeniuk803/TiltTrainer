/* Exercise the actual Motion HSM and QEP dispatcher using a controlled I2C
   completion. No wall-clock or FreeRTOS timing claims come from this test. */
#include "app.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern TimedActor motion;
static BusRegisters registers;
I2C_HandleTypeDef hi2c1 = {.Instance=&registers};
static MarkerPin marker;
MarkerPin *GPIOA = &marker;
static Counter counter = {.VAL = 47999, .LOAD = 47999};
Counter *SysTick = &counter;
uint32_t SystemCoreClock = 48000000;
static QActive receiver;
QActive *const actors[] = {NULL, NULL, &receiver, &motion.super};
static uint32_t now;
extern void I2C1_IRQHandler(void);
static bool rx_irq, partial_read;
void HAL_NVIC_SetPriority(int irq, unsigned prio, unsigned sub) {
    assert(irq == I2C1_IRQn && prio == 2 && sub == 0);
}
void HAL_NVIC_EnableIRQ(int irq) { assert(irq == I2C1_IRQn); rx_irq = true; }
void HAL_NVIC_DisableIRQ(int irq) { assert(irq == I2C1_IRQn); rx_irq = false; }
static unsigned advance_pending;
static bool stuck, nack, busy_start;
static unsigned resets, writes, responses, inits, hal_state, hal_error;
static tt_io_result result;
static uint8_t id = 0x68;
static MotionEvent sample;
uint32_t tt_millis(void) { return now; }
void QF_enterCriticalSection_(void) {}
void QF_leaveCriticalSection_(void) {}
void Q_onError(char const *const module, int_t const number) {
    fprintf(stderr, "Unexpected QP contract %s:%d\n", module, number);
    abort();
}
void QActive_ctor(QActive *const me, QStateHandler const fn) { QHsm_ctor((QHsm *)me, fn); }
void app_post(enum Roles who, enum TrainerSignals sig) {
    assert(who == MOTION && sig == ADVANCE_SIG && advance_pending < 2U);
    ++advance_pending;
}
void app_number(enum Roles who, enum TrainerSignals sig, uint32_t value) {
    assert(who == TRAINER && sig == START_RESULT_SIG);
    result = (tt_io_result)value;
    ++inits;
}
QEvt *QF_newX_(uint_fast16_t const size, uint_fast16_t const margin, enum_t const sig) {
    assert(size == sizeof sample && margin == QF_NO_MARGIN && sig == SAMPLE_SIG);
    memset(&sample, 0, sizeof sample);
    sample.super.sig = sig;
    return &sample.super;
}
bool QActive_post_(QActive *const me, QEvt const *const e, uint_fast16_t const margin,
                   void const *const sender) {
    (void)sender;
    assert(me == &receiver && e == &sample.super && margin == QF_NO_MARGIN);
    result = sample.result;
    ++responses;
    return true;
}
HAL_StatusTypeDef HAL_I2C_Master_Transmit_IT(I2C_HandleTypeDef *bus, uint16_t address, uint8_t *buf,
                                             uint16_t n) {
    assert(bus == &hi2c1 && (address == 0xd0 || address == 0xd2));
    if (busy_start)
        return HAL_BUSY;
    hal_state = 1;
    hal_error = nack || address == 0xd2 ? HAL_I2C_ERROR_AF : 0;
    if (n == 2) {
        static const uint8_t expected[][2] = {
            {0x6b, 1}, {0x1a, 3}, {0x19, 0x13}, {0x1b, 0}, {0x1c, 0}};
        assert(memcmp(expected[writes++ % 5], buf, 2) == 0);
    } else
        assert(n == 1 && (*buf == 0x75 || *buf == 0x3b));
    return HAL_OK;
}
HAL_StatusTypeDef HAL_I2C_Master_Receive_IT(I2C_HandleTypeDef *bus, uint16_t address, uint8_t *buf,
                                            uint16_t n) {
    assert(bus == &hi2c1 && address == 0xd0);
    bus->XferCount = n;
    if (n == 1)
        *buf = id;
    else {
        assert(n == 14);
        memset(buf, 0, n);
        buf[4] = 0x40;
    }
    hal_state = 1;
    return HAL_OK;
}
void HAL_I2C_DeInit(I2C_HandleTypeDef *bus) {
    (void)bus;
    ++resets;
}
void HAL_I2C_Init(I2C_HandleTypeDef *bus) { (void)bus; }
void HAL_I2C_EV_IRQHandler(I2C_HandleTypeDef *bus) {
    (void)bus;
    if (!stuck) {
        bus->XferCount = rx_irq && partial_read ? 7 : 0;
        hal_state = HAL_I2C_STATE_READY;
    }
}
void HAL_I2C_ER_IRQHandler(I2C_HandleTypeDef *bus) { (void)bus; }
unsigned HAL_I2C_GetState(I2C_HandleTypeDef *bus) {
    (void)bus;
    return hal_state;
}
unsigned HAL_I2C_GetError(I2C_HandleTypeDef *bus) {
    (void)bus;
    return hal_error;
}
static void dispatch(enum TrainerSignals sig) {
    QEvt e = QEVT_INITIALIZER(sig);
    QASM_DISPATCH(&motion.super, &e, 0);
}
static void settle(void) {
    for (unsigned i = 0; advance_pending; ++i) {
        assert(i < 2000);
        --advance_pending;
        counter.VAL = (counter.VAL + 48000 - 480) % 48000;
        if (counter.VAL == 47999)
            ++now;
        if (rx_irq) I2C1_IRQHandler();
        dispatch(ADVANCE_SIG);
    }
}
int main(void) {
    motion_ctor();
    QASM_INIT(&motion.super, NULL, 0);
    dispatch(WAKE_SENSOR_SIG);
    settle();
    assert(inits == 1 && result == TT_IO_OK && writes == 5);
    dispatch(ACQUIRE_SIG);
    settle();
    assert(responses == 1 && result == TT_IO_OK && sample.sample.acceleration[2] == 16384);
    dispatch(ADVANCE_SIG);
    assert(responses == 1);
    dispatch(INJECT_SIG);
    for (unsigned i = 0; i < 3; ++i) {
        dispatch(ACQUIRE_SIG);
        settle();
        assert(result == TT_IO_NACK);
    }
    dispatch(ACQUIRE_SIG);
    settle();
    assert(result == TT_IO_OK);
    stuck = true;
    unsigned t = now;
    dispatch(ACQUIRE_SIG);
    settle();
    assert(result == TT_IO_TIMEOUT && now - t == 10);
    unsigned completed = responses;
    dispatch(ADVANCE_SIG); /* delayed poll after the timed-out transaction */
    assert(responses == completed && !advance_pending);
    dispatch(ACQUIRE_SIG);
    assert(advance_pending == 1U);
    dispatch(ADVANCE_SIG); /* old poll arrives while the new HAL request is busy */
    assert(responses == completed && advance_pending == 2U);
    stuck = false;
    settle();
    assert(result == TT_IO_OK && responses == completed + 1U && !advance_pending);
    puts("Motion late poll: ignored after timeout, no reply while next bus is busy, exactly one reply after completion");
    partial_read = true;
    dispatch(ACQUIRE_SIG);
    settle();
    assert(result == TT_IO_BUS_ERROR && !rx_irq);
    partial_read = false;
    dispatch(ACQUIRE_SIG);
    settle();
    assert(result == TT_IO_OK);
    busy_start = true;
    dispatch(ACQUIRE_SIG);
    assert(!advance_pending && result == TT_IO_BUS_ERROR);
    busy_start = false;
    id = 0;
    dispatch(WAKE_SENSOR_SIG);
    settle();
    assert(result == TT_IO_BAD_ID);
    id = 0x68;
    dispatch(WAKE_SENSOR_SIG);
    settle();
    assert(result == TT_IO_OK && writes == 10);
    printf("Motion QEP: init replies=%u sample replies=%u fault entries=%u; three NACKs, recovery, "
           "10 ms timeout, busy start, bad ID and late ADVANCE verified\n",
           inits, responses, resets);
}
