#include "wire.h"
#include <stdbool.h>
#include <stdint.h>
/* The wire protocol uses integers and strings only. Avoid newlib's general
 * formatter on a 32 KiB part; no floating point formatting or allocation. */
int tt_wire_format(char *out,unsigned capacity,const char *format,va_list args)
{
  unsigned used=0;
  while(*format) {
    if(*format!='%') { if(used+1<capacity) out[used]=*format; ++used; ++format; continue; }
    ++format; unsigned width=0;
    while(*format>='0' && *format<='9') width=width*10U+(unsigned)(*format++-'0');
    bool wide=*format=='l'; if(wide) ++format;
    char code=*format++;
    if(code=='s') {
      const char *s=va_arg(args,const char *);
      while(*s) { if(used+1<capacity) out[used]=*s; ++used; ++s; }
    } else {
      uint32_t v; bool negative=false;
      if(code=='d') { int32_t n=wide?va_arg(args,long):va_arg(args,int); negative=n<0; v=negative?0U-(uint32_t)n:(uint32_t)n; }
      else v=wide?va_arg(args,unsigned long):va_arg(args,unsigned);
      char digits[12]; unsigned n=0,radix=code=='X'?16:10;
      do { digits[n++]="0123456789ABCDEF"[v%radix]; v/=radix; } while(v);
      while(n<width && n<sizeof digits) digits[n++]='0';
      if(negative) { if(used+1<capacity) out[used]='-'; ++used; }
      while(n) { if(used+1<capacity) out[used]=digits[n-1]; ++used; --n; }
    }
  }
  if(capacity) out[used<capacity?used:capacity-1]=0;
  return (int)used;
}
int tt_wire_print(char *out,unsigned capacity,const char *format,...)
{
  va_list args; va_start(args,format); int n=tt_wire_format(out,capacity,format,args); va_end(args); return n;
}
