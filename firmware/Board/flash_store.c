#include "flash_store.h"
#include "main.h"
#include <string.h>
#define TT_FLASH_START 0x08007000U
static tt_flash_state observed;
const tt_flash_state *tt_flash_diagnostics(void) { return &observed; }
static void read_record(void *ctx,unsigned offset,uint8_t *out,unsigned length)
{
  (void)ctx;
  if(offset+length<=4096U) memcpy(out,(const void *)(TT_FLASH_START+offset),length);
}
static bool erase_page(void *ctx,unsigned page)
{
  (void)ctx;
  if(page>1) return false;
  observed=(tt_flash_state){.operation=1,.address=TT_FLASH_START+page*2048U,.bad_words=UINT32_MAX};
  observed.status=HAL_FLASH_Unlock();
  if(observed.status!=HAL_OK) return false;
  FLASH_EraseInitTypeDef operation={.TypeErase=FLASH_TYPEERASE_PAGES,.Page=14U+page,.NbPages=1};
  uint32_t error;
  HAL_StatusTypeDef status=HAL_FLASHEx_Erase(&operation,&error);
  observed.status=status; observed.error=HAL_FLASH_GetError();
  HAL_FLASH_Lock();
  const volatile uint32_t *p=(const volatile uint32_t *)(TT_FLASH_START+page*2048U);
  observed.bad_words=0;
  for(unsigned i=0;i<512;++i) if(p[i]!=0xffffffffU) ++observed.bad_words;
  return status==HAL_OK && observed.bad_words==0;
}
static bool program_word(void *ctx,unsigned offset,const uint8_t *data)
{
  (void)ctx;
  if(offset>4088U || offset%8U) return false;
  observed=(tt_flash_state){.operation=2,.address=TT_FLASH_START+offset,.bad_words=UINT32_MAX};
  observed.status=HAL_FLASH_Unlock();
  if(observed.status!=HAL_OK) return false;
  uint64_t word; memcpy(&word,data,sizeof word);
  HAL_StatusTypeDef status=HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD,TT_FLASH_START+offset,word);
  observed.status=status; observed.error=HAL_FLASH_GetError();
  HAL_FLASH_Lock();
  observed.bad_words=memcmp((const void *)(TT_FLASH_START+offset),data,8)!=0;
  return status==HAL_OK && observed.bad_words==0;
}
tt_storage tt_internal_storage(void)
{ return (tt_storage){0,read_record,erase_page,program_word}; }
