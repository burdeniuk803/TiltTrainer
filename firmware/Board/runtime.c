#include "runtime.h"
#include "i2c_bus.h"
#include "main.h"
#include "mpu6050.h"
#include "timing.h"
#include "trainer.h"
#include "profile.h"
#include "wire.h"
#include "receiver.h"
#include "session.h"
#include "measure.h"
#include "flash_store.h"
#include "build_id.h"
#include <stdarg.h>
#include <stdbool.h>
#include <string.h>
extern I2C_HandleTypeDef hi2c1;
extern ADC_HandleTypeDef hadc1;
extern UART_HandleTypeDef huart2;
static tt_imu imu={&hi2c1,tt_bus_read,tt_bus_write,0x68};
enum { JOB_IMU,JOB_ADC,JOB_TELEMETRY,JOB_BUTTON,JOB_RETRY,JOB_TASKS };
static const char *names[]={"imu","adc","telemetry","button","retry"};
static tt_task tasks[JOB_TASKS];
static tt_stat loop_stat,command_stat,store_stat,button_latency,command_latency,work_stat,bus_stat;
static tt_button button;
static tt_trainer trainer;
static tt_journal journal;
static tt_session session;
static bool save_pending,quiet,stats_active,dump_active;
static unsigned fault_reads,stats_index,dump_slot;
static uint16_t adc;
static bool adc_ok;
static bool adc_calibrated,first_adc,first_imu;
static bool led_state;
static uint32_t busy_us,load_since,load_last,load_peak;
static uint32_t irq_before,irq_window;
static uint8_t tx[2048];
static unsigned tx_head;
static volatile unsigned tx_tail,tx_inflight;
static uint32_t tx_dropped,tx_peak;
/* ISR publishes data before head; main alone advances tail. */
static tt_receiver receiver;
static volatile uint32_t rx_overrun,base_edge_us,base_edges;
static char command[48];
static unsigned command_length;
static bool discard_line;
static uint32_t command_first,command_count,line_overflow;
static uint32_t observed_rx_loss;
static unsigned tx_free(void)
{ return (tx_tail+sizeof tx-tx_head-1U)%sizeof tx; }
static void log_line(const char *format,...)
{
  char line[256]; va_list args;
  va_start(args,format); int n=tt_wire_format(line,sizeof line,format,args); va_end(args);
  if(n<0) return;
  if((unsigned)n>=sizeof line || (unsigned)n>tx_free()) { ++tx_dropped; return; }
  for(int i=0;i<n;++i) { tx[tx_head]=(uint8_t)line[i]; tx_head=(tx_head+1U)%sizeof tx; }
  unsigned used=sizeof tx-1U-tx_free(); if(used>tx_peak) tx_peak=used;
}
void HAL_UART_TxCpltCallback(UART_HandleTypeDef *uart)
{
  if(uart!=&huart2) return;
  tx_tail=(tx_tail+tx_inflight)%sizeof tx; tx_inflight=0;
}
static void uart_service(void)
{
  if(!tx_inflight && tx_tail!=tx_head && huart2.gState==HAL_UART_STATE_READY) {
    uint32_t start=tt_active_begin();
    unsigned n=tx_head>tx_tail?tx_head-tx_tail:sizeof tx-tx_tail;
    tx_inflight=n;
    if(HAL_UART_Transmit_IT(&huart2,tx+tx_tail,(uint16_t)n)!=HAL_OK) tx_inflight=0;
    busy_us+=tt_active_end(start);
  }
}
void tt_uart_rx_irq(void)
{
  uint32_t flags=USART2->ISR;
  if(flags&USART_ISR_ORE) { ++rx_overrun; USART2->ICR=USART_ICR_ORECF; }
  if(flags&USART_ISR_RXNE_RXFNE) {
    uint8_t byte=(uint8_t)USART2->RDR;
    tt_receive_byte(&receiver,byte,tt_now_us());
  }
}
void tt_base_irq(void)
{
  if(EXTI->FPR1&1U) { base_edge_us=tt_now_us(); ++base_edges; EXTI->FPR1=1; }
  if(EXTI->RPR1&1U) EXTI->RPR1=1;
}
static void read_adc(void)
{
  GPIOA->BSRR=GPIO_PIN_4;
  if(!adc_calibrated) adc_calibrated=HAL_ADCEx_Calibration_Start(&hadc1)==HAL_OK;
  adc_ok=adc_calibrated && HAL_ADC_Start(&hadc1)==HAL_OK;
  if(adc_ok) adc_ok=HAL_ADC_PollForConversion(&hadc1,2)==HAL_OK;
  if(adc_ok) adc=(uint16_t)HAL_ADC_GetValue(&hadc1);
  HAL_ADC_Stop(&hadc1); GPIOA->BSRR=(uint32_t)GPIO_PIN_4<<16;
  tt_trainer_adc(&trainer,adc_ok,adc);
  if(adc_ok && !first_adc) { first_adc=true; log_line("FIRST device=ADC t_us=%lu\r\n",(unsigned long)tt_now_us()); }
}
static void report_event(uint32_t now)
{
  if(trainer.event==TT_NO_EVENT) return;
  log_line("EVENT t_us=%lu t_ms=%lu event=%s mode=%s reason=%s valid=%u\r\n",
    (unsigned long)tt_now_us(),(unsigned long)now,tt_event_name(trainer.event),
    tt_mode_name(trainer.mode),trainer.reason,(unsigned)trainer.valid);
  if(trainer.event==TT_CAL_OK) {
    if(session.calibrations<65535U) ++session.calibrations;
    save_pending=true;
    for(unsigned i=0;i<3;++i) session.base_mg[i]=(int16_t)(trainer.base[i]*1000.0f);
  }
  if(trainer.event==TT_POSITION_CHANGE && trainer.boundary.position==TT_OUTSIDE) {
    if(session.departures<65535U) ++session.departures;
    save_pending=true;
  }
  trainer.event=TT_NO_EVENT;
}
static void snapshot(void)
{
  session.time_ms=tt_millis(); session.adc=adc_ok?adc:65535U;
  if(trainer.valid) {
    uint16_t angle=(uint16_t)(trainer.angle*10.0f+0.5f);
    if(angle>session.peak_ddeg) session.peak_ddeg=angle;
  }
}
static void telemetry(uint32_t now)
{
  if(quiet) return;
  char angle[16]="NA",limit[16]="NA";
  if(trainer.valid) { unsigned v=(unsigned)(trainer.angle*10.0f+0.5f); tt_wire_print(angle,sizeof angle,"%u.%u",v/10,v%10); }
  if(trainer.adc_valid) { unsigned v=(unsigned)(trainer.limit*10.0f+0.5f); tt_wire_print(limit,sizeof limit,"%u.%u",v/10,v%10); }
  log_line("DATA t_ms=%lu mode=%s valid=%u angle_deg=%s limit_deg=%s state=%s adc=%u\r\n",
    (unsigned long)now,tt_mode_name(trainer.mode),(unsigned)trainer.valid,angle,limit,
    trainer.valid?(trainer.boundary.position==TT_OUTSIDE?"OUTSIDE":"WITHIN"):"NA",adc);
}
static void stat_line(const char *name,const tt_stat *s)
{
  log_line("STAT name=%s n=%lu duration=UNAVAILABLE resolution_us=1000\r\n",name,(unsigned long)s->count);
}
static void clock_line(void)
{
  uint32_t tick=HAL_GetTick();
  log_line("CLOCK now_us=%lu app_ms=%lu hal_ms=%lu resolution_us=1000 masked_ticks=UNKNOWN\r\n",
    (unsigned long)(tick*1000U),(unsigned long)tick,(unsigned long)tick);
}
static void flash_line(void)
{
  const tt_flash_state *f=tt_flash_diagnostics();
  log_line("FLASH op=%lu hal=%lu error=%lu address=%lu bad_words=%lu\r\n",
    (unsigned long)f->operation,(unsigned long)f->status,(unsigned long)f->error,
    (unsigned long)f->address,(unsigned long)f->bad_words);
}
static void report_stats(void)
{
  if(!stats_active || tx_free()<512) return;
  unsigned i=stats_index++;
  if(i<JOB_TASKS*2U) {
    tt_task *t=&tasks[i/2];
    if(i%2U==0) stat_line(names[i/2],&t->duration);
    else log_line("SCHED name=%s skip=%lu late=%lu timing=QUANTIZED resolution_us=1000\r\n",
      names[i/2],(unsigned long)t->skipped,(unsigned long)t->late);
  } else switch(i-JOB_TASKS*2U) {
    case 0: stat_line("loop",&loop_stat); break;
    case 1: stat_line("command",&command_stat); break;
    case 2: stat_line("storage",&store_stat); break;
    case 3: stat_line("button_latency",&button_latency); break;
    case 4: stat_line("command_latency",&command_latency); break;
    case 5: stat_line("work",&work_stat); break;
    case 6: log_line("RESOURCE stack_used=%u stack_reserve=2048 heap_peak=%u cpu=UNAVAILABLE\r\n",
      tt_stack_used(),tt_heap_peak()); break;
    case 7: log_line("IO rx_overflow=%lu rx_overrun=%lu line_overflow=%lu tx_drop=%lu tx_peak=%lu commands=%lu edges=%lu\r\n",
      (unsigned long)receiver.dropped,(unsigned long)rx_overrun,
      (unsigned long)line_overflow,(unsigned long)tx_dropped,(unsigned long)tx_peak,
      (unsigned long)command_count,(unsigned long)base_edges); break;
    case 8: stat_line("imu_transport",&bus_stat); break;
    case 9: clock_line(); break;
    case 10: flash_line(); break;
    default: log_line("STATS_END t_us=%lu build=%s\r\n",(unsigned long)tt_now_us(),TT_BUILD_ID); stats_active=false;
  }
}
static bool argument(const char *prefix,unsigned maximum,unsigned *out)
{
  size_t n=strlen(prefix); if(strncmp(command,prefix,n)) return false;
  unsigned v=0; const char *p=command+n;
  if(!*p) return false;
  while(*p) {
    if(*p<'0' || *p>'9' || v>maximum/10U) return false;
    v=v*10U+(unsigned)(*p++-'0'); if(v>maximum) return false;
  }
  *out=v; return true;
}
static void execute_command(uint32_t received)
{
  uint32_t started=tt_active_begin(); unsigned value;
  ++command_count; tt_stat_add(&command_latency,started-received);
  log_line("ACK n=%lu rx_us=%lu start_us=%lu resolution_us=1000 cmd=%s\r\n",(unsigned long)command_count,
    (unsigned long)received,(unsigned long)started,command);
  if(!strcmp(command,"STATS")) { stats_index=0; stats_active=true; }
  else if(!strcmp(command,"CLOCK")) clock_line();
  else if(!strcmp(command,"FLASH")) flash_line();
  else if(!strcmp(command,"SAVE")) save_pending=true;
  else if(!strcmp(command,"LAST")) {
    log_line("LAST found=%u seq=%lu time_ms=%lu base_mg=%d,%d,%d adc=%u peak_ddeg=%u departures=%u calibrations=%u invalid=%u\r\n",
      journal.found,(unsigned long)journal.latest.sequence,(unsigned long)journal.latest.time_ms,
      journal.latest.base_mg[0],journal.latest.base_mg[1],journal.latest.base_mg[2],journal.latest.adc,
      journal.latest.peak_ddeg,journal.latest.departures,journal.latest.calibrations,journal.latest.invalid);
  } else if(!strcmp(command,"DUMP")) { dump_active=true; dump_slot=0; }
  else if(!strcmp(command,"CHECK")) {
    if(journal.busy) log_line("CHECK BUSY\r\n");
    else { tt_journal_open(&journal,tt_internal_storage()); log_line("CHECK valid=%u damaged=%u seq=%lu\r\n",journal.valid,journal.damaged,(unsigned long)journal.latest.sequence); }
  } else if(!strcmp(command,"FAULT") || !strcmp(command,"f")) fault_reads=3;
  else if(!strcmp(command,"RESET") || !strcmp(command,"r")) NVIC_SystemReset();
  else if(argument("PERIOD ",100,&value) && value>=1) tasks[JOB_IMU].period=value*1000U;
  else if(argument("WORK ",50000,&value)) log_line("WORK status=UNAVAILABLE reason=coarse_clock\r\n");
  else if(argument("QUIET ",1,&value)) quiet=value!=0;
  else if(!strcmp(command,"HELP")) log_line("HELP STATS CLOCK FLASH SAVE LAST CHECK DUMP FAULT RESET PERIOD 1..100 WORK 0..50000 QUIET 0|1\r\n");
  else log_line("ERROR unknown_command\r\n");
  uint32_t duration=tt_active_end(started); tt_stat_add(&command_stat,duration); busy_us+=duration;
}
static void receive_commands(void)
{
  uint32_t losses=receiver.dropped+rx_overrun;
  if(losses!=observed_rx_loss) {
    observed_rx_loss=losses; discard_line=true; command_length=0;
  }
  for(unsigned i=0;i<16;++i) {
    uint8_t c; uint32_t stamp;
    if(!tt_take_byte(&receiver,&c,&stamp)) break;
    if(c=='\r') continue;
    if(c=='\n') {
      if(discard_line) { ++line_overflow; discard_line=false; }
      else if(command_length) { command[command_length]=0; execute_command(command_first); }
      command_length=0; return;
    }
    if(!command_length) command_first=stamp;
    if(command_length==sizeof command-1U || c<32 || c>126) discard_line=true;
    else if(!discard_line) command[command_length++]=(char)c;
  }
}
void tt_board_start(void)
{
  log_line("BOOT product=TiltTrainer lab=3 build=%s core_hz=%lu timer=HAL_tick_1ms timing_resolution_us=1000\r\n",TT_BUILD_ID,(unsigned long)SystemCoreClock);
  tt_trainer_init(&trainer);
  HAL_Delay(100); /* Sensor power-on settling, never storage emulation. */
  HAL_NVIC_SetPriority(USART2_IRQn,1,0); HAL_NVIC_EnableIRQ(USART2_IRQn);
  SET_BIT(USART2->CR1,USART_CR1_RXNEIE_RXFNEIE);
  GPIO_InitTypeDef pin={.Pin=GPIO_PIN_0,.Mode=GPIO_MODE_IT_RISING_FALLING,.Pull=GPIO_PULLUP};
  HAL_GPIO_Init(GPIOB,&pin); HAL_NVIC_SetPriority(EXTI0_1_IRQn,1,0); HAL_NVIC_EnableIRQ(EXTI0_1_IRQn);
  pin.Pin=GPIO_PIN_1; pin.Mode=GPIO_MODE_OUTPUT_PP; pin.Pull=GPIO_NOPULL; HAL_GPIO_Init(GPIOB,&pin);
  pin.Pin=GPIO_PIN_7; HAL_GPIO_Init(GPIOA,&pin);
  read_adc();
  uint8_t id=0; tt_io_result status=tt_imu_start(&imu,&id); tt_sensor_start_result(&trainer,status);
  tt_journal_open(&journal,tt_internal_storage());
  uint32_t now=tt_now_us();
  const uint32_t periods[]={20000,100000,200000,1000,1000000};
  const uint32_t deadlines[]={20000,100000,250000,5000,1000000};
  for(unsigned i=0;i<JOB_TASKS;++i) tasks[i]=(tt_task){.period=periods[i],.deadline=deadlines[i],.release=now};
  load_since=now; irq_before=tt_background_irq_us(); tt_button_init(&button,tt_millis());
  log_line("SELFTEST t_us=%lu imu=%s id=0x%02X adc_ok=%u adc=%u journal_found=%u damaged=%u\r\n",
    (unsigned long)now,tt_io_name(status),id,adc_ok,adc,journal.found,journal.damaged);
  log_line("READY mode=%s commands=HELP ready_us=%lu\r\n",tt_mode_name(trainer.mode),(unsigned long)now);
  trainer.event=TT_NO_EVENT;
}
static void finish(unsigned task,uint32_t start)
{ uint32_t duration=tt_active_end(start); tt_task_done(&tasks[task],start,start+duration); busy_us+=duration; }
void tt_board_poll(void)
{
  uint32_t loop_start=tt_now_us(),now_ms,start;
  uart_service(); receive_commands();
  now_ms=tt_millis();
  start=tt_now_us();
  if(tt_task_due(&tasks[JOB_BUTTON],start)) {
    start=tt_active_begin();
    tt_trainer_tick(&trainer,now_ms); report_event(now_ms);
    if(tt_button_update(&button,HAL_GPIO_ReadPin(GPIOB,GPIO_PIN_0)==GPIO_PIN_RESET,now_ms)) {
      uint32_t accepted=tt_now_us(); GPIOB->BSRR=GPIO_PIN_1;
      tt_stat_add(&button_latency,accepted-base_edge_us);
      log_line("BUTTON edge_us=%lu accepted_us=%lu resolution_us=1000\r\n",(unsigned long)base_edge_us,(unsigned long)accepted);
      tt_request_base(&trainer,now_ms); GPIOB->BSRR=(uint32_t)GPIO_PIN_1<<16; report_event(now_ms);
    }
    finish(JOB_BUTTON,start);
  }
  start=tt_now_us();
  if(tt_task_due(&tasks[JOB_RETRY],start)) {
    start=tt_active_begin();
    if(trainer.mode==TT_SENSOR_ERROR) {
      uint8_t id=0; tt_io_result status=tt_imu_start(&imu,&id);
      log_line("RETRY t_us=%lu status=%s\r\n",(unsigned long)tt_now_us(),tt_io_name(status));
      if(status==TT_IO_OK) tt_sensor_start_result(&trainer,status);
    }
    finish(JOB_RETRY,start);
  }
  start=tt_now_us();
  if(tt_task_due(&tasks[JOB_IMU],start)) {
    start=tt_active_begin();
    if(trainer.mode!=TT_SENSOR_ERROR) {
      tt_sample sample; uint32_t bus_start=tt_now_us(); GPIOA->BSRR=GPIO_PIN_6;
      if(fault_reads) { --fault_reads; imu.address=0x69; }
      tt_io_result status=tt_imu_read(&imu,&sample); imu.address=0x68;
      GPIOA->BSRR=(uint32_t)GPIO_PIN_6<<16;
      tt_stat_add(&bus_stat,tt_now_us()-bus_start);
      if(status==TT_IO_OK && !first_imu) { first_imu=true; log_line("FIRST device=MPU6050 t_us=%lu\r\n",(unsigned long)tt_now_us()); }
      tt_mode previous=trainer.mode; tt_trainer_sample(&trainer,&sample,status,tt_millis());
      if(status!=TT_IO_OK && session.invalid<65535U) ++session.invalid;
      if(previous!=TT_SENSOR_ERROR && trainer.mode==TT_SENSOR_ERROR) tasks[JOB_RETRY].release=tt_now_us();
      snapshot(); report_event(tt_millis());
    }
    finish(JOB_IMU,start);
  }
  start=tt_now_us();
  if(tt_task_due(&tasks[JOB_ADC],start)) { start=tt_active_begin(); read_adc(); finish(JOB_ADC,start); }
  bool next_led=tt_led(&trainer);
  if(next_led!=led_state) {
    start=tt_active_begin(); HAL_GPIO_WritePin(GPIOA,GPIO_PIN_5,next_led?GPIO_PIN_SET:GPIO_PIN_RESET);
    led_state=next_led; busy_us+=tt_active_end(start);
  }
  start=tt_now_us();
  if(tt_task_due(&tasks[JOB_TELEMETRY],start)) { start=tt_active_begin(); telemetry(tt_millis()); finish(JOB_TELEMETRY,start); }
  if(save_pending && !journal.busy) { start=tt_active_begin(); snapshot(); tt_journal_save(&journal,&session); save_pending=false; busy_us+=tt_active_end(start); }
  if(journal.busy) {
    start=tt_active_begin(); GPIOA->BSRR=GPIO_PIN_7; tt_journal_step(&journal); GPIOA->BSRR=(uint32_t)GPIO_PIN_7<<16;
    uint32_t duration=tt_active_end(start),end=start+duration; tt_stat_add(&store_stat,duration); busy_us+=duration;
    if(!journal.busy) {
      start=tt_active_begin();
      log_line("STORE t_us=%lu result=%s seq=%lu resolution_us=1000\r\n",(unsigned long)end,journal.failed?"ERROR":"OK",(unsigned long)journal.latest.sequence);
      busy_us+=tt_active_end(start);
    }
  }
  if(dump_active && tx_free()>512) {
    start=tt_active_begin();
    if(dump_slot==102) { dump_active=false; log_line("DUMP_END\r\n"); }
    else {
      unsigned slot=dump_slot++; uint8_t data[TT_RECORD_BYTES]; tt_session entry;
      journal.storage.read(journal.storage.context,slot/51*2048+slot%51*40,data,sizeof data);
      if(tt_decode(data,&entry)) log_line("RECORD slot=%u seq=%lu time_ms=%lu peak=%u departures=%u\r\n",slot,(unsigned long)entry.sequence,(unsigned long)entry.time_ms,entry.peak_ddeg,entry.departures);
    }
    busy_us+=tt_active_end(start);
  }
  if(stats_active && tx_free()>=512) { start=tt_active_begin(); report_stats(); busy_us+=tt_active_end(start); }
  uint32_t end=tt_now_us(); tt_stat_add(&loop_stat,end-loop_start);
  if(end-load_since>=1000000U) {
    uint32_t irq_now=tt_background_irq_us(); irq_window=irq_now-irq_before; irq_before=irq_now;
    load_last=(uint32_t)((uint64_t)(busy_us+irq_window)*1000U/(end-load_since));
    if(load_last>load_peak) load_peak=load_last;
    busy_us=0; load_since=end;
  }
}
