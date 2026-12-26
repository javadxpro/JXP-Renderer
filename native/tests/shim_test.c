/*
 * Host-side functional tests for the JXP-Renderer shim.
 *
 * These run on a normal Linux box (and in CI) with gcc — no NDK needed. They
 * load the real libjxp_renderer.so through LD_PRELOAD and exercise it against
 * a fake libEGL.so / libandroid.so standing in for the system driver, exactly
 * the way an app process would experience it.
 *
 *   make -C native/tests check
 *
 * Covered:
 *   - trampolines forward every call to the real driver
 *   - config resolution per package (active / passthrough / disabled / clamp)
 *   - frame pacing accuracy (absolute deadline scheduling)
 *   - resolution scaling through ANativeWindow_setBuffersGeometry
 *   - config hot reload (same-second rewrites)
 *   - malformed / missing config must not crash and must passthrough
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <dlfcn.h>
#include <EGL/egl.h>

extern int fake_swap_calls;
extern int fake_createwindow_calls;
extern int setgeo_calls;
extern int last_w, last_h, last_fmt;
extern void *last_native_window;

static int failures = 0;

static void check(int cond, const char *what) {
    printf("  [%s] %s\n", cond ? " OK " : "FAIL", what);
    if (!cond) failures++;
}

static double now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}

static void write_cfg(const char *body) {
    const char *p = getenv("JXP_CONFIG_PATH");
    FILE *f = fopen(p, "w");
    if (!f) { perror("fopen config"); exit(2); }
    fputs(body, f);
    fclose(f);
}

int main(int argc, char **argv) {
    const char *phase = (argc > 1) ? argv[1] : "all";

    static int fake_window_obj[4];
    EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLint maj = 0, min = 0;
    eglInitialize(dpy, &maj, &min);

    if (!strcmp(phase, "forward")) {
        printf("- trampolines forward to the real driver\n");
        check(maj == 1 && min == 5, "eglInitialize returns the driver's version");
        check(eglQueryString(dpy, EGL_VENDOR) != NULL &&
              strcmp(eglQueryString(dpy, EGL_VENDOR), "FakeVendor") == 0,
              "eglQueryString returns the driver's string");
        check(eglGetError() == 0x3000, "eglGetError returns the driver's code");
        EGLSurface s = eglCreateWindowSurface(dpy, (EGLConfig)0x2,
                    (EGLNativeWindowType)(unsigned long)fake_window_obj, NULL);
        check(s != EGL_NO_SURFACE && fake_createwindow_calls == 1,
              "eglCreateWindowSurface reaches the driver once");
        check(last_native_window == fake_window_obj,
              "the native window pointer is passed through untouched");
    }

    if (!strcmp(phase, "passthrough")) {
        printf("- unconfigured package runs in passthrough\n");
        EGLSurface s = eglCreateWindowSurface(dpy, (EGLConfig)0x2,
                    (EGLNativeWindowType)(unsigned long)fake_window_obj, NULL);
        double a = now_ms();
        for (int i = 0; i < 30; i++) eglSwapBuffers(dpy, s);
        double dt = now_ms() - a;
        check(setgeo_calls == 0, "no resolution change applied");
        check(dt < 20.0, "no frame pacing delay applied (30 swaps instant)");
        check(fake_swap_calls == 30, "all 30 swaps reached the driver");
    }

    if (!strcmp(phase, "pacing")) {
        printf("- frame pacing holds the requested rate\n");
        EGLSurface s = eglCreateWindowSurface(dpy, (EGLConfig)0x2,
                    (EGLNativeWindowType)(unsigned long)fake_window_obj, NULL);
        double a = now_ms();
        for (int i = 0; i < 20; i++) eglSwapBuffers(dpy, s);
        double dt = now_ms() - a;
        /* 20 frames at 50fps = 400ms, allow generous scheduling jitter */
        check(dt > 340.0 && dt < 520.0, "20 swaps @50fps take ~400ms");
        check(fake_swap_calls == 20, "every swap still reached the driver");
    }

    if (!strcmp(phase, "scale")) {
        printf("- resolution scaling shrinks the render buffers\n");
        eglCreateWindowSurface(dpy, (EGLConfig)0x2,
                    (EGLNativeWindowType)(unsigned long)fake_window_obj, NULL);
        check(setgeo_calls == 1, "ANativeWindow_setBuffersGeometry called once");
        check(last_w == 540 && last_h == 1200, "1080x2400 scaled by 0.5 -> 540x1200");
        check(last_fmt == 1, "the buffer format is preserved");
    }

    if (!strcmp(phase, "clamp")) {
        printf("- out-of-range values are clamped\n");
        eglCreateWindowSurface(dpy, (EGLConfig)0x2,
                    (EGLNativeWindowType)(unsigned long)fake_window_obj, NULL);
        check(last_w == 270 && last_h == 600, "scale 0.05 clamps to 0.25");
    }

    if (!strcmp(phase, "disabled")) {
        printf("- disabled target falls back to passthrough\n");
        EGLSurface s = eglCreateWindowSurface(dpy, (EGLConfig)0x2,
                    (EGLNativeWindowType)(unsigned long)fake_window_obj, NULL);
        double a = now_ms();
        for (int i = 0; i < 10; i++) eglSwapBuffers(dpy, s);
        double dt = now_ms() - a;
        check(setgeo_calls == 0, "no resolution change applied");
        check(dt < 20.0, "no frame pacing delay applied");
    }

    if (!strcmp(phase, "reload")) {
        printf("- config changes are picked up at runtime\n");
        EGLSurface s = eglCreateWindowSurface(dpy, (EGLConfig)0x2,
                    (EGLNativeWindowType)(unsigned long)fake_window_obj, NULL);
        double a = now_ms();
        for (int i = 0; i < 10; i++) eglSwapBuffers(dpy, s);
        double dt1 = now_ms() - a;
        check(dt1 > 240.0 && dt1 < 380.0, "10 swaps @30fps take ~333ms");

        write_cfg("{\"global\":{\"enabled\":true},\"targets\":{\"harness\":{\"enabled\":true,"
                  "\"frame_pacing\":{\"enabled\":true,\"target_fps\":120},"
                  "\"resolution_scale\":{\"enabled\":false},\"postfx\":{\"enabled\":false}}}}");
        usleep(260000);
        a = now_ms();
        for (int i = 0; i < 10; i++) eglSwapBuffers(dpy, s);
        double dt2 = now_ms() - a;
        check(dt2 > 40.0 && dt2 < 160.0, "after reload, 10 swaps @120fps take ~83ms");
    }

    if (!strcmp(phase, "badcfg")) {
        printf("- broken / missing config is safe\n");
        EGLSurface s = eglCreateWindowSurface(dpy, (EGLConfig)0x2,
                    (EGLNativeWindowType)(unsigned long)fake_window_obj, NULL);
        double a = now_ms();
        for (int i = 0; i < 10; i++) eglSwapBuffers(dpy, s);
        double dt = now_ms() - a;
        check(1, "process survived a broken config file");
        check(setgeo_calls == 0, "no resolution change applied");
        check(dt < 20.0, "falls back to passthrough");
    }

    if (!strcmp(phase, "alldone")) {
        printf("- shim diagnostics exports\n");
        /* the shim is LD_PRELOADed, so resolve its own exports at runtime */
        const char *(*f_ver)(void)   = dlsym(RTLD_DEFAULT, "jxp_shim_version");
        const char *(*f_pkg)(void)   = dlsym(RTLD_DEFAULT, "jxp_shim_package");
        void       (*f_set)(void *)  = dlsym(RTLD_DEFAULT, "jxp_shim_settings");
        check(f_ver && f_ver()[0] == '0', "jxp_shim_version() reports a version");
        check(f_pkg && strcmp(f_pkg(), "harness") == 0,
              "jxp_shim_package() reports the process name");
        check(f_set != NULL, "jxp_shim_settings() is exported");
        if (f_set) {
            /* the struct layout is public in jxp_common.h */
            int buf[16];
            memset(buf, 0, sizeof(buf));
            f_set(buf);
            check(buf[0] == 1, "jxp_shim_settings() reports active=1 for this target");
        }
    }

    printf("%s: %d failure(s)\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? 1 : 0;
}
