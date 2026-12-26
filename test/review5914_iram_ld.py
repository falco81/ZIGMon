"""(gateway 1.14.0, M5Stack Core2) tools/esp32_iram_ld.py: the classic ESP32's sections.ld with libc's optional
groups out of IRAM and into flash, the always-IRAM members (memcpy, memset, ...) left where they are."""
import importlib.util, pathlib, sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location('esp32_iram_ld', ROOT / 'tools' / 'esp32_iram_ld.py')
mod = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mod)
fails = []


def check(cond, what):
    print(('ok    ' if cond else 'FAIL  ') + what)
    if not cond:
        fails.append(what)


SAMPLE = """SECTIONS
{
  .iram0.text :
  {
 *libc.a:libc_a-memcpy.*(.literal .literal.* .text .text.*)
 *libc.a:libc_a-mktime.*(.literal .literal.* .text .text.*)
 *libc.a:libc_a-strncpy.*(.literal .literal.* .text .text.*)
 *libm.a:libm_a-sf_nan.*(.literal .literal.* .text .text.*)
 *libfoo.a:bar.*(.literal .text)
  }
  .dram0.data :
  {
 *libc.a:libc_a-mktime.*(.rodata .rodata.*)
 *libc.a:libc_a-memcpy.*(.rodata .rodata.*)
  }
  .flash.text :
  {
 *(EXCLUDE_FILE(*libxtensa.a *libc.a:libc_a-memcpy.* *libc.a:libc_a-mktime.* *libc.a:libc_a-strncpy.* *libm.a:libm_a-sf_nan.*) .literal)
  }
}
"""
new, moved = mod.patch(SAMPLE)
iram = new[new.index('.iram0.text'):new.index('.dram0.data')]
flash = new[new.index('.flash.text'):]
check(sorted(moved) == ['libc_a-mktime', 'libc_a-strncpy', 'libm_a-sf_nan'], 'what moved: %r' % moved)
check('libc_a-memcpy.*(' in iram and 'libc_a-memcpy.*' in flash, 'memcpy stays in IRAM (and excluded from flash)')
dram = new[new.index('.dram0.data'):new.index('.flash.text')]
check('libc_a-mktime' not in dram and '\n(' not in new and 'libc_a-memcpy.*(.rodata' in dram,
      'its constants: the whole line out of .dram0.data, no bare "(..." left behind')
check('libc_a-mktime' not in iram and 'libc_a-mktime' not in flash, 'mktime: out of IRAM and no longer excluded from flash')
check('*libfoo.a:bar.*' in iram and '*libxtensa.a' in flash, 'other placements untouched')
check(set(mod.ALWAYS).isdisjoint(mod.OPTIONAL), 'no always-IRAM member is in the optional groups')
core = pathlib.Path('/root/.cache/zigmon-fw/data/packages/esp32/tools/esp32-libs/3.3.13/ld/sections.ld')
if core.exists():
    n, m = mod.patch(core.read_text())
    check(len(m) > 80 and all('*libc.a:libc_a-%s.*(' % a in n for a in mod.ALWAYS),
          'the core\'s sections.ld: %d members moved, the always-IRAM ones kept' % len(m))

print()
if fails:
    print('%d failed' % len(fails))
    sys.exit(1)
print('all good')
