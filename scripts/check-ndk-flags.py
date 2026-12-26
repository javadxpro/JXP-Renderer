#!/usr/bin/env python3
"""Guard the NDK build against -D quoting problems.

History: `-DLOG_TAG=\\"JXP-Renderer\\"` in Android.mk failed inside ndk-build
with "'JXP' undeclared". The macro travels through four layers
(ndk-build -> make -> shell -> preprocessor) and the number of backslashes
needed differs between plain host make and ndk-build, so there is no portable
spelling. The project therefore keeps ALL string defines out of Android.mk:

  * JXP_MODULE_DIR is a plain #define in native/src/mgr/paths.h, still
    overridable by a caller that needs it (the host tests use -D on a plain
    gcc command line, where there are no extra layers).
  * LOG_TAG is unused; the shim logs through JXP_TAG in jxp_common.h.

This script enforces that, and additionally verifies that every LOCAL_SRC_FILES
entry exists, that they are all relative, and that the referenced version script
is present — the other mistakes that make ndk-build fail before any compiler
runs.
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
NATIVE = os.path.abspath(os.path.join(HERE, '..', 'native'))
MK = os.path.join(NATIVE, 'Android.mk')
PATHS = os.path.join(NATIVE, 'src', 'mgr', 'paths.h')


def main():
    problems = []
    notes = []

    if not os.path.exists(MK):
        print('ERROR: %s not found' % MK)
        return 1
    src = open(MK).read()

    # ---- 1. no string-valued -D defines anywhere -------------------------
    for line in src.split('\n'):
        if line.lstrip().startswith('#'):
            continue
        if 'LOCAL_CFLAGS' not in line:
            continue
        for m in re.finditer(r'-D([A-Za-z_][A-Za-z0-9_]*)=(\S+)', line):
            name, val = m.group(1), m.group(2)
            if '"' in val:
                problems.append(
                    'Android.mk passes a string literal via -D%s=%s. This does not '
                    'survive ndk-build quoting — put the default in a header instead '
                    '(see src/mgr/paths.h).' % (name, val))
            else:
                notes.append('Android.mk defines -D%s=%s (no quotes, fine)' % (name, val))

    # ---- 2. every listed source exists and is relative -------------------
    common = re.search(r'JXP_COMMON_SRC\s*:=\s*(.+)', src)
    common_val = common.group(1).replace('\\\n', ' ').replace('\\', ' ') if common else ''
    for m in re.finditer(r'LOCAL_SRC_FILES\s*:=\s*(.+)', src):
        raw = m.group(1).replace('\\\n', ' ').replace('\\', ' ')
        raw = raw.replace('$(JXP_COMMON_SRC)', common_val)
        for tok in raw.split():
            if tok.startswith('$'):
                problems.append('unexpanded variable in LOCAL_SRC_FILES: ' + tok)
            elif tok.startswith('/'):
                problems.append('absolute path in LOCAL_SRC_FILES: ' + tok)
            elif not os.path.exists(os.path.join(NATIVE, tok)):
                problems.append('missing source: ' + tok)

    # ---- 3. version script referenced by the linker must exist -----------
    for m in re.finditer(r'--version-script=\$\(LOCAL_PATH\)/(\S+)', src):
        vs = os.path.join(NATIVE, m.group(1))
        if not os.path.exists(vs):
            problems.append('version script missing: ' + m.group(1))

    # ---- 4. the module-dir default must live in paths.h ------------------
    if not os.path.exists(PATHS):
        problems.append('src/mgr/paths.h is missing')
    else:
        psrc = open(PATHS).read()
        if not re.search(r'#ifndef JXP_MODULE_DIR\s*\n\s*#define JXP_MODULE_DIR\s+"/data/adb/modules/jxp_renderer"',
                         psrc):
            problems.append('paths.h must default JXP_MODULE_DIR to '
                            '"/data/adb/modules/jxp_renderer"')
        else:
            notes.append('paths.h defaults JXP_MODULE_DIR correctly')
        if 'JXP_STATE_DIR_OVERRIDE' not in psrc:
            notes.append('paths.h has no JXP_STATE_DIR_OVERRIDE (tests may need it)')

    for n in notes:
        print('note: ' + n)
    if problems:
        print()
        for p in problems:
            print('ERROR: ' + p)
        return 1
    print('\nAndroid.mk is safe for ndk-build: no string -D defines, all sources '
          'present and relative, version script found.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
