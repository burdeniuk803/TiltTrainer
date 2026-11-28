#ifndef TT_SESSION_H
#define TT_SESSION_H
#include <stdbool.h>
#include <stdint.h>
#define TT_JOURNAL_PAGE 2048U
#define TT_JOURNAL_SLOTS 51U
#define TT_RECORD_BYTES 40U
typedef struct {
  uint32_t sequence, time_ms;
  int16_t base_mg[3];
  uint16_t adc, peak_ddeg, departures, calibrations, invalid;
} tt_session;
typedef struct {
  void *context;
  void (*read)(void *,unsigned,uint8_t *,unsigned);
  bool (*erase)(void *,unsigned);
  bool (*program)(void *,unsigned,const uint8_t *);
} tt_storage;
typedef struct {
  tt_storage storage;
  tt_session latest;
  unsigned valid, damaged, latest_slot, destination, word;
  bool found, busy, erase_first, failed;
  uint8_t pending[TT_RECORD_BYTES];
} tt_journal;
uint32_t tt_crc32(const uint8_t *data,unsigned length);
void tt_encode(const tt_session *s,uint8_t out[TT_RECORD_BYTES]);
bool tt_decode(const uint8_t in[TT_RECORD_BYTES],tt_session *s);
void tt_journal_open(tt_journal *j,tt_storage storage);
bool tt_journal_save(tt_journal *j,const tt_session *session);
void tt_journal_step(tt_journal *j);
#endif
