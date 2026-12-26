/*
 * Fake "real driver": stands in for /system/lib64/libEGL.so and libandroid.so
 * so the shim's interception logic can be exercised on a Linux host.
 * Built twice: once as libEGL.so and once as libandroid.so.
 */
#include <stdio.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>

int   fake_swap_calls = 0;
int   fake_createwindow_calls = 0;
void *last_native_window = 0;

EGLBoolean eglSwapBuffers(EGLDisplay d, EGLSurface s) {
    (void)d; (void)s; fake_swap_calls++; return EGL_TRUE;
}
EGLSurface eglCreateWindowSurface(EGLDisplay d, EGLConfig c, EGLNativeWindowType w, const EGLint *a) {
    (void)d; (void)c; (void)a; fake_createwindow_calls++; last_native_window = (void *)(unsigned long)w;
    return (EGLSurface)0x1234;
}
EGLContext eglCreateContext(EGLDisplay d, EGLConfig c, EGLContext s, const EGLint *a) {
    (void)d; (void)c; (void)s; (void)a; return (EGLContext)0x99;
}
EGLDisplay eglGetDisplay(EGLNativeDisplayType d) { (void)d; return (EGLDisplay)0x1; }
EGLint eglGetError(void) { return 0x3000; } /* EGL_SUCCESS */
EGLBoolean eglInitialize(EGLDisplay d, EGLint *maj, EGLint *min) {
    (void)d; if (maj) *maj = 1; if (min) *min = 5; return EGL_TRUE;
}
const char *eglQueryString(EGLDisplay d, EGLint n) {
    (void)d; return (n == 0x3053 /*EGL_VENDOR*/) ? "FakeVendor" : "FakeEGL";
}
__eglMustCastToProperFunctionPointerType eglGetProcAddress(const char *n) { (void)n; return 0; }

/* ---- fake libandroid.so: ANativeWindow geometry ---- */
int setgeo_calls = 0, last_w = -1, last_h = -1, last_fmt = -1;
static int g_w = 1080, g_h = 2400, g_fmt = 1;

int ANativeWindow_getWidth(void *w)  { (void)w; return g_w; }
int ANativeWindow_getHeight(void *w) { (void)w; return g_h; }
int ANativeWindow_getFormat(void *w) { (void)w; return g_fmt; }
int ANativeWindow_setBuffersGeometry(void *w, int width, int height, int format) {
    (void)w; setgeo_calls++; last_w = width; last_h = height; last_fmt = format;
    return 0;
}
