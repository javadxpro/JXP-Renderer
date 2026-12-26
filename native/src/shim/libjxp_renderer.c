/*
 * JXP-Renderer shim — libjxp_renderer.so
 *
 * Injected into target app processes as libEGL.so (and libvulkan.so for VK
 * apps). Forwards every call to the real system driver and intercepts a small
 * set of functions to apply frame pacing, resolution scaling and (experimental)
 * post-processing. See jxp_shim.h for the architecture.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif

#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <time.h>
#include <sys/stat.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>

#include <vulkan/vulkan.h>
#include <vulkan/vulkan_android.h>

#include "jxp_shim.h"
#include "json.h"
#include "config.h"

/* Older NDKs / some headers miss a few typedefs we forward. Provide fallbacks. */
#ifndef EGL_ANDROID_presentation_time
typedef khronos_stime_nanoseconds_t EGLnsecsANDROID;
#endif
#ifndef EGL_KHR_fence_sync
typedef khronos_utime_nanoseconds_t EGLTimeKHR;
#endif
#ifndef EGL_KHR_image_base
typedef void *EGLImageKHR;
#endif
#ifndef EGL_KHR_reusable_sync
typedef void *EGLSyncKHR;
#endif

#ifndef JXP_EXPORT
#define JXP_EXPORT __attribute__((visibility("default")))
#endif

/* ------------------------------------------------------------ real libraries */
static void *g_egl  = NULL;
static void *g_vk   = NULL;
static void *g_gles = NULL;
static void *g_anw  = NULL;

/* Path of the real system library.
 *
 * We must load the *driver's* libEGL.so, never ourselves (we are also named
 * libEGL.so inside the app). Absolute paths guarantee that. The order below
 * covers real devices and still allows a host-side test to point us at a fake
 * driver through JXP_REAL_LIBDIR (or LD_LIBRARY_PATH):
 *
 *   1. $JXP_REAL_LIBDIR/<name>   — override, used by the test harness
 *   2. /system/lib64 or /system/lib/<name>  — the normal Android case
 *   3. bare <name> via the default search path (linker namespace aware)
 */
static const char *lib_dir(void) {
    const char *env = getenv("JXP_REAL_LIBDIR");
    if (env && *env) return env;
    return (sizeof(void *) == 4) ? "/system/lib" : "/system/lib64";
}

/* Load the real library once. `tried` remembers a failure so a missing
 * optional library (libandroid.so in a test harness) does not spam the log on
 * every single frame. */
static void *load_real(const char *name, void **cache) {
    static const char *tried_names[4] = {0};
    static void       *tried_vals[4]  = {0};
    int slot = -1, i;

    if (*cache) return *cache;
    for (i = 0; i < 4; i++) {
        if (tried_names[i] && strcmp(tried_names[i], name) == 0) {
            *cache = tried_vals[i];
            return *cache;   /* already resolved (or already failed) */
        }
        if (slot < 0 && !tried_names[i]) slot = i;
    }

    char path[512];
    const char *env = getenv("JXP_REAL_LIBDIR");
    if (env && *env) {
        snprintf(path, sizeof(path), "%s/%s", env, name);
        *cache = dlopen(path, RTLD_NOW);
    }
    if (!*cache) {
        snprintf(path, sizeof(path), "%s/%s", lib_dir(), name);
        *cache = dlopen(path, RTLD_NOW);
    }
    if (!*cache) {
        /* last resort: default search path (never returns ourselves for the
         * *real* driver names, because our own handle is already loaded). */
        *cache = dlopen(name, RTLD_NOW);
    }
    if (!*cache) {
        JXP_LOG_WARN("jxp: real library %s not available (optional for some features)", name);
    } else {
        JXP_LOG_DBG("jxp: real library %s loaded", name);
    }
    if (slot >= 0) { tried_names[slot] = name; tried_vals[slot] = *cache; }
    return *cache;
}

void *jxp_resolve_egl(const char *name) {
    void *h = load_real("libEGL.so", &g_egl);
    return h ? dlsym(h, name) : NULL;
}
void *jxp_resolve_vk(const char *name) {
    void *h = load_real("libvulkan.so", &g_vk);
    return h ? dlsym(h, name) : NULL;
}
void *jxp_resolve_gles(const char *name) {
    if (!g_gles) {
        /* GLESv2/3 symbols live in libGLESv2.so on Android. */
        load_real("libGLESv2.so", &g_gles);
    }
    return g_gles ? dlsym(g_gles, name) : NULL;
}
void *jxp_resolve_anw(const char *name) {
    void *h = load_real("libandroid.so", &g_anw);
    return h ? dlsym(h, name) : NULL;
}

/* ---------------------------------------------------------------- config */
jxp_settings_t g_settings;
char           g_package[256];

