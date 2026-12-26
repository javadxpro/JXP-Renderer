/*
 * JXP-Renderer — common types, logging, platform shims.
 *
 * Single header shared by the EGL/Vulkan shim (libjxp_renderer.so) and the
 * native manager daemon (jxp-mgr). No external dependencies.
 */
#ifndef JXP_COMMON_H
#define JXP_COMMON_H

/* Feature-test macros must be defined before any system header.
 *
 * bionic (and glibc) hide strdup(), st_mtim, popen() and friends unless a
 * POSIX feature set is requested. The NDK compiles in C mode, so we ask
 * explicitly rather than relying on the host toolchain's default
 * (-std=gnu11 defines _GNU_SOURCE, -std=c11 does not). */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif

#include <stddef.h>
#include <stdint.h>

/* ------------------------------------------------------------------ logging */
#ifdef __ANDROID__
#include <android/log.h>
#define JXP_TAG "JXP-Renderer"
#define JXP_LOG_ERR(...)  __android_log_print(ANDROID_LOG_ERROR,   JXP_TAG, __VA_ARGS__)
#define JXP_LOG_WARN(...) __android_log_print(ANDROID_LOG_WARN,    JXP_TAG, __VA_ARGS__)
#define JXP_LOG_INFO(...) __android_log_print(ANDROID_LOG_INFO,    JXP_TAG, __VA_ARGS__)
#define JXP_LOG_DBG(...)  __android_log_print(ANDROID_LOG_DEBUG,   JXP_TAG, __VA_ARGS__)
#else
#include <stdio.h>
#define JXP_LOG_ERR(...)  fprintf(stderr, "[JXP-E] " __VA_ARGS__)
#define JXP_LOG_WARN(...) fprintf(stderr, "[JXP-W] " __VA_ARGS__)
#define JXP_LOG_INFO(...) fprintf(stderr, "[JXP-I] " __VA_ARGS__)
#define JXP_LOG_DBG(...)  fprintf(stderr, "[JXP-D] " __VA_ARGS__)
#endif

/* log levels used by the config "log_level" field */
enum {
    JXP_LOGLEVEL_ERR = 0,
    JXP_LOGLEVEL_WARN = 1,
    JXP_LOGLEVEL_INFO = 2,
    JXP_LOGLEVEL_DEBUG = 3
};

/* ----------------------------- resolved per-process render settings -------- */
/* Filled by jxp_resolve_settings() from the parsed config for the current
 * package. If active == 0 the shim runs in transparent passthrough. */
typedef struct {
    int  active;          /* 0 => full passthrough, 1 => at least one feature on */
    int  frame_pacing;    /* enable present-time throttling */
    int  target_fps;      /* desired frames per second */
    int  res_scale;       /* enable internal resolution scaling */
    float scale;          /* 0.25 .. 1.0 render-scale factor */
    int  postfx;          /* enable experimental post-processing (sharpen) */
    float sharpen;        /* 0.0 .. 1.0 sharpen strength */
    int  upscale;         /* experimental: upscale the downscaled buffer */
} jxp_settings_t;

/* default settings (used when a feature is unspecified for a target) */
typedef struct {
    int  enabled;         /* global master switch */
    int  log_level;
    int  def_frame_pacing;
    int  def_target_fps;
    int  def_res_scale;
    float def_scale;
    int  def_postfx;
    float def_sharpen;
    int  def_upscale;
} jxp_global_t;

/* Where the daemon writes the config. JXP_CONFIG_PATH can be overridden at
 * compile time; JXP_CONFIG_PATH_ENV lets a test point the shim elsewhere. */
#ifndef JXP_CONFIG_PATH
#define JXP_CONFIG_PATH "/data/local/tmp/jxp_renderer/config.json"
#endif
#define JXP_CONFIG_PATH_ENV "JXP_CONFIG_PATH"
#define JXP_STATE_DIR  "/data/local/tmp/jxp_renderer"
/* Abstract UNIX socket name. JXP_SOCK_NAME_ENV lets a test (or a second daemon on
 * the same host) pick a different one at runtime. */
#define JXP_SOCK_NAME     "jxp_renderer"
#define JXP_SOCK_NAME_ENV "JXP_SOCK_NAME"
#define JXP_VERSION    "0.1.0"

#endif /* JXP_COMMON_H */
