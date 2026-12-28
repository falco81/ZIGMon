// (Pico) Mbed TLS on the RP2350: the default configuration plus what the gateway relies on (as the ESP32 core's
// ESP-IDF configuration has it), entropy from the RP2350's TRNG (pico_rand), no file system or sockets.
#pragma once
#undef MBEDTLS_NET_C
#undef MBEDTLS_TIMING_C
#undef MBEDTLS_FS_IO
#undef MBEDTLS_PSA_ITS_FILE_C
#undef MBEDTLS_PSA_CRYPTO_STORAGE_C
#define MBEDTLS_NO_PLATFORM_ENTROPY
#define MBEDTLS_ENTROPY_HARDWARE_ALT
#define MBEDTLS_PLATFORM_MEMORY          // the allocator hook (core_memdiag)
#undef MBEDTLS_SELF_TEST
#define MBEDTLS_SSL_IN_CONTENT_LEN 16384
#define MBEDTLS_SSL_OUT_CONTENT_LEN 4096
#define MBEDTLS_PLATFORM_MS_TIME_ALT     // mbedtls_ms_time(): the RP2350's microsecond timer (pico_platform.cpp)