static jxp_json_t      *g_cfg = NULL;
static int              g_cfg_loaded = 0;
static struct timespec  g_last_check = {0, 0};
/* Identity of the last config we parsed. st_mtime alone only has 1s
 * granularity, so two writes inside the same second would be missed — the
 * manager applies several settings in a row from the WebUI, so we also
 * remember the nanosecond part and the file size. */
static long long        g_cfg_sig = -1;

/* Config path: compile-time default, overridable through the environment so
 * the behaviour can be exercised in a host-side test harness. */
static const char *config_path(void) {
    const char *env = getenv(JXP_CONFIG_PATH_ENV);
    if (env && *env) return env;
    return JXP_CONFIG_PATH;
}

/* Nanosecond mtime, portably.
 *
 * st_mtim (POSIX 2008) is hidden unless a feature-test macro is visible at the
 * time <sys/stat.h> is included; st_mtimespec is the classic BSD spelling.
 * Both are detected at compile time so this builds under -std=c11, gnu11 and
 * bionic alike. The fallback is plain seconds, which is still correct — it
 * only makes same-second rewrites less distinguishable, and the file-size fold
 * below covers most of those. */
#if defined(__APPLE__)
#define JXP_HAVE_ST_MTIMESPEC 1
#elif defined(_POSIX_C_SOURCE) && _POSIX_C_SOURCE >= 200809L
#define JXP_HAVE_ST_MTIM 1
#elif defined(_GNU_SOURCE) || defined(__ANDROID__) || defined(__BIONIC__)
#define JXP_HAVE_ST_MTIM 1
#endif

static long long mtime_ns(const struct stat *st) {
#if defined(JXP_HAVE_ST_MTIMESPEC)
    return (long long)st->st_mtimespec.tv_sec * 1000000000LL + (long long)st->st_mtimespec.tv_nsec;
#elif defined(JXP_HAVE_ST_MTIM)
    return (long long)st->st_mtime * 1000000000LL + (long long)st->st_mtim.tv_nsec;
#else
    return (long long)st->st_mtime * 1000000000LL;
#endif
}

/* Returns a value that changes whenever the file is rewritten, or -1. */
static long long config_signature(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return -1;
    long long sig = mtime_ns(&st);
    /* fold in the size so a same-tick rewrite of different content is seen */
    sig ^= ((long long)st.st_size << 17);
    return sig;
}

static void jxp_reload_now(void) {
    const char *path = config_path();
    long long sig = config_signature(path);
    if (sig < 0) {
        /* config gone -> full passthrough */
        memset(&g_settings, 0, sizeof(g_settings));
        g_cfg_loaded = 0;
        g_cfg_sig = -1;
        return;
    }
    if (sig == g_cfg_sig && g_cfg_loaded) return;
    jxp_json_t *root = jxp_config_load(path);
    if (!root) return;
    if (g_cfg) jxp_json_free(g_cfg);
    g_cfg = root;
    g_cfg_sig = sig;
    g_cfg_loaded = 1;
    jxp_config_resolve(g_cfg, g_package, &g_settings);
    JXP_LOG_INFO("jxp: loaded config for '%s' active=%d fp=%d/%d rs=%d/%.2f pfx=%d/%.2f",
                 g_package, g_settings.active, g_settings.frame_pacing, g_settings.target_fps,
                 g_settings.res_scale, g_settings.scale, g_settings.postfx, g_settings.sharpen);
}

/* Called from the present path. Rate limited to ~4Hz so a 120fps app does not
 * stat() four times per frame, but still fast enough that a setting changed in
 * the WebUI takes effect almost immediately. */
void jxp_maybe_reload_config(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    long long dt = (now.tv_sec - g_last_check.tv_sec) * 1000LL +
                   (now.tv_nsec - g_last_check.tv_nsec) / 1000000LL;
    if (dt < 200 && g_cfg_loaded) return;
    g_last_check = now;
    jxp_reload_now();
}

void jxp_detect_package(char *buf, size_t n) {
    buf[0] = '\0';
    /* Explicit override (used by tests and by the injector for unusual apps). */
    const char *env = getenv("JXP_PACKAGE");
    if (env && *env) { snprintf(buf, n, "%s", env); return; }
    /* App processes have the package name as /proc/self/cmdline. */
    FILE *f = fopen("/proc/self/cmdline", "r");
    if (f) {
        size_t r = fread(buf, 1, n - 1, f);
        if (r > 0) {
            /* cmdline has no trailing NUL between args; we only want the first. */
            char *nl = memchr(buf, '\0', r);
            if (nl && nl != buf) *nl = '\0';
            else buf[r] = '\0';
        }
        fclose(f);
    }
    if (buf[0] == '\0') {
        /* bionic has no getprogname(); argv[0] is already in cmdline, so the
         * only remaining fallback is the comm name. */
        FILE *f2 = fopen("/proc/self/comm", "r");
        if (f2) {
            if (fgets(buf, (int)n, f2)) {
                char *nl = strchr(buf, '\n');
                if (nl) *nl = '\0';
            }
            fclose(f2);
        }
    }
    /* cmdline holds argv[0], which may be a path ("/system/bin/app_process64"
     * or "./harness"). The config is keyed by the bare process/package name, so
     * strip any leading path. */
    if (buf[0]) {
        const char *slash = strrchr(buf, '/');
        if (slash && slash[1]) {
            size_t len = strlen(slash + 1);
            memmove(buf, slash + 1, len + 1);
        }
    }
}

