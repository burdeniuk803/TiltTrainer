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
  bool pressed=ms>=3000U && ms<3150U;
  if(scenario==2 && ms>=5000U) {
    unsigned cycle=(ms-5000U)/5000U;
    unsigned phase=(ms-5000U)%5000U;
    unsigned offset=137U+(cycle*193U)%700U;
    pressed=phase>=offset && phase<offset+150U && cycle<50U;
  }
  if(scenario==3) {
    /* Short pulse, hold, rearm, repeated stable and rejected calibrations. */
    if(ms>=5000U && ms<5020U) pressed=true;
    if(ms>=7000U && ms<9000U) pressed=true;
    if(ms>=12000U && ms<12150U) pressed=true;
    if(ms>=30000U && ms<30150U) pressed=true;
    if(ms>=42000U && ms<42150U) pressed=true;
    if(ms>=60000U && ms<60150U) pressed=true;
    if(ms>=62000U && ms<62150U) pressed=true;
    if(ms>=80000U && ms<80150U) pressed=true;
  }
  pin_mode(base,pressed?OUTPUT_LOW:INPUT);
  if(scenario==3 || scenario==4 || scenario==5) {
    int x=0,y=0,z=16384,gyro=0;
    unsigned code=2048;
    if(ms>=15000U && ms<29000U) {
      unsigned i=(ms-15000U)/2000U;
      const int a[]={0,2845,-2845,8192,-8192,14189,-14189};
      const int b[]={16384,16135,16135,14189,14189,8192,8192};
      x=a[i];z=b[i];
    }
    if(ms>=31000U && ms<33000U) gyro=1310;
    if(ms>=34000U && ms<40000U) { y=8192;z=14189; }
    if(ms>=44000U && ms<54000U) {
      const unsigned codes[]={0,1024,2048,3072,4095}; code=codes[(ms-44000U)/2000U];
    }
    if(ms>=61000U && ms<64000U) z=19661;
    if(ms>=70000U && ms<72000U) gyro=1310;
    if(ms>=90000U && ms<104000U) {
      unsigned i=(ms-90000U)/2000U;
      const int a[]={0,2845,-2845,8192,-8192,14189,-14189};
      const int b[]={16384,16135,16135,14189,14189,8192,8192};
      y=a[i];z=b[i];
    }
    word(0x3b,x);word(0x3d,y);word(0x3f,z);word(0x41,0);word(0x43,gyro);word(0x45,0);word(0x47,0);
    pin_dac_write(adc,5.0f*(float)code/4095.0f);
  }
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
