/* (Pi) The program built on a newer glibc (2.38+, C23's strtol/scanf names) runs on Raspberry Pi OS Bookworm's 2.36:
   these forward C23's names to the C99 ones every glibc since 2.7 has. Compiled as plain C99, where glibc does not
   redirect strtol/sscanf to the C23 names, so these call the old ones. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

long __isoc23_strtol(const char* s, char** e, int b) { return strtol(s, e, b); }
long long __isoc23_strtoll(const char* s, char** e, int b) { return strtoll(s, e, b); }
unsigned long __isoc23_strtoul(const char* s, char** e, int b) { return strtoul(s, e, b); }
unsigned long long __isoc23_strtoull(const char* s, char** e, int b) { return strtoull(s, e, b); }
int __isoc23_sscanf(const char* s, const char* f, ...) {
  va_list ap;
  va_start(ap, f);
  int r = vsscanf(s, f, ap);
  va_end(ap);
  return r;
}
int __isoc23_fscanf(FILE* fp, const char* f, ...) {
  va_list ap;
  va_start(ap, f);
  int r = vfscanf(fp, f, ap);
  va_end(ap);
  return r;
}
