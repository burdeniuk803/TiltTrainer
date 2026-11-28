#include "receiver.h"
bool tt_receive_byte(tt_receiver *r,uint8_t byte,uint32_t stamp)
{
  unsigned next=(r->head+1U)%128U;
  if(next==r->tail) { ++r->dropped; return false; }
  r->bytes[r->head]=byte; r->stamps[r->head]=stamp;
  __atomic_signal_fence(__ATOMIC_RELEASE);
  r->head=next; return true;
}
bool tt_take_byte(tt_receiver *r,uint8_t *byte,uint32_t *stamp)
{
  if(r->tail==r->head) return false;
  __atomic_signal_fence(__ATOMIC_ACQUIRE);
  *byte=r->bytes[r->tail]; *stamp=r->stamps[r->tail];
  __atomic_signal_fence(__ATOMIC_RELEASE);
  r->tail=(r->tail+1U)%128U; return true;
}