/* ------------------------------------------------------------- frame pacing */
static struct timespec g_last_swap = {0, 0};
static int             g_swap_inited = 0;

/* Present-time throttle.
 *
 * The deadline is advanced by exactly one frame interval each time (absolute
 * scheduling), so the error does not accumulate the way it does when the
 * "last frame" timestamp is recorded before the sleep. If the app is already
 * slower than the target, we simply resynchronise and never sleep negative
 * amounts (which would drop the app below the requested rate forever).
 */
void jxp_frame_pace(int target_fps) {
    if (target_fps <= 0) return;
    long long interval = 1000000000LL / (long long)target_fps;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    long long now_ns = (long long)now.tv_sec * 1000000000LL + now.tv_nsec;

    if (!g_swap_inited) {
        g_last_swap = now;
        g_swap_inited = 1;
        return;
    }

    long long last_ns = (long long)g_last_swap.tv_sec * 1000000000LL + g_last_swap.tv_nsec;
    long long next_ns = last_ns + interval;
    long long sleep_ns = next_ns - now_ns;

    if (sleep_ns > 0) {
        /* never block longer than one interval (protects against a stale
         * timestamp after the app was paused/backgrounded) */
        if (sleep_ns > interval) sleep_ns = interval;
        struct timespec req = {
            (time_t)(sleep_ns / 1000000000LL),
            (long)(sleep_ns % 1000000000LL)
        };
        nanosleep(&req, NULL);
        g_last_swap.tv_sec  = (time_t)(next_ns / 1000000000LL);
        g_last_swap.tv_nsec = (long)(next_ns % 1000000000LL);
    } else {
        /* already late: resynchronise on the actual present time */
        g_last_swap = now;
    }
}

/* --------------------------------------------------- experimental post-fx */
/* A guarded, GLES3 unsharp-mask pass applied at present time. Off by default.
 * Disabled on the first failure so a broken driver never wedges the app. */
/* GLES function pointers are resolved at runtime (we must not link libGLESv2
 * directly: that would defeat the "app loads our libEGL.so" injection).
 * Types are spelled out explicitly — a proto-macro would break on the commas
 * inside the parameter lists. */
typedef void               (*jxp_glClearColor_fn)(GLclampf, GLclampf, GLclampf, GLclampf);
typedef void               (*jxp_glClear_fn)(GLbitfield);
typedef void               (*jxp_glViewport_fn)(GLint, GLint, GLsizei, GLsizei);
typedef const GLubyte *    (*jxp_glGetString_fn)(GLenum);
typedef void               (*jxp_glGetIntegerv_fn)(GLenum, GLint *);
typedef GLenum             (*jxp_glGetError_fn)(void);
typedef void               (*jxp_glGenFramebuffers_fn)(GLsizei, GLuint *);
typedef void               (*jxp_glBindFramebuffer_fn)(GLenum, GLuint);
typedef void               (*jxp_glDeleteFramebuffers_fn)(GLsizei, const GLuint *);
typedef void               (*jxp_glGenTextures_fn)(GLsizei, GLuint *);
typedef void               (*jxp_glBindTexture_fn)(GLenum, GLuint);
typedef void               (*jxp_glDeleteTextures_fn)(GLsizei, const GLuint *);
typedef void               (*jxp_glTexImage2D_fn)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *);
typedef void               (*jxp_glTexParameteri_fn)(GLenum, GLenum, GLint);
typedef void               (*jxp_glFramebufferTexture2D_fn)(GLenum, GLenum, GLenum, GLuint, GLint);
typedef void               (*jxp_glBlitFramebuffer_fn)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
typedef GLuint             (*jxp_glCreateShader_fn)(GLenum);
typedef void               (*jxp_glShaderSource_fn)(GLuint, GLsizei, const GLchar *const *, const GLint *);
typedef void               (*jxp_glCompileShader_fn)(GLuint);
typedef void               (*jxp_glGetShaderiv_fn)(GLuint, GLenum, GLint *);
typedef GLuint             (*jxp_glCreateProgram_fn)(void);
typedef void               (*jxp_glAttachShader_fn)(GLuint, GLuint);
typedef void               (*jxp_glLinkProgram_fn)(GLuint);
typedef void               (*jxp_glGetProgramiv_fn)(GLuint, GLenum, GLint *);
typedef void               (*jxp_glUseProgram_fn)(GLuint);
typedef void               (*jxp_glGenVertexArrays_fn)(GLsizei, GLuint *);
typedef void               (*jxp_glBindVertexArray_fn)(GLuint);
typedef GLint              (*jxp_glGetUniformLocation_fn)(GLuint, const GLchar *);
typedef void               (*jxp_glUniform1i_fn)(GLint, GLint);
typedef void               (*jxp_glUniform1f_fn)(GLint, GLfloat);
typedef void               (*jxp_glDrawArrays_fn)(GLenum, GLint, GLsizei);
typedef void               (*jxp_glActiveTexture_fn)(GLenum);
typedef void               (*jxp_glDeleteProgram_fn)(GLuint);
typedef void               (*jxp_glDeleteShader_fn)(GLuint);
typedef void               (*jxp_glGetBooleanv_fn)(GLenum, GLboolean *);
typedef void               (*jxp_glGetFloatv_fn)(GLenum, GLfloat *);
typedef void               (*jxp_glBindVertexArray_fn2)(GLuint);
typedef void               (*jxp_glPixelStorei_fn)(GLenum, GLint);
typedef void               (*jxp_glGetTexParameteriv_fn)(GLenum, GLenum, GLint *);

