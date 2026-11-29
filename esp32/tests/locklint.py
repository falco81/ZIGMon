"""(1.3.0) A task that deletes itself while a scoped lock of its own is still alive never gives the lock back:
FreeRTOS does not release a deleted task's mutex, so every later Guard waits forever (an SLZB-06Mg26U froze, web
and all, after "Check GitHub" on the EFR32 page). For every vTaskDelete( in the sketch, the statements before it in
each enclosing block (closed inner blocks taken out) must not declare a Guard, Lock or Hold."""
import re, sys
from pathlib import Path

LOCK = re.compile(r'\b(?:Guard|Lock|Hold)\s+[A-Za-z_]\w*\s*;')
INNER = re.compile(r'\{[^{}]*\}')


def blank(src):
    src = re.sub(r'"(?:\\.|[^"\\\n])*"', lambda m: '"' + ' ' * (len(m.group(0)) - 2) + '"', src)
    src = re.sub(r'//[^\n]*', lambda m: ' ' * len(m.group(0)), src)
    return re.sub(r'/\*.*?\*/', lambda m: re.sub(r'[^\n]', ' ', m.group(0)), src, flags=re.S)


def leaks(src):
    out = []
    for m in re.finditer(r'\bvTaskDelete\s*\(', src):
        depth, i = 0, m.start()
        held = None
        while i > 0:
            i -= 1
            if src[i] == '}':
                depth += 1
            elif src[i] == '{':
                if depth:
                    depth -= 1
                    continue
                before = src[i + 1:m.start()]
                while INNER.search(before):
                    before = INNER.sub(' ', before)
                if LOCK.search(before):
                    held = src.count('\n', 0, i) + 1
                    break
                if src.rfind('\n', 0, i) + 1 == i or src[src.rfind('\n', 0, i) + 1] not in ' \t':
                    break          # the function's own body (a definition starts at column 0)
        if held:
            out.append((src.count('\n', 0, m.start()) + 1, held))
    return out


if __name__ == '__main__':
    if sys.argv[1] == '--selftest':
        bad = 'void task(void*) {\n  if (x) {\n    job();\n    Guard gd;\n    g.a = 0;\n    vTaskDelete(nullptr);\n  }\n}\n'
        good = 'void task(void*) {\n  if (x) {\n    job();\n    { Guard gd; g.a = 0; }\n    vTaskDelete(nullptr);\n  }\n}\n'
        top = 'void task(void*) {\n  Guard gd;\n  {\n    vTaskDelete(nullptr);\n  }\n}\n'
        assert leaks(blank(bad)) == [(6, 2)], leaks(blank(bad))
        assert leaks(blank(good)) == [], leaks(blank(good))
        assert leaks(blank(top)) == [(4, 1)], leaks(blank(top))
        print('lock-leak lint: its own cases')
        sys.exit(0)
    bad = []
    for f in sorted(Path(sys.argv[1]).glob('*.cpp')):
        for ln, at in leaks(blank(f.read_text(errors='replace'))):
            bad.append('%s:%d: vTaskDelete while the lock taken in the block at line %d is held' % (f.name, ln, at))
    for b in bad:
        print('LOCK LEAK', b)
    if not bad:
        print('no task deletes itself holding a lock (%d files)' % len(list(Path(sys.argv[1]).glob('*.cpp'))))
    sys.exit(1 if bad else 0)
