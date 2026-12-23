#!/usr/bin/env python3
"""Verify that the -D defines in Android.mk actually reach the compiler intact.

This exists because of a real failure: with `-DLOG_TAG=\\"JXP-Renderer\\"` the
quotes are eaten by the shell, the macro becomes an unquoted identifier, and
the NDK build dies with `'JXP' undeclared`. The correct spelling is three
backslashes, and that is what this script checks — end to end, by pushing the
real line through make -> shell -> cc exactly like ndk-build does.
"""
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
NATIVE = os.path.abspath(os.path.join(HERE, '..', 'native'))
MK = os.path.join(NATIVE, 'Android.mk')

MACROT = r'''
#include <stdio.h>
int main(void) {
#ifdef LOG_TAG
    printf("LOG_TAG=[%s]\n", LOG_TAG);
#else
    printf("LOG_TAG undefined\n");
#endif
#ifdef JXP_MODULE_DIR
    printf("JXP_MODULE_DIR=[%s]\n", JXP_MODULE_DIR);
#else
    printf("JXP_MODULE_DIR undefined\n");
#endif
    return 0;
}
'''


def main():
    if not os.path.exists(MK):
        print('ERROR: %s not found' % MK)
        return 1
    src = open(MK).read()

    # Every -D define that must carry a string literal.
    wanted = {'LOG_TAG': 'JXP-Renderer', 'JXP_MODULE_DIR': '/data/adb/modules/jxp_renderer'}
    found = {}
    for line in src.split('\n'):
        if 'LOCAL_CFLAGS' not in line:
            continue
        for m in re.finditer(r'-D([A-Za-z_][A-Za-z0-9_]*)=(\S+)', line):
            if m.group(1) in wanted:
                found[m.group(1)] = line.strip()

    problems = []
    for name in wanted:
        if name not in found:
            problems.append('%s is not defined in any LOCAL_CFLAGS line' % name)

    with tempfile.TemporaryDirectory() as td:
        csrc = os.path.join(td, 'macrot.c')
        cbin = os.path.join(td, 'macrot')
        open(csrc, 'w').write(MACROT)

        for name, expect in wanted.items():
            if name not in found:
                continue
            mkf = os.path.join(td, name + '.mk')
            open(mkf, 'w').write(found[name] + '\nall:\n\t@echo "$(LOCAL_CFLAGS)"\n')
            printed = subprocess.run(['make', '-f', mkf], capture_output=True, text=True).stdout.strip()
            cc = subprocess.run('cc -std=c11 ' + printed + ' ' + csrc + ' -o ' + cbin,
                                shell=True, capture_output=True, text=True)
            if cc.returncode != 0:
                problems.append('%s: compiler rejected the flags (%s)'
                                % (name, cc.stderr.strip().split('\n')[0]))
                continue
            out = subprocess.run([cbin], capture_output=True, text=True).stdout
            if '%s=[%s]' % (name, expect) in out:
                print('OK   %-15s -> %s' % (name, out.strip().replace('\n', '  ')))
            else:
                problems.append('%s: expected [%s], got %r' % (name, expect, out.strip()))

    if problems:
        print()
        for p in problems:
            print('ERROR: ' + p)
        print('\nThe define needs THREE backslashes before each quote in Android.mk.')
        return 1
    print('\nAll -D defines reach the preprocessor intact.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
