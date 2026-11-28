#ifndef TT_WIRE_H
#define TT_WIRE_H
#include <stdarg.h>
int tt_wire_format(char *out,unsigned capacity,const char *format,va_list args);
int tt_wire_print(char *out,unsigned capacity,const char *format,...);
#endif