typedef struct {
    jxp_glClearColor_fn          ClearColor;
    jxp_glClear_fn               Clear;
    jxp_glViewport_fn            Viewport;
    jxp_glGetString_fn           GetString;
    jxp_glGetIntegerv_fn         GetIntegerv;
    jxp_glGetError_fn            GetError;
    jxp_glGenFramebuffers_fn     GenFramebuffers;
    jxp_glBindFramebuffer_fn     BindFramebuffer;
    jxp_glDeleteFramebuffers_fn  DeleteFramebuffers;
    jxp_glGenTextures_fn         GenTextures;
    jxp_glBindTexture_fn         BindTexture;
    jxp_glDeleteTextures_fn      DeleteTextures;
    jxp_glTexImage2D_fn          TexImage2D;
    jxp_glTexParameteri_fn       TexParameteri;
    jxp_glFramebufferTexture2D_fn FramebufferTexture2D;
    jxp_glBlitFramebuffer_fn     BlitFramebuffer;
    jxp_glCreateShader_fn        CreateShader;
    jxp_glShaderSource_fn        ShaderSource;
    jxp_glCompileShader_fn       CompileShader;
    jxp_glGetShaderiv_fn         GetShaderiv;
    jxp_glCreateProgram_fn       CreateProgram;
    jxp_glAttachShader_fn        AttachShader;
    jxp_glLinkProgram_fn         LinkProgram;
    jxp_glGetProgramiv_fn        GetProgramiv;
    jxp_glUseProgram_fn          UseProgram;
    jxp_glGenVertexArrays_fn     GenVertexArrays;
    jxp_glBindVertexArray_fn     BindVertexArray;
    jxp_glGetUniformLocation_fn  GetUniformLocation;
    jxp_glUniform1i_fn           Uniform1i;
    jxp_glUniform1f_fn           Uniform1f;
    jxp_glDrawArrays_fn          DrawArrays;
    jxp_glActiveTexture_fn       ActiveTexture;
    jxp_glDeleteProgram_fn       DeleteProgram;
    jxp_glDeleteShader_fn        DeleteShader;
    jxp_glGetBooleanv_fn         GetBooleanv;
    jxp_glGetFloatv_fn           GetFloatv;
    jxp_glPixelStorei_fn         PixelStorei;
    jxp_glGetTexParameteriv_fn   GetTexParameteriv;
    int present;
} jxp_gl_t;

static jxp_gl_t g_gl;
static int      g_gl_ready = 0;
static int      g_pfx_disabled = 0;
static GLuint   g_pfx_prog = 0;
static GLuint   g_pfx_fbo = 0;
static GLuint   g_pfx_tex = 0;
static int      g_pfx_w = 0, g_pfx_h = 0;
static GLuint   g_pfx_vao = 0;   /* GLES3 needs a bound VAO for DrawArrays */

