#!/usr/bin/env python3
"""(gateway 1.14.0) A classic ESP32 with PSRAM, Bluetooth Classic and Wi-Fi (the M5Stack Core2) overflows its 128 KB
IRAM with the Arduino core's precompiled ESP-IDF: that build sets every CONFIG_SPIRAM_CACHE_LIB*_IN_IRAM option, so
most of libc is linked into IRAM (ESP-IDF components/newlib/src/libc.lf). Those options are performance choices -
without the PSRAM cache workaround all of libc is in flash - so this writes a copy of the core's sections.ld with
the optional groups (time, io, numparser, char, mem, str, rand, env, file, misc, jmp, math) in flash, as ldgen writes
it with those options off. The members the fragment always keeps in IRAM (memcpy, memset, memcmp, strcat, strcmp,
strlen, itoa) stay there. Usage: esp32_iram_ld.py <core sections.ld> <out dir>."""
import re
import sys

OPTIONAL = """
longjmp setjmp
abs div labs ldiv quorem
utoa atoi atol strtol strtoul
wcrtomb fwrite fvwrite wbuf wsetup fputwc wctomb_r ungetc makebuf fflush refill sccl
asctime asctime_r ctime ctime_r lcltime lcltime_r gmtime gmtime_r strftime mktime tzset_r tzset time gettzinfo
systimes month_lengths timelocal tzvars tzlock tzcalc_limits strptime
ctype_ toupper tolower toascii strupr bzero isalnum isalpha isascii isblank iscntrl isdigit isgraph islower isprint
ispunct isspace isupper
memccpy memchr memmove memrchr
strcasecmp strcasestr strchr strcoll strcpy strcspn strdup strdup_r strlcat strlcpy strlwr strncasecmp strncat
strncmp strncpy strndup strndup_r strnlen strrchr strsep strspn strstr strtok_r
srand rand rand_r
environ envlock getenv_r
lock isatty creat fclose open close read rshift sbrk stdio syssbrk sysclose sysopen sysread syswrite impure fwalk
findfp
raise system
""".split()
LIBM = ['s_fpclassify', 'sf_nan']
ALWAYS = ['itoa', 'memcmp', 'memcpy', 'memset', 'strcat', 'strcmp', 'strlen']


def members():
    return [('libc.a', 'libc_a-' + m) for m in OPTIONAL] + [('libm.a', 'libm_a-' + m) for m in LIBM]


def patch(text):
    """The text with the optional members' own lines gone (their code out of .iram0.text, their constants out of
    .dram0.data: both back to flash) and their names out of every EXCLUDE_FILE list; (text, moved)."""
    moved = []
    for lib, m in members():
        line = re.compile(r'\n \*' + re.escape(lib) + ':' + re.escape(m) + r'\.\*\([^\n]*\)')
        new, n = line.subn('', text)
        if n:
            moved.append(m)
            text = new
    names = {'*%s:%s.*' % (lib, m) for lib, m in members()}

    def strip(mt):
        kept = [t for t in mt.group(1).split() if t not in names]
        return 'EXCLUDE_FILE(%s)' % ' '.join(kept)
    text = re.sub(r'EXCLUDE_FILE\(([^)]*)\)', strip, text)
    return text, moved


def main(argv):
    if len(argv) != 2:
        print(__doc__)
        return 2
    src, out = argv
    text = open(src).read()
    new, moved = patch(text)
    for m in ALWAYS:
        if '*libc.a:libc_a-%s.*(' % m not in new:
            print('libc_a-%s left IRAM: refused' % m)
            return 1
    if not moved:
        print('nothing moved: is this the classic ESP32 sections.ld with the PSRAM workaround?')
        return 1
    import os
    os.makedirs(out, exist_ok=True)
    open(os.path.join(out, 'sections.ld'), 'w').write(new)
    print('sections.ld: %d libc members to flash' % len(moved))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
