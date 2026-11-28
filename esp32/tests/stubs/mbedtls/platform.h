// stub: mbedTLS 3.x platform.h as ESP-IDF 5 builds it (MBEDTLS_PLATFORM_MEMORY, no fixed
// calloc/free macros). -DSTUB_NO_MBEDTLS_PLATFORM_MEMORY checks the fallback.
#pragma once
#include <stddef.h>
#if !defined(STUB_NO_MBEDTLS_PLATFORM_MEMORY)
#define MBEDTLS_PLATFORM_MEMORY
int mbedtls_platform_set_calloc_free(void* (*calloc_func)(size_t, size_t), void (*free_func)(void*));
#endif
