#include "fixed_angle.h"
#if TT_RTOS
/* Restoring square root: no floating point, including at 0 and 180 degrees. */
static uint32_t root(uint64_t n)
{
  uint64_t result = 0;
  uint64_t bit = (uint64_t)1 << 62;
  while (bit > n) bit >>= 2;
  while (bit) {
    if (n >= result + bit) {
      n -= result + bit;
      result = (result >> 1) + bit;
    } else result >>= 1;
    bit >>= 2;
  }
  return (uint32_t)result;
}
static uint64_t square(int32_t x) { return (uint64_t)((int64_t)x*x); }

bool tt_sample_stable(const tt_sample *s)
{
  uint32_t acc = 0, gyro = 0;
  for (unsigned i=0; i<3; ++i) {
    acc += (uint32_t)((int32_t)s->acceleration[i]*s->acceleration[i]);
    gyro += (uint32_t)((int32_t)s->angular_rate[i]*s->angular_rate[i]);
  }
  /* ceil((.95*16384)^2), floor((1.05*16384)^2), (5*131)^2. */
  return acc >= 242263000U && acc <= 295950090U && gyro <= 429025U;
}

bool tt_fixed_calibrate(tt_trainer *t)
{
  int32_t scaled[3];
  uint64_t norm2 = 0;
  for (unsigned i=0; i<3; ++i) {
    /* N=50. Compare N*sum(x^2)-sum(x)^2 to (N*.02*16384)^2. */
    if (50*t->cal_squares[i] - (int64_t)t->cal_sum[i]*t->cal_sum[i] > 268435456) {
      t->reason = "VARIANCE";
      return false;
    }
    scaled[i] = t->cal_sum[i]/8;
    norm2 += square(scaled[i]);
  }
  uint32_t length = root(norm2);
  if (length < 103) { t->reason = "INVALID_MEAN"; return false; }
  for (unsigned i=0; i<3; ++i) t->base[i] = scaled[i]*16384/(int32_t)length;
  return true;
}

bool tt_fixed_estimate(const int32_t base[3], const int32_t sum[3], tt_angle *angle)
{
  /* The sum contains five stable samples, each of length <= 1.05 g.
     atan2(|base x sum|, base . sum) equals acos of the normalized dot. */
  int32_t dot = 0;
  uint64_t cross2 = 0, norm2 = 0;
  for (unsigned i=0; i<3; ++i) {
    unsigned j=(i+1)%3, k=(i+2)%3;
    int32_t cross=base[j]*sum[k] - base[k]*sum[j];
    cross2 += square(cross);
    dot += base[i]*sum[i];
    norm2 += square(sum[i]);
  }
  if (norm2 < 6711) return false; /* |sum / 5| < 0.001 g */
  static const int32_t turns[] = {
    184275,108784,57478,29177,14645,7330,3666,1833,917,458,229,115,57,29,14,7,4,2
  };
  /* Half scale bounds CORDIC gain (1.647) on the largest five-sample sum. */
  int32_t x = (dot<0 ? -dot : dot)/2;
  int32_t y = (int32_t)(root(cross2)/2);
  int32_t a = 0;
  for (unsigned i=0; i<sizeof turns/sizeof turns[0] && y; ++i) {
    int32_t dx=x>>i, dy=y>>i;
    if (y>0) { x+=dy; y-=dx; a+=turns[i]; }
    else     { x-=dy; y+=dx; a-=turns[i]; }
  }
  if (a<0) a=0;
  if (a>90*TT_ONE_DEGREE) a=90*TT_ONE_DEGREE;
  *angle=dot<0 ? 180*TT_ONE_DEGREE-a : a;
  return true;
}
#endif
