#include "app.h"
#include <string.h>

TimedActor training;
static QTimeEvt sample_timer, adc_timer, data_timer;
static tt_trainer model;
static tt_button button;
static tt_session session;
static tt_stat latency, transport;
static uint32_t requested, adc_start, last_edge, misses, captures;
static uint16_t adc;
static bool waiting, calibrated, converting, first_sample, first_adc, quiet, ready;
extern ADC_HandleTypeDef hadc1;
static QState online(TimedActor *const me, QEvt const *const e);
static QState offline(TimedActor *const me, QEvt const *const e);
static QState common(TimedActor *const me, QEvt const *const e);
static void save_session(void) {
    SaveEvent *e = Q_NEW(SaveEvent, SAVE_SIG);
    session.time_ms = tt_millis();
    session.adc = model.adc_valid ? adc : UINT16_MAX;
    e->session = session;
    QACTIVE_POST(actors[STORE], &e->super, NULL);
}
static void update(void) {
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_5, tt_led(&model) ? GPIO_PIN_SET : GPIO_PIN_RESET);
    if (model.valid) {
        uint16_t current = tt_decidegrees(model.angle);
        if (current > session.peak_ddeg)
            session.peak_ddeg = current;
    }
    if (model.event == TT_NO_EVENT)
        return;
    app_log("EVENT t_us=%lu t_ms=%lu event=%s mode=%s reason=%s valid=%u\r\n",
            (unsigned long)tt_now_us(), (unsigned long)tt_millis(), tt_event_name(model.event),
            tt_mode_name(model.mode), model.reason, (unsigned)model.valid);
    if (model.event == TT_CAL_OK) {
        for (unsigned i = 0; i < 3; ++i)
            session.base_mg[i] = tt_millig(model.base[i]);
        if (session.calibrations < UINT16_MAX)
            ++session.calibrations;
        save_session();
    }
    if (model.event == TT_POSITION_CHANGE && model.boundary.position == TT_OUTSIDE) {
        if (session.departures < UINT16_MAX)
            ++session.departures;
        save_session();
    }
    model.event = TT_NO_EVENT;
}
static void telemetry(void) {
    if (quiet)
        return;
    char angle[12] = "NA", limit[12] = "NA";
    if (model.valid) {
        unsigned n = tt_decidegrees(model.angle);
        tt_wire_print(angle, sizeof angle, "%u.%u", n / 10, n % 10);
    }
    if (model.adc_valid) {
        unsigned n = tt_decidegrees(model.limit);
        tt_wire_print(limit, sizeof limit, "%u.%u", n / 10, n % 10);
    }
    app_log("DATA t_ms=%lu mode=%s valid=%u angle_deg=%s limit_deg=%s state=%s adc=%u\r\n",
            (unsigned long)tt_millis(), tt_mode_name(model.mode), model.valid, angle, limit,
            model.valid ? (model.boundary.position == TT_OUTSIDE ? "OUTSIDE" : "WITHIN") : "NA",
            (unsigned)adc);
}
static QState initial(TimedActor *const me, QEvt const *const e) {
    (void)e;
    tt_trainer_init(&model);
    tt_button_init(&button, tt_millis());
    QTimeEvt_armX(&training.timer, 1U, 0U);
    QTimeEvt_armX(&sample_timer, app_ticks(20), app_ticks(20));
    QTimeEvt_armX(&adc_timer, app_ticks(2), app_ticks(100));
    QTimeEvt_armX(&data_timer, app_ticks(200), app_ticks(200));
    return Q_TRAN(&offline);
}
static QState offline(TimedActor *const me, QEvt const *const e) {
    if (e->sig == Q_ENTRY_SIG) {
        requested = tt_millis();
        waiting = false;
        return Q_HANDLED();
    }
    if (e->sig == ACQUIRE_SIG) {
        uint32_t const retry = 100U;
        if (!waiting && tt_millis() - requested >= retry) {
            requested = tt_millis();
            waiting = true;
            app_post(MOTION, WAKE_SENSOR_SIG);
        }
        return Q_HANDLED();
    }
    if (e->sig == START_RESULT_SIG) {
        tt_io_result result = (tt_io_result)((NumberEvent const *)e)->value;
        tt_sensor_start_result(&model, result);
        waiting = false;
        if (!ready) {
            app_log("SELFTEST t_us=%lu imu=%s id=0x%02X adc_ok=%u adc=%u\r\n",
                    (unsigned long)tt_now_us(), tt_io_name(result), result == TT_IO_OK ? 0x68 : 0,
                    model.adc_valid, adc);
            app_log("READY mode=%s commands=HELP ready_us=%lu\r\n", tt_mode_name(model.mode),
                    (unsigned long)tt_now_us());
            ready = true;
        } else
            app_log("RETRY t_us=%lu status=%s\r\n", (unsigned long)tt_now_us(), tt_io_name(result));
        if (result == TT_IO_OK)
            return Q_TRAN(&online);
        return Q_HANDLED();
    }
    return Q_SUPER(&common);
}
static QState online(TimedActor *const me, QEvt const *const e) {
    switch (e->sig) {
    case ACQUIRE_SIG:
        if (waiting)
            ++misses;
        else {
            requested = tt_now_us();
            waiting = true;
            app_post(MOTION, ACQUIRE_SIG);
        }
        return Q_HANDLED();
    case SAMPLE_SIG: {
        MotionEvent const *reply = (MotionEvent const *)e;
        waiting = false;
        ++captures;
        tt_stat_add(&transport, tt_now_us() - requested);
        if (reply->result != TT_IO_OK && session.invalid < UINT16_MAX)
            ++session.invalid;
        if (!first_sample && reply->result == TT_IO_OK) {
            first_sample = true;
            app_log("FIRST device=MPU6050 t_us=%lu\r\n", (unsigned long)tt_now_us());
        }
        tt_trainer_sample(&model, &reply->sample, reply->result, tt_millis());
        update();
        if (model.mode == TT_SENSOR_ERROR)
            return Q_TRAN(&offline);
        return Q_HANDLED();
    }
    }
    return Q_SUPER(&common);
}
static QState common(TimedActor *const me, QEvt const *const e) {
    switch (e->sig) {
    case EDGE_SIG:
        last_edge = ((NumberEvent const *)e)->value;
        return Q_HANDLED();
    case PULSE_SIG: {
        /* Read the current GPIO, ADC and clock once. Historical polls cannot
           reconstruct pin states that changed before the AO was scheduled. */
        (void)QTimeEvt_rearm(&training.timer, 1U);
        uint32_t now = tt_millis();
        tt_trainer_tick(&model, now);
        if (tt_button_update(&button, HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_0) == GPIO_PIN_RESET, now)) {
            GPIOB->BSRR = GPIO_PIN_1;
            tt_stat_add(&latency, tt_now_us() - last_edge);
            app_log("BUTTON edge_us=%lu accepted_us=%lu resolution_us=1000\r\n",
                    (unsigned long)last_edge, (unsigned long)tt_now_us());
            tt_request_base(&model, now);
            GPIOB->BSRR = (uint32_t)GPIO_PIN_1 << 16;
        }
        if (converting && (__HAL_ADC_GET_FLAG(&hadc1, ADC_FLAG_EOC) || now - adc_start >= 2U)) {
            bool ok = __HAL_ADC_GET_FLAG(&hadc1, ADC_FLAG_EOC);
            if (ok)
                adc = (uint16_t)HAL_ADC_GetValue(&hadc1);
            if (!ok && (hadc1.Instance->CR & ADC_CR_ADSTART))
                SET_BIT(hadc1.Instance->CR, ADC_CR_ADSTP);
            __HAL_ADC_CLEAR_FLAG(&hadc1, ADC_FLAG_EOC | ADC_FLAG_EOS | ADC_FLAG_OVR);
            converting = false;
            tt_trainer_adc(&model, ok, adc);
            GPIOA->BSRR = (uint32_t)GPIO_PIN_4 << 16;
            if (!first_adc && ok) {
                first_adc = true;
                app_log("FIRST device=ADC t_us=%lu\r\n", (unsigned long)tt_now_us());
            }
        }
        update();
        return Q_HANDLED();
    }
    case ADC_SIG:
        GPIOA->BSRR = GPIO_PIN_4;
        adc_start = tt_millis();
        converting = calibrated && __HAL_ADC_GET_FLAG(&hadc1, ADC_FLAG_RDY) &&
                     !(hadc1.Instance->CR & (ADC_CR_ADSTART | ADC_CR_ADSTP));
        if (converting) {
            __HAL_ADC_CLEAR_FLAG(&hadc1, ADC_FLAG_EOC | ADC_FLAG_EOS | ADC_FLAG_OVR);
            SET_BIT(hadc1.Instance->CR, ADC_CR_ADSTART);
        }
        if (!converting) {
            GPIOA->BSRR = (uint32_t)GPIO_PIN_4 << 16;
            tt_trainer_adc(&model, false, adc);
        }
        return Q_HANDLED();
    case TELEMETRY_SIG:
        telemetry();
        return Q_HANDLED();
    case QUIET_SIG:
        quiet = ((NumberEvent const *)e)->value != 0;
        return Q_HANDLED();
    case SET_PERIOD_SIG: {
        uint32_t ticks = app_ticks(((NumberEvent const *)e)->value);
        QTimeEvt_disarm(&sample_timer);
        QTimeEvt_armX(&sample_timer, ticks, ticks);
        return Q_HANDLED();
    }
    case STATUS_SIG:
        app_log("SCHED name=imu skip=%lu releases=%lu\r\n", (unsigned long)misses,
                (unsigned long)captures);
        app_log("STAT name=imu_transport n=%lu max_us=%lu resolution_us=1000\r\n",
                (unsigned long)transport.count, (unsigned long)transport.max);
        app_log("STAT name=button_latency n=%lu max_us=%lu resolution_us=1000\r\n",
                (unsigned long)latency.count, (unsigned long)latency.max);
        return Q_HANDLED();
    case SAVE_SIG:
        save_session();
        return Q_HANDLED();
    }
    return Q_SUPER(&QHsm_top);
}
void app_edge_interrupt(void) {
    BaseType_t wake = pdFALSE;
    if (EXTI->FPR1 & 1U) {
        EXTI->FPR1 = 1U;
        if (ready) {
            NumberEvent *e;
            Q_NEW_X_FROM_ISR(e, NumberEvent, 1U, EDGE_SIG);
            if (e) {
                e->value = tt_now_us();
                QACTIVE_POST_X_FROM_ISR(actors[TRAINER], &e->super, 1U, &wake, NULL);
            }
        }
    }
    if (EXTI->RPR1 & 1U)
        EXTI->RPR1 = 1U;
    portYIELD_FROM_ISR(wake);
}
void training_ctor(void) {
    /* Initial stabilization is completed before starting QF. Periodic EOC
       sampling and conversion timeout take separate RTC steps. */
    calibrated = HAL_ADCEx_Calibration_Start(&hadc1) == HAL_OK && ADC_Enable(&hadc1) == HAL_OK;
    QActive_ctor(&training.super, Q_STATE_CAST(&initial));
    QTimeEvt_ctorX(&training.timer, &training.super, PULSE_SIG, 0);
    QTimeEvt_ctorX(&sample_timer, &training.super, ACQUIRE_SIG, 0);
    QTimeEvt_ctorX(&adc_timer, &training.super, ADC_SIG, 0);
    QTimeEvt_ctorX(&data_timer, &training.super, TELEMETRY_SIG, 0);
}