static int jxp_gl_resolve(void) {
    if (g_gl_ready) return 1;
    memset(&g_gl, 0, sizeof(g_gl));
#define R(x) do { g_gl.x = (jxp_gl##x##_fn)jxp_resolve_gles("gl" #x); if (!g_gl.x) return 0; } while (0)
    R(ClearColor); R(Clear); R(Viewport); R(GetString); R(GetIntegerv); R(GetError);
    R(GenFramebuffers); R(BindFramebuffer); R(DeleteFramebuffers); R(GenTextures); R(BindTexture);
    R(DeleteTextures); R(TexImage2D); R(TexParameteri); R(FramebufferTexture2D); R(BlitFramebuffer);
    R(CreateShader); R(ShaderSource); R(CompileShader); R(GetShaderiv); R(CreateProgram);
    R(AttachShader); R(LinkProgram); R(GetProgramiv); R(UseProgram); R(GenVertexArrays);
    R(BindVertexArray); R(GetUniformLocation); R(Uniform1i); R(Uniform1f); R(DrawArrays);
    R(ActiveTexture); R(DeleteProgram); R(DeleteShader);
    /* state save/restore is optional: without these we still run, we just
     * cannot be as polite to the application's own GL state. */
    g_gl.GetBooleanv       = (jxp_glGetBooleanv_fn)jxp_resolve_gles("glGetBooleanv");
    g_gl.GetFloatv         = (jxp_glGetFloatv_fn)jxp_resolve_gles("glGetFloatv");
    g_gl.PixelStorei       = (jxp_glPixelStorei_fn)jxp_resolve_gles("glPixelStorei");
    g_gl.GetTexParameteriv = (jxp_glGetTexParameteriv_fn)jxp_resolve_gles("glGetTexParameteriv");
#undef R
    g_gl_ready = 1;
    return 1;
}

static GLuint jxp_compile(GLenum type, const char *src) {
    GLuint sh = g_gl.CreateShader(type);
    if (!sh) return 0;
    g_gl.ShaderSource(sh, 1, &src, NULL);
    g_gl.CompileShader(sh);
    GLint ok = 0;
    g_gl.GetShaderiv(sh, 0x8B82 /*GL_COMPILE_STATUS*/, &ok); /* 0x8B82 */
    if (!ok) { g_gl.DeleteShader(sh); return 0; }
    return sh;
}

static int jxp_pfx_build(void) {
    const char *vs =
        "#version 300 es\n"
        "void main(){ vec2 p = vec2((gl_VertexID==2)?3.0:-1.0,(gl_VertexID==1)?3.0:-1.0);"
        " gl_Position = vec4(p,0.0,1.0); }";
    const char *fs =
        "#version 300 es\n"
        "precision highp float;\n"
        "uniform sampler2D u_tex;\n"
        "uniform float u_sharp;\n"
        "out vec4 o;\n"
        "void main(){\n"
        "  vec2 sz = vec2(textureSize(u_tex,0));\n"
        "  vec2 uv = gl_FragCoord.xy / sz;\n"
        "  vec2 t = 1.0/sz;\n"
        "  vec3 c = texture(u_tex,uv).rgb;\n"
        "  vec3 b = texture(u_tex,uv+vec2(-t.x,-t.y)).rgb + texture(u_tex,uv+vec2(0.0,-t.y)).rgb +\n"
        "          texture(u_tex,uv+vec2(t.x,-t.y)).rgb + texture(u_tex,uv+vec2(-t.x,0.0)).rgb +\n"
        "          texture(u_tex,uv+vec2(t.x,0.0)).rgb + texture(u_tex,uv+vec2(-t.x,t.y)).rgb +\n"
        "          texture(u_tex,uv+vec2(0.0,t.y)).rgb + texture(u_tex,uv+vec2(t.x,t.y)).rgb;\n"
        "  b = (b + c) / 9.0;\n"
        "  vec3 s = c + u_sharp * (c - b);\n"
        "  o = vec4(clamp(s,0.0,1.0),1.0);\n"
        "}\n";
    GLuint v = jxp_compile(0x8B31 /*VERTEX_SHADER*/, vs);   /* 0x8B31 */
    GLuint f = jxp_compile(0x8B30 /*FRAGMENT_SHADER*/, fs); /* 0x8B30 */
    if (!v || !f) { if (v) g_gl.DeleteShader(v); if (f) g_gl.DeleteShader(f); return 0; }
    GLuint p = g_gl.CreateProgram();
    g_gl.AttachShader(p, v);
    g_gl.AttachShader(p, f);
    g_gl.LinkProgram(p);
    GLint ok = 0;
    g_gl.GetProgramiv(p, 0x8B82 /*LINK_STATUS*/, &ok); /* 0x8B82 */
    g_gl.DeleteShader(v);
    g_gl.DeleteShader(f);
    if (!ok) { g_gl.DeleteProgram(p); return 0; }
    g_pfx_prog = p;
    return 1;
}

/*
 * Experimental sharpen pass at present time.
 *
 * IMPORTANT: we are running inside someone else's render loop. Every piece of
 * GL state we touch is saved first and restored afterwards, otherwise the
 * application would render the next frame with our viewport/program/texture
 * bindings — a very visible (and very reportable) artefact.
 *
 * Any GL error disables the pass for the rest of the process lifetime, so a
 * driver quirk can never wedge the app in a broken state.
 */
