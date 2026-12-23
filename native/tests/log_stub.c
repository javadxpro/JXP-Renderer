/* Host-side stand-in for <android/log.h> so the shim compiles and runs on
 * Linux. Android builds use the real NDK header and liblog. */
#include <stdio.h>
#include <stdarg.h>
int __android_log_print(int prio, const char *tag, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    fprintf(stderr, "[%s] ", tag ? tag : "?");
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    (void)prio;
    return 0;
}
