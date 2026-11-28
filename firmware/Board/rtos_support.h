#ifndef TT_RTOS_SUPPORT_H
#define TT_RTOS_SUPPORT_H
#include <stdint.h>
extern volatile unsigned tt_os_running;
void tt_trace_init(void);
void tt_trace_code(unsigned code);
void tt_task_identity(unsigned code, void *handle);
void tt_fatal(const char *reason);
#endif