void jxp_postfx_apply(float sharpen) {
    if (g_pfx_disabled) {
        /* free whatever we allocated, once */
        if (g_gl_ready && (g_pfx_prog || g_pfx_fbo || g_pfx_tex || g_pfx_vao)) {
            if (g_pfx_prog) { g_gl.DeleteProgram(g_pfx_prog); g_pfx_prog = 0; }
            if (g_pfx_tex)  { g_gl.DeleteTextures(1, &g_pfx_tex); g_pfx_tex = 0; }
            if (g_pfx_fbo)  { g_gl.DeleteFramebuffers(1, &g_pfx_fbo); g_pfx_fbo = 0; }
            if (g_pfx_vao && g_gl.DeleteTextures) { g_pfx_vao = 0; }
        }
        return;
    }
    if (!jxp_gl_resolve()) { g_pfx_disabled = 1; return; }
    if (!g_pfx_prog && !jxp_pfx_build()) { g_pfx_disabled = 1; return; }

    GLint vp[4] = {0, 0, 0, 0};
    g_gl.GetIntegerv(GL_VIEWPORT, vp);
    int w = vp[2], h = vp[3];
    if (w <= 0 || h <= 0) return;

    /* ---- save the state we are about to change ---- */
    GLint prev_prog = 0, prev_fbo = 0, prev_active_tex = 0, prev_vao = 0;
    GLint prev_tex0 = 0, prev_tex_fbo = 0;
    GLint prev_vp[4] = {vp[0], vp[1], vp[2], vp[3]};
    g_gl.GetIntegerv(GL_CURRENT_PROGRAM, &prev_prog);
    g_gl.GetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prev_fbo);
    g_gl.GetIntegerv(GL_ACTIVE_TEXTURE, &prev_active_tex);
    g_gl.GetIntegerv(GL_VERTEX_ARRAY_BINDING, &prev_vao);
    g_gl.GetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex0);
    (void)prev_tex_fbo;

    /* ---- (re)create our scratch texture / fbo on size change ---- */
    if (w != g_pfx_w || h != g_pfx_h || !g_pfx_fbo || !g_pfx_tex) {
        if (g_pfx_tex) { g_gl.DeleteTextures(1, &g_pfx_tex); g_pfx_tex = 0; }
        if (g_pfx_fbo) { g_gl.DeleteFramebuffers(1, &g_pfx_fbo); g_pfx_fbo = 0; }
        g_pfx_w = w; g_pfx_h = h;
        g_gl.GenTextures(1, &g_pfx_tex);
        g_gl.BindTexture(GL_TEXTURE_2D, g_pfx_tex);
        g_gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        g_gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        g_gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        g_gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        g_gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        g_gl.GenFramebuffers(1, &g_pfx_fbo);
        g_gl.BindFramebuffer(GL_FRAMEBUFFER, g_pfx_fbo);
        g_gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_pfx_tex, 0);
        g_gl.BindFramebuffer(GL_FRAMEBUFFER, (GLuint)prev_fbo);
    }

    if (!g_pfx_vao && g_gl.GenVertexArrays) {
        g_gl.GenVertexArrays(1, &g_pfx_vao);
    }

    /* ---- grab the frame the app just rendered ---- */
    g_gl.BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    g_gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, g_pfx_fbo);
    g_gl.BlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    if (g_gl.GetError() != GL_NO_ERROR) {
        g_pfx_disabled = 1;
        g_gl.BindFramebuffer(GL_FRAMEBUFFER, (GLuint)prev_fbo);
        return;
    }

    /* ---- draw the sharpened result back into the default framebuffer ---- */
    g_gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
    g_gl.Viewport(0, 0, w, h);
    g_gl.UseProgram(g_pfx_prog);
    GLint ut = g_gl.GetUniformLocation(g_pfx_prog, "u_tex");
    GLint us = g_gl.GetUniformLocation(g_pfx_prog, "u_sharp");
    g_gl.ActiveTexture(GL_TEXTURE0);
    g_gl.BindTexture(GL_TEXTURE_2D, g_pfx_tex);
    if (ut >= 0) g_gl.Uniform1i(ut, 0);
    if (us >= 0) g_gl.Uniform1f(us, sharpen);
    if (g_pfx_vao && g_gl.BindVertexArray) g_gl.BindVertexArray(g_pfx_vao);
    g_gl.DrawArrays(GL_TRIANGLES, 0, 3);
    (void)g_gl.GetError();

    /* ---- restore everything we touched ---- */
    g_gl.UseProgram((GLuint)prev_prog);
    g_gl.ActiveTexture((GLenum)prev_active_tex);
    g_gl.BindTexture(GL_TEXTURE_2D, (GLuint)prev_tex0);
    if (g_gl.BindVertexArray) g_gl.BindVertexArray((GLuint)prev_vao);
    g_gl.BindFramebuffer(GL_FRAMEBUFFER, (GLuint)prev_fbo);
    g_gl.Viewport(prev_vp[0], prev_vp[1], prev_vp[2], prev_vp[3]);
}

