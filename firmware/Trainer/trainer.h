#ifndef TT_TRAINER_H
#define TT_TRAINER_H
#include "mpu6050.h"
#include <stdbool.h>
#include <stdint.h>
typedef enum { TT_WAIT_BASE, TT_CALIBRATING, TT_TRAINING, TT_UNSTABLE, TT_SENSOR_ERROR } tt_mode;
typedef enum { TT_WITHIN, TT_OUTSIDE } tt_position;
typedef enum { TT_NO_EVENT, TT_CAL_START, TT_CAL_OK, TT_CAL_REJECT, TT_MODE_CHANGE, TT_POSITION_CHANGE } tt_event;
typedef struct { tt_position position, target; bool pending; uint32_t started; } tt_boundary;
#if TT_RTOS
typedef int32_t tt_angle; /* 4095 units per degree: ADC transfer is exact. */
#define TT_ONE_DEGREE 4095
static inline unsigned tt_decidegrees(tt_angle a) { return (unsigned)(10*a+2047)/4095U; }
static inline int16_t tt_millig(int32_t component) { return (int16_t)(component*1000/16384); }
#else
typedef float tt_angle;
#define TT_ONE_DEGREE 1.0f
static inline unsigned tt_decidegrees(tt_angle a) { return (unsigned)(a*10.0f+0.5f); }
static inline int16_t tt_millig(float component) { return (int16_t)(component*1000.0f); }
#endif
bool tt_boundary_update(tt_boundary *boundary, tt_angle angle, tt_angle limit, uint32_t now);
typedef struct {
  tt_mode mode;
  tt_boundary boundary;
  bool recovering;
  uint32_t stable_since;
  bool base_valid, valid, adc_valid;
  tt_angle angle, limit;
#if TT_RTOS
  int32_t base[3]; /* Unit vector in Q14. */
  int16_t window[5][3];
  int32_t cal_sum[3];
  int64_t cal_squares[3];
#else
  float base[3], window[5][3];
  float cal_mean[3], cal_m2[3];
#endif
  unsigned window_count, window_index;
  uint16_t adc;
  unsigned cal_count, read_errors;
  uint32_t cal_started, last_sample;
  const char *reason;
  tt_event event;
} tt_trainer;
void tt_trainer_init(tt_trainer *trainer);
void tt_sensor_start_result(tt_trainer *trainer, tt_io_result result);
bool tt_led(const tt_trainer *trainer);
void tt_request_base(tt_trainer *trainer, uint32_t now);
void tt_trainer_tick(tt_trainer *trainer, uint32_t now);
void tt_trainer_sample(tt_trainer *trainer, const tt_sample *sample, tt_io_result status, uint32_t now);
void tt_trainer_adc(tt_trainer *trainer, bool ok, uint16_t adc);
bool tt_sample_stable(const tt_sample *sample);
#if !TT_RTOS
bool tt_vector_angle(const float base[3], const float vector[3], float *angle);
#endif
const char *tt_mode_name(tt_mode mode);
const char *tt_event_name(tt_event event);
#endif
