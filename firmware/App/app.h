#ifndef TILTTRAINER_APP_H
#define TILTTRAINER_APP_H
#include "qpc.h"
#include "main.h"
#include "measure.h"
#include "mpu6050.h"
#include "session.h"
#include "trainer.h"
#include "timing.h"
#include "profile.h"
#include "wire.h"
#include <stdbool.h>
#include <stdint.h>

enum TrainerSignals {
    PULSE_SIG = Q_USER_SIG,
    EDGE_SIG,
    ACQUIRE_SIG,
    ADVANCE_SIG,
    SAMPLE_SIG,
    WAKE_SENSOR_SIG,
    START_RESULT_SIG,
    LOG_SIG,
    SET_PERIOD_SIG,
    INJECT_SIG,
    SAVE_SIG,
    LAST_SIG,
    CHECK_SIG,
    DUMP_SIG,
    STEP_SIG,
    WORK_SIG,
    WORK_END_SIG,
    TASKS_SIG,
    STATS_SIG,
    QUIET_SIG,
    FLASH_SIG,
    STATUS_SIG,
    UART_DONE_SIG,
    ADC_SIG,
    TELEMETRY_SIG
};
enum Roles { STORE, CONSOLE, TRAINER, MOTION, ROLE_COUNT };
typedef struct {
    QEvt super;
    uint32_t value;
} NumberEvent;
typedef struct {
    QEvt super;
    tt_io_result result;
    tt_sample sample;
} MotionEvent;
typedef struct {
    QEvt super;
    tt_session session;
} SaveEvent;
typedef struct {
    QEvt super;
    char line[224];
} LineEvent;
typedef struct {
    QActive super;
    QTimeEvt timer;
} TimedActor;

extern QActive *const actors[ROLE_COUNT];
extern uint16_t const queue_sizes[ROLE_COUNT];
extern char const *const role_names[ROLE_COUNT];
void motion_ctor(void);
void training_ctor(void);
void console_ctor(void);
void store_ctor(void);
void app_post(enum Roles role, enum TrainerSignals sig);
void app_number(enum Roles role, enum TrainerSignals sig, uint32_t value);
bool app_try_post(enum Roles role, enum TrainerSignals sig);
bool app_try_number(enum Roles role, enum TrainerSignals sig, uint32_t value);
void app_log(char const *format, ...);
void console_reply(char const *format, ...);
void app_task_stats(void);
void app_pool_stats(void);
void app_rx_interrupt(void);
void app_edge_interrupt(void);
uint32_t app_ticks(uint32_t ms);
extern uint32_t lost_lines;
#endif
