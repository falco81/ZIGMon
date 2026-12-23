/* (1.1.5) ZIGMon radio, on the chip only (the HALs): the stack's high-water mark */
#ifndef ZR_MEM_H
#define ZR_MEM_H
#include <stdint.h>

/* (1.1.5) the stack's high-water mark: painted at boot below where the stack stands, then the untouched bytes counted */
#define ZR_STACK_PAINT 0xC5C5C5C5u
static inline void zr_stack_paint(uint32_t lo, uint32_t hi) {
  uint32_t sp;
  __asm volatile("mov %0, sp" : "=r"(sp));
  for (volatile uint32_t* p = (volatile uint32_t*)lo; (uint32_t)p + 256u < sp && (uint32_t)p < hi; p++) *p = ZR_STACK_PAINT;
}
static inline uint32_t zr_stack_untouched(uint32_t lo, uint32_t hi) {
  const volatile uint32_t* p = (const volatile uint32_t*)lo;
  while ((uint32_t)p < hi && *p == ZR_STACK_PAINT) p++;
  return (uint32_t)p - lo;
}

#endif