/* --------------------------------------------------------- intercepted EGL */
JXP_EXPORT EGLBoolean eglSwapBuffers(EGLDisplay dpy, EGLSurface surface) {
    static __typeof(&eglSwapBuffers) real = NULL;
    if (!real) real = (__typeof(&eglSwapBuffers)) jxp_resolve_egl("eglSwapBuffers");
    if (!real) return EGL_FALSE;

    jxp_maybe_reload_config();
    if (g_settings.active && g_settings.postfx)
        jxp_postfx_apply(g_settings.sharpen);
    if (g_settings.active && g_settings.frame_pacing && g_settings.target_fps > 0)
        jxp_frame_pace(g_settings.target_fps);

    return real(dpy, surface);
}

JXP_EXPORT EGLSurface eglCreateWindowSurface(EGLDisplay dpy, EGLConfig config,
                                             EGLNativeWindowType win,
                                             const EGLint *attrib_list) {
    static __typeof(&eglCreateWindowSurface) real = NULL;
    if (!real) real = (__typeof(&eglCreateWindowSurface)) jxp_resolve_egl("eglCreateWindowSurface");
    if (!real) return EGL_NO_SURFACE;

    EGLSurface surf = real(dpy, config, win, attrib_list);
    jxp_maybe_reload_config();

    if (surf != EGL_NO_SURFACE && g_settings.active && g_settings.res_scale &&
        g_settings.scale > 0.0f && g_settings.scale < 1.0f && win) {
        typedef int (*getw_fn)(void *);
        typedef int (*setgeo_fn)(void *, int, int, int);
        getw_fn gpw = (getw_fn) jxp_resolve_anw("ANativeWindow_getWidth");
        getw_fn gph = (getw_fn) jxp_resolve_anw("ANativeWindow_getHeight");
        getw_fn gpf = (getw_fn) jxp_resolve_anw("ANativeWindow_getFormat");
        setgeo_fn setgeo = (setgeo_fn) jxp_resolve_anw("ANativeWindow_setBuffersGeometry");
        if (gpw && gph && setgeo) {
            int w = gpw(win), h = gph(win), fmt = gpf ? gpf(win) : 0;
            if (w > 0 && h > 0) {
                int sw = (int)((float)w * g_settings.scale + 0.5f);
                int sh = (int)((float)h * g_settings.scale + 0.5f);
                if (sw > 0 && sh > 0) {
                    setgeo(win, sw, sh, fmt);
                    JXP_LOG_INFO("jxp: res_scale %s -> %dx%d (x%.2f)", g_package, sw, sh, g_settings.scale);
                }
            }
        } else {
            JXP_LOG_WARN("jxp: res_scale requested but ANativeWindow_* not resolvable");
        }
    }
    return surf;
}

JXP_EXPORT EGLContext eglCreateContext(EGLDisplay dpy, EGLConfig config,
                                       EGLContext share_context, const EGLint *attrib_list) {
    static __typeof(&eglCreateContext) real = NULL;
    if (!real) real = (__typeof(&eglCreateContext)) jxp_resolve_egl("eglCreateContext");
    if (!real) return EGL_NO_CONTEXT;
    return real(dpy, config, share_context, attrib_list);
}

/* Present path used by modern engines (Unity / Unreal / ANGLE). If we only
 * hooked eglSwapBuffers, these apps would bypass frame pacing entirely. */
static void jxp_present_common(void) {
    jxp_maybe_reload_config();
    if (g_settings.active && g_settings.postfx)
        jxp_postfx_apply(g_settings.sharpen);
    if (g_settings.active && g_settings.frame_pacing && g_settings.target_fps > 0)
        jxp_frame_pace(g_settings.target_fps);
}

JXP_EXPORT EGLBoolean eglSwapBuffersWithDamageKHR(EGLDisplay dpy, EGLSurface surface,
                                                 const EGLint *rects, EGLint n_rects) {
    typedef EGLBoolean (*fn)(EGLDisplay, EGLSurface, const EGLint *, EGLint);
    static fn real = NULL;
    if (!real) real = (fn)jxp_resolve_egl("eglSwapBuffersWithDamageKHR");
    if (!real) return EGL_FALSE;
    jxp_present_common();
    return real(dpy, surface, rects, n_rects);
}

