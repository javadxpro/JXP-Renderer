/*
 * JXP-Renderer shim internals.
 *
 * The shim is built once as libjxp_renderer.so and injected into target app
 * processes under three names:
 *   - libEGL.so       (OpenGL ES apps)        -> exports EGL ABI + hooks
 *   - libvulkan.so    (Vulkan apps)           -> exports Vulkan entry ABI + hooks
 *
 * It forwards every call to the *real* system driver (loaded by absolute path
 * so we never recurse into ourselves) and intercepts only:
 *   - eglSwapBuffers           -> frame pacing + experimental post-fx
 *   - eglCreateWindowSurface   -> resolution scaling (ANativeWindow buffer geom)
 *   - eglGetProcAddress        -> passthrough (+ internal GLES lookups)
 *   - vkGetInstanceProcAddr /
 *     vkGetDeviceProcAddr      -> wrap vkQueuePresentKHR for frame pacing
 *
 * No system libraries are replaced globally; only the target app's local lib
 * dir receives a copy, so a shim failure can only affect that app, never the
 * system (no bootloop risk).
 */
#ifndef JXP_SHIM_H
#define JXP_SHIM_H

#include <stddef.h>
#include "jxp_common.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Real-library resolvers (dlsym into the untouched system driver). */
void *jxp_resolve_egl(const char *name);
void *jxp_resolve_vk(const char *name);
void *jxp_resolve_gles(const char *name);
void *jxp_resolve_anw(const char *name);

/* Per-process resolved settings (filled at load + on config change). */
extern jxp_settings_t g_settings;
extern char           g_package[256];

/* Periodic config reload (cheap; called from interceptors). */
void jxp_maybe_reload_config(void);

/* Frame pacing: throttle to target_fps (sleep before present). */
void jxp_frame_pace(int target_fps);

/* Experimental post-processing (sharpen). Guarded; off by default. */
void jxp_postfx_apply(float sharpen);

/* Detect the current package name into buf (from /proc/self/cmdline). */
void jxp_detect_package(char *buf, size_t n);

#ifdef __cplusplus
}
#endif

#endif /* JXP_SHIM_H */
