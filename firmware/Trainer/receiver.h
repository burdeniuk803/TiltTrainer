#ifndef TT_RECEIVER_H
#define TT_RECEIVER_H
#include <stdbool.h>
#include <stdint.h>
typedef struct {
  uint8_t bytes[128];
  uint32_t stamps[128];
  volatile unsigned head,tail;
  volatile uint32_t dropped;
} tt_receiver;
bool tt_receive_byte(tt_receiver *r,uint8_t byte,uint32_t stamp);
bool tt_take_byte(tt_receiver *r,uint8_t *byte,uint32_t *stamp);
#endif
