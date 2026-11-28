#include "app.h"
#include <string.h>

TimedActor motion;
extern I2C_HandleTypeDef hi2c1;
static QState idle(TimedActor *const me, QEvt const *const e);
static QState transferring(TimedActor *const me, QEvt const *const e);
static QState fault(TimedActor *const me, QEvt const *const e);
static uint8_t configure_at, request[2], reading[14], length, reply_length, failures_to_inject;
static uint16_t address;
static bool configuring, receiving;
static uint32_t started, last_counter;
static const uint8_t setup[][2] = {{0x6B, 1}, {0x1A, 3}, {0x19, 0x13}, {0x1B, 0}, {0x1C, 0}};

static void respond(tt_io_result result) {
    if (configuring) {
        app_number(TRAINER, START_RESULT_SIG, result);
    } else {
        MotionEvent *e = Q_NEW(MotionEvent, SAMPLE_SIG);
        e->result = result;
        if (result == TT_IO_OK)
            tt_imu_decode(reading, &e->sample);
        QACTIVE_POST(actors[TRAINER], &e->super, NULL);
    }
    GPIOA->BSRR = (uint32_t)GPIO_PIN_6 << 16;
}
/* Service the data register before the next byte on the wire. Event
   dispatch still owns the transaction, its deadline and the reply. */
void I2C1_IRQHandler(void) {
    HAL_I2C_EV_IRQHandler(&hi2c1);
    HAL_I2C_ER_IRQHandler(&hi2c1);
}
static bool begin_phase(bool rx) {
    uint32_t now = tt_millis();
    receiving = rx;
    HAL_StatusTypeDef res = rx ? HAL_I2C_Master_Receive_IT(&hi2c1, address, reading, reply_length)
                               : HAL_I2C_Master_Transmit_IT(&hi2c1, address, request, length);
    if (res != HAL_OK)
        return false;
#if TT_WOKWI
    CLEAR_BIT(hi2c1.Instance->CR2, I2C_CR2_START);
#endif
    if (rx)
        HAL_NVIC_EnableIRQ(I2C1_IRQn);
    started = now;
    last_counter = SysTick->VAL;
    app_post(MOTION, ADVANCE_SIG);
    return true;
}
static bool start_request(bool init) {
    configuring = init;
    configure_at = 0;
    address = 0x68U << 1;
    if (!init && failures_to_inject) {
        --failures_to_inject;
        address = 0x69U << 1;
    }
    request[0] = init ? 0x75 : 0x3b;
    length = 1;
    reply_length = init ? 1 : 14;
    GPIOA->BSRR = GPIO_PIN_6;
    return begin_phase(false);
}
static QState initial(TimedActor *const me, QEvt const *const e) {
    (void)e;
    return Q_TRAN(&idle);
}
static QState available(TimedActor *const me, QEvt const *const e) {
    switch (e->sig) {
    case INJECT_SIG:
        failures_to_inject = 3;
        return Q_HANDLED();
    case ACQUIRE_SIG:
    case WAKE_SENSOR_SIG:
        if (start_request(e->sig == WAKE_SENSOR_SIG))
            return Q_TRAN(&transferring);
        respond(TT_IO_BUS_ERROR);
        return Q_TRAN(&fault);
    }
    return Q_SUPER(&QHsm_top);
}
static QState idle(TimedActor *const me, QEvt const *const e) {
    (void)e;
    return Q_SUPER(&available);
}
static QState fault(TimedActor *const me, QEvt const *const e) {
    if (e->sig == Q_ENTRY_SIG) {
        HAL_NVIC_DisableIRQ(I2C1_IRQn);
        HAL_I2C_DeInit(&hi2c1);
        HAL_I2C_Init(&hi2c1);
        return Q_HANDLED();
    }
    return Q_SUPER(&available);
}
static QState transferring(TimedActor *const me, QEvt const *const e) {
    if (e->sig == INJECT_SIG) {
        failures_to_inject = 3;
        return Q_HANDLED();
    }
    if (e->sig != ADVANCE_SIG)
        return Q_SUPER(&QHsm_top);
    if (tt_millis() - started >= 10U) {
        respond(TT_IO_TIMEOUT);
        return Q_TRAN(&fault);
    }
    /* One HAL state-machine service per event. The simulated RXDR needs
       10 us between accesses; no RTC step waits for that interval. */
    uint32_t modulus = SysTick->LOAD + 1U;
    if (!receiving && (last_counter + modulus - SysTick->VAL) % modulus >= SystemCoreClock / 100000U) {
        HAL_I2C_EV_IRQHandler(&hi2c1);
        HAL_I2C_ER_IRQHandler(&hi2c1);
        last_counter = SysTick->VAL;
    }
    if (HAL_I2C_GetState(&hi2c1) != HAL_I2C_STATE_READY) {
        app_post(MOTION, ADVANCE_SIG);
        return Q_HANDLED();
    }
    HAL_NVIC_DisableIRQ(I2C1_IRQn);
    if (HAL_I2C_GetError(&hi2c1) != HAL_I2C_ERROR_NONE) {
        respond((HAL_I2C_GetError(&hi2c1) & HAL_I2C_ERROR_AF) ? TT_IO_NACK : TT_IO_BUS_ERROR);
        return Q_TRAN(&fault);
    }
    if (receiving && hi2c1.XferCount != 0U) {
        respond(TT_IO_BUS_ERROR);
        return Q_TRAN(&fault);
    }
    if (!receiving && reply_length) {
        if (begin_phase(true))
            return Q_HANDLED();
    } else if (configuring && configure_at < Q_DIM(setup)) {
        if (!configure_at && reading[0] != 0x68) {
            respond(TT_IO_BAD_ID);
            return Q_TRAN(&fault);
        }
        memcpy(request, setup[configure_at++], 2);
        length = 2;
        reply_length = 0;
        if (begin_phase(false))
            return Q_HANDLED();
    } else {
        respond(TT_IO_OK);
        return Q_TRAN(&idle);
    }
    respond(TT_IO_BUS_ERROR);
    return Q_TRAN(&fault);
}
void motion_ctor(void) {
    HAL_NVIC_SetPriority(I2C1_IRQn, 2, 0);
    QActive_ctor(&motion.super, Q_STATE_CAST(&initial));
}
