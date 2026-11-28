#ifndef TT_FIXED_ANGLE_H
#define TT_FIXED_ANGLE_H
#include "trainer.h"
bool tt_fixed_estimate(const int32_t base[3], const int32_t sum[3], tt_angle *angle);
bool tt_fixed_calibrate(tt_trainer *trainer);
#endif
