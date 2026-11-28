#ifndef TT_FLASH_STORE_H
#define TT_FLASH_STORE_H
#include "session.h"
tt_storage tt_internal_storage(void);
typedef struct {
  uint32_t operation, status, error, address, bad_words;
} tt_flash_state;
const tt_flash_state *tt_flash_diagnostics(void);
#endif
