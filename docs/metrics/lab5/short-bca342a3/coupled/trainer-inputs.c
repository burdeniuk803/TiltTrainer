#include "wokwi-api.h"
/* Input fixture only: never reads or changes the trainer's internal state. */
static pin_t base,adc;
static timer_t clock;
static uint32_t scenario,frame,reg;
static bool pointer_next;
static uint8_t registers[128];
static void word(unsigned address,int value)
{
  registers[address]=(uint8_t)((unsigned)value>>8);
  registers[address+1]=(uint8_t)value;
}
static bool connect(void *context,uint32_t address,bool read)
{
  (void)context;(void)address;
  if(frame>=10400U && frame<10490U) return false;
  if(scenario==4 && frame<200U) return false;
  if(scenario==5 && (frame/500U)%4U==2U) return false;
  pointer_next=!read;return true;
}
static uint8_t read_byte(void *context) { (void)context;return registers[reg++&127U]; }
static bool write_byte(void *context,uint8_t value)
{
  (void)context;
  if(pointer_next) { reg=value;pointer_next=false; }
  else { registers[reg++&127U]=value; }
  return true;
}
static void update(void *context)
{
  (void)context;
  unsigned ms=frame++*10U;
  /* BASE includes electrical bounce, a second press inside calibration, and
     a later two-second hold followed by a fresh, accepted press. */
  bool pressed=(ms>=3000 && ms<3010) || (ms>=3020 && ms<3030) ||
               (ms>=3040 && ms<3170) || (ms>=3450 && ms<3600) ||
               (ms>=6000 && ms<8000) || (ms>=8500 && ms<8650) || (ms>=106500 && ms<106650);
  pin_mode(base,pressed?OUTPUT_LOW:INPUT);
  unsigned code=2048;
  if (ms>=3100 && ms<3400) code=0;
  if (ms>=3400 && ms<3700) code=1024;
  if (ms>=3700 && ms<3950) code=3072;
  unsigned phase=ms>=12000 ? (ms-12000)%3000 : 0;
  int x=0,z=16384;
  if (ms>=12000 && ms<102000 &&
      ((phase>=200 && phase<240) || (phase>=1000 && phase<2000))) {
      x=8192;z=14189;
  }
  word(0x3b,x);word(0x3d,0);word(0x3f,z);word(0x41,0);
  word(0x43,0);word(0x45,0);word(0x47,0);
  pin_dac_write(adc,5.0f*(float)code/4095.0f);
}
void chip_init(void)
{
  scenario=attr_read(attr_init("scenario",1));
  base=pin_init("BASE",INPUT);adc=pin_init("ADC",ANALOG);
  if(scenario==3 || scenario==4 || scenario==5) {
    pin_t scl=pin_init("SCL",INPUT_PULLUP),sda=pin_init("SDA",INPUT_PULLUP);
    registers[0x75]=0x68; word(0x3f,16384);
    const i2c_config_t bus={.address=0x68,.scl=scl,.sda=sda,.connect=connect,.read=read_byte,.write=write_byte};
    i2c_init(&bus);pin_dac_write(adc,5.0f*2048.0f/4095.0f);
  }
  const timer_config_t timer={.callback=update};clock=timer_init(&timer);timer_start(clock,10000,true);
}
