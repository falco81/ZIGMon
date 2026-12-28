"""(Pico) Stage the gateway's platform library for arduino-pico: esp32/pico/ZigmonPico plus Mbed TLS.

    python3 stage.py <ZigmonPico dir> <mbedtls source dir> <out dir>

Arduino compiles a library's src/ recursively and puts src/ on the include path, so Mbed TLS goes in as
src/mbedtls/*.h, src/psa/*.h (its public headers) and src/mbedtls_lib/*.c (+ its private headers). Its configuration
is Mbed TLS's default with ZigmonPico's zgw_pico_mbedtls.h included at the end of mbedtls_config.h.
"""
import os
import shutil
import sys


def stage(lib, mb, out):
    if os.path.exists(out):
        shutil.rmtree(out)
    shutil.copytree(lib, out)
    src = os.path.join(out, "src")
    for sub in ("mbedtls", "psa"):
        shutil.copytree(os.path.join(mb, "include", sub), os.path.join(src, sub))
    dst = os.path.join(src, "mbedtls_lib")
    os.makedirs(dst)
    for name in sorted(os.listdir(os.path.join(mb, "library"))):
        if name.endswith((".c", ".h")):
            shutil.copy2(os.path.join(mb, "library", name), dst)
    cfg = os.path.join(src, "mbedtls", "mbedtls_config.h")
    with open(cfg, "a", encoding="utf-8") as f:
        f.write('\n/* ZIGMon (Pico): the platform\'s additions */\n#include "zgw_pico_mbedtls.h"\n')
    shutil.copy2(os.path.join(mb, "LICENSE"), os.path.join(out, "MBEDTLS-LICENSE"))


if __name__ == "__main__":
    stage(*sys.argv[1:4])