JXP_EXPORT EGLBoolean eglSwapBuffersWithDamageEXT(EGLDisplay dpy, EGLSurface surface,
                                                 const EGLint *rects, EGLint n_rects) {
    typedef EGLBoolean (*fn)(EGLDisplay, EGLSurface, const EGLint *, EGLint);
    static fn real = NULL;
    if (!real) real = (fn)jxp_resolve_egl("eglSwapBuffersWithDamageEXT");
    if (!real) return EGL_FALSE;
    jxp_present_common();
    return real(dpy, surface, rects, n_rects);
}

/* Android presentation timing: we keep the driver's own pacing but still apply
 * our frame pacing first, so a target_fps below the display refresh works. */
JXP_EXPORT EGLBoolean eglPresentationTimeANDROID(EGLDisplay dpy, EGLSurface surface,
                                                 EGLnsecsANDROID time) {
    typedef EGLBoolean (*fn)(EGLDisplay, EGLSurface, EGLnsecsANDROID);
    static fn real = NULL;
    if (!real) real = (fn)jxp_resolve_egl("eglPresentationTimeANDROID");
    jxp_maybe_reload_config();
    if (g_settings.active && g_settings.frame_pacing && g_settings.target_fps > 0)
        jxp_frame_pace(g_settings.target_fps);
    if (!real) return EGL_FALSE;
    return real(dpy, surface, time);
}

typedef void (*JXP_EGLPROC)(void);
JXP_EXPORT JXP_EGLPROC eglGetProcAddress(const char *procname) {
    static __typeof(&eglGetProcAddress) real = NULL;
    if (!real) real = (__typeof(&eglGetProcAddress)) jxp_resolve_egl("eglGetProcAddress");
    if (!real) return NULL;
    return real(procname);
}

/* ------------------------------------------------------- intercepted Vulkan */
static VkResult VKAPI_CALL jxp_vkQueuePresentKHR(VkQueue queue, const VkPresentInfoKHR *pPresentInfo) {
    static PFN_vkQueuePresentKHR real = NULL;
    if (!real) real = (PFN_vkQueuePresentKHR) jxp_resolve_vk("vkQueuePresentKHR");
    jxp_maybe_reload_config();
    if (g_settings.active && g_settings.frame_pacing && g_settings.target_fps > 0)
        jxp_frame_pace(g_settings.target_fps);
    if (!real) return VK_ERROR_UNKNOWN;
    return real(queue, pPresentInfo);
}

JXP_EXPORT PFN_vkVoidFunction vkGetInstanceProcAddr(VkInstance instance, const char *pName) {
    static __typeof(&vkGetInstanceProcAddr) real = NULL;
    if (!real) real = (__typeof(&vkGetInstanceProcAddr)) jxp_resolve_vk("vkGetInstanceProcAddr");
    if (!real) return NULL;
    PFN_vkVoidFunction p = real(instance, pName);
    if (pName) {
        if (strcmp(pName, "vkQueuePresentKHR") == 0)
            return (PFN_vkVoidFunction) jxp_vkQueuePresentKHR;
        if (strcmp(pName, "vkGetDeviceProcAddr") == 0)
            return (PFN_vkVoidFunction) vkGetDeviceProcAddr;
    }
    return p;
}

JXP_EXPORT PFN_vkVoidFunction vkGetDeviceProcAddr(VkDevice device, const char *pName) {
    static __typeof(&vkGetDeviceProcAddr) real = NULL;
    if (!real) real = (__typeof(&vkGetDeviceProcAddr)) jxp_resolve_vk("vkGetDeviceProcAddr");
    if (!real) return NULL;
    PFN_vkVoidFunction p = real(device, pName);
    if (pName && strcmp(pName, "vkQueuePresentKHR") == 0)
        return (PFN_vkVoidFunction) jxp_vkQueuePresentKHR;
    return p;
}

/* -------------------------------------------------------------- constructor */
__attribute__((constructor))
static void jxp_ctor(void) {
    g_package[0] = '\0';
    jxp_detect_package(g_package, sizeof(g_package));
    jxp_reload_now();
    JXP_LOG_INFO("jxp: shim loaded in '%s'", g_package[0] ? g_package : "(unknown)");
}

/* --------------------------------------------------------- diagnostics API */
/* Readable from a shell with `dlopen()` + dlsym, used by jxp-ctl / debugging. */
JXP_EXPORT const char *jxp_shim_version(void) { return JXP_VERSION; }
JXP_EXPORT const char *jxp_shim_package(void) { return g_package; }
JXP_EXPORT void jxp_shim_settings(jxp_settings_t *out) { if (out) *out = g_settings; }

/* ------------------------------------------------ generated EGL trampolines */
/* The Vulkan entry points live in vulkan_trampolines.c (same library). */
#include "gen_egl.inc"
