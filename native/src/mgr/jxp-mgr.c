/*
 * jxp-mgr — JXP-Renderer native manager daemon.
 *
 * Runs as root (started from the module's service.sh). Provides a line-based
 * control protocol over the abstract Unix socket "@jxp_renderer" used by the
 * CLI (Termux/ADB) and the Magisk WebUI. It is the single writer of the JSON
 * config; the shim (running in app processes) only reads it.
 *
 * It also performs per-app injection: copies libjxp_renderer.so into the
 * target package's nativeLibraryDir as libEGL.so / libvulkan.so.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <ctype.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <sys/wait.h>

#include "jxp_common.h"
#include "paths.h"
#include "json.h"
#include "config.h"

#define INJECT_SH  JXP_INJECT_SH
#define STATE_DIR  JXP_STATE_DIR_OVERRIDE
#define CONFIG     JXP_CFG_FILE
#define SOCK_NAME  JXP_SOCK_NAME

static volatile int g_stop = 0;
static jxp_json_t *g_cfg = NULL;

static void on_sig(int s) { (void)s; g_stop = 1; }


/* ----------------------------------------------------------- config file IO */
static const char *DEFAULT_CONFIG =
    "{"
    "\"version\":1,"
    "\"global\":{\"enabled\":true,\"log_level\":1},"
    "\"defaults\":{"
    "  \"frame_pacing\":{\"enabled\":false,\"target_fps\":60},"
    "  \"resolution_scale\":{\"enabled\":false,\"scale\":0.75},"
    "  \"postfx\":{\"enabled\":false,\"sharpen\":0.4,\"upscale\":false}"
    "},"
    "\"targets\":{}"
    "}";

static void write_config_atomic(void) {
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s.tmp", CONFIG);
    FILE *f = fopen(tmp, "wb");
    if (!f) { JXP_LOG_ERR("jxp-mgr: cannot open %s: %s", tmp, strerror(errno)); return; }
    jxp_json_serialize(g_cfg, f);
    fputc('\n', f);
    fclose(f);
    rename(tmp, CONFIG);
    chmod(CONFIG, 0644);
}

static void load_config(void) {
    if (g_cfg) { jxp_json_free(g_cfg); g_cfg = NULL; }
    g_cfg = jxp_config_load(CONFIG);
    if (!g_cfg) {
        /* try module-bundled default */
        g_cfg = jxp_config_load(JXP_CFG_TMPL);
    }
    if (!g_cfg) {
        g_cfg = jxp_json_parse(DEFAULT_CONFIG);
    }
    if (!g_cfg) g_cfg = jxp_json_new_obj();
    write_config_atomic();
}

/* --------------------------------------------------------------- injection */
static void run_inject(const char *pkg) {
    if (!pkg || !*pkg) return;
#ifdef JXP_NO_INJECT
    return;
#else
    if (getenv("JXP_NO_INJECT")) return;
    char cmd[1024];
    snprintf(cmd, sizeof(cmd), "sh \"%s\" \"%s\"", INJECT_SH, pkg);
    int r = system(cmd);
    if (r != 0) JXP_LOG_WARN("jxp-mgr: inject %s rc=%d", pkg, r);
#endif
}

static void inject_all_targets(void) {
    if (!g_cfg) return;
    const jxp_json_t *targets = jxp_json_get(g_cfg, "targets");
    if (!targets || targets->type != JXP_JSON_OBJ) return;
    for (int i = 0; i < targets->u.obj.count; i++) {
        const jxp_json_t *t = targets->u.obj.vals[i];
        if (t && jxp_json_get_bool(jxp_json_get(t, "enabled"), 1))
            run_inject(targets->u.obj.keys[i]);
    }
}

/* ------------------------------------------------------------- helpers */
static jxp_json_t *target_obj(const char *pkg, int create) {
    jxp_json_t *targets = jxp_json_obj_ensure(g_cfg, "targets", JXP_JSON_OBJ);
    if (!targets) return NULL;
    jxp_json_t *t = (jxp_json_t *)jxp_json_get(targets, pkg);
    if (t) return t;
    if (!create) return NULL;
    return jxp_json_obj_ensure(targets, pkg, JXP_JSON_OBJ);
}

static void ensure_feature(jxp_json_t *tgt, const char *feat, const char *field, double val) {
    jxp_json_t *f = jxp_json_obj_ensure(tgt, feat, JXP_JSON_OBJ);
    if (!f) return;
    jxp_json_obj_set_bool(f, "enabled", 1);
    jxp_json_obj_set_num(f, field, val);
}

/* Read one whitespace-separated token, stripping optional surrounding quotes.
 * The WebUI passes package names through a shell, so they may arrive quoted
 * ('com.example.game'); a package name never contains a quote or a space, so
 * stripping them here is unambiguous and makes both callers work. */
static int next_token(char **p, char *out, size_t n) {
    char *s = *p;
    while (*s && isspace((unsigned char)*s)) s++;
    if (!*s) { *p = s; return 0; }
    char quote = 0;
    if (*s == '\'' || *s == '"') { quote = *s; s++; }
    size_t i = 0;
    while (*s && i + 1 < n) {
        if (quote && *s == quote) { s++; break; }
        if (!quote && isspace((unsigned char)*s)) break;
        out[i++] = *s++;
    }
    out[i] = '\0';
    if (quote) { while (*s && isspace((unsigned char)*s)) s++; }
    *p = s;
    return i > 0;
}

/* ----------------------------------------------------------- command reply */
static void reply_ok(FILE *o)        { fputs("OK\n", o); }
static void reply_err(FILE *o, const char *m) { fprintf(o, "ERR %s\n", m); }

static void cmd_status(FILE *o) {
    jxp_global_t g;
    jxp_config_global(g_cfg, &g);
    fputs("{\"global_enabled\":", o);
    fputc(g.enabled ? '1' : '0', o);
    fputs(",\"log_level\":", o);
    fprintf(o, "%d", g.log_level);
    fputs(",\"targets\":[", o);
    const jxp_json_t *targets = jxp_json_get(g_cfg, "targets");
    if (targets && targets->type == JXP_JSON_OBJ) {
        for (int i = 0; i < targets->u.obj.count; i++) {
            if (i) fputc(',', o);
            fprintf(o, "\"%s\"", targets->u.obj.keys[i]);
        }
    }
    fputs("]}\n", o);
}

static void cmd_pkgs(FILE *o) {
    FILE *p = popen("pm list packages 2>/dev/null", "r");
    fputs("{\"packages\":[", o);
    int first = 1;
    char line[256];
    if (p) {
        while (fgets(line, sizeof(line), p)) {
            char *pfx = strstr(line, "package:");
            if (!pfx) continue;
            char *nl = strchr(pfx, '\n'); if (nl) *nl = 0;
            if (!first) fputc(',', o);
            first = 0;
            fprintf(o, "\"%s\"", pfx + 8);
        }
        pclose(p);
    }
    fputs("]}\n", o);
}

static int handle_line(char *line, FILE *o) {
    /* trim */
    char *p = line; while (*p && isspace((unsigned char)*p)) p++;
    char *e = p + strlen(p); while (e > p && isspace((unsigned char)e[-1])) *--e = 0;
    if (!*p) return 1;

    if (strcmp(p, "PING") == 0) { fputs("PONG\n", o); return 1; }
    if (strcmp(p, "STATUS") == 0) { cmd_status(o); return 1; }
    if (strcmp(p, "PKGS") == 0) { cmd_pkgs(o); return 1; }
    if (strcmp(p, "LIST") == 0) { cmd_status(o); return 1; }
    if (strcmp(p, "RELOAD") == 0) { load_config(); reply_ok(o); return 1; }
    if (strcmp(p, "INJECT_ALL") == 0) { inject_all_targets(); reply_ok(o); return 1; }
    if (strcmp(p, "GET") == 0) { jxp_json_serialize(g_cfg, o); fputc('\n', o); return 1; }

    if (strncmp(p, "SET ", 4) == 0) {
        jxp_json_t *newcfg = jxp_json_parse(p + 4);
        if (!newcfg || newcfg->type != JXP_JSON_OBJ) {
            if (newcfg) jxp_json_free(newcfg);
            reply_err(o, "invalid JSON object");
            return 1;
        }
        jxp_json_free(g_cfg);
        g_cfg = newcfg;
        write_config_atomic();
        reply_ok(o);
        return 1;
    }

    if (strncmp(p, "GLOBAL ", 7) == 0) {
        int v = atoi(p + 7);
        jxp_json_t *g = jxp_json_obj_ensure(g_cfg, "global", JXP_JSON_OBJ);
        jxp_json_obj_set_bool(g, "enabled", v ? 1 : 0);
        write_config_atomic();
        reply_ok(o);
        return 1;
    }

    if (strncmp(p, "ENABLE ", 7) == 0) {
        char pkg[192];
        char *rest = p + 7;
        if (!next_token(&rest, pkg, sizeof(pkg))) { reply_err(o, "usage: ENABLE <pkg>"); return 1; }
        jxp_json_t *t = target_obj(pkg, 1);
        if (!t) { reply_err(o, "no targets map"); return 1; }
        jxp_json_obj_set_bool(t, "enabled", 1);
        /* if no features configured yet, turn on frame pacing by default */
        if (!jxp_json_get(t, "frame_pacing"))
            ensure_feature(t, "frame_pacing", "target_fps", 60);
        write_config_atomic();
        run_inject(pkg);
        reply_ok(o);
        return 1;
    }
    if (strncmp(p, "DISABLE ", 8) == 0) {
        char pkg[192];
        char *rest = p + 8;
        if (!next_token(&rest, pkg, sizeof(pkg))) { reply_err(o, "usage: DISABLE <pkg>"); return 1; }
        jxp_json_t *t = target_obj(pkg, 0);
        if (t) jxp_json_obj_set_bool(t, "enabled", 0);
        write_config_atomic();
        reply_ok(o);
        return 1;
    }
    if (strncmp(p, "RESET ", 6) == 0) {
        const char *pkg = p + 6;
        jxp_json_t *targets = (jxp_json_t *)jxp_json_get(g_cfg, "targets");
        if (targets) jxp_json_obj_remove(targets, pkg);
        write_config_atomic();
        reply_ok(o);
        return 1;
    }
    if (strncmp(p, "FPS ", 4) == 0) {
        char pkg[192], fps_s[32];
        char *rest = p + 4;
        if (next_token(&rest, pkg, sizeof(pkg)) && next_token(&rest, fps_s, sizeof(fps_s))) {
            int fps = atoi(fps_s);
            jxp_json_t *t = target_obj(pkg, 1);
            jxp_json_obj_set_bool(t, "enabled", 1);
            ensure_feature(t, "frame_pacing", "target_fps", fps);
            write_config_atomic();
            run_inject(pkg);
            reply_ok(o);
        } else reply_err(o, "usage: FPS <pkg> <n>");
        return 1;
    }
    if (strncmp(p, "SCALE ", 6) == 0) {
        char pkg[192], sc_s[32];
        char *rest = p + 6;
        if (next_token(&rest, pkg, sizeof(pkg)) && next_token(&rest, sc_s, sizeof(sc_s))) {
            double sc = strtod(sc_s, NULL);
            jxp_json_t *t = target_obj(pkg, 1);
            jxp_json_obj_set_bool(t, "enabled", 1);
            ensure_feature(t, "resolution_scale", "scale", sc);
            write_config_atomic();
            run_inject(pkg);
            reply_ok(o);
        } else reply_err(o, "usage: SCALE <pkg> <0.25-1.0>");
        return 1;
    }
    if (strncmp(p, "SHARPEN ", 8) == 0) {
        char pkg[192], sh_s[32];
        char *rest = p + 8;
        if (next_token(&rest, pkg, sizeof(pkg)) && next_token(&rest, sh_s, sizeof(sh_s))) {
            double sh = strtod(sh_s, NULL);
            jxp_json_t *t = target_obj(pkg, 1);
            jxp_json_obj_set_bool(t, "enabled", 1);
            ensure_feature(t, "postfx", "sharpen", sh);
            write_config_atomic();
            run_inject(pkg);
            reply_ok(o);
        } else reply_err(o, "usage: SHARPEN <pkg> <0.0-1.0>");
        return 1;
    }
    if (strncmp(p, "INJECT ", 7) == 0) {
        char pkg[192];
        char *rest = p + 7;
        if (!next_token(&rest, pkg, sizeof(pkg))) { reply_err(o, "usage: INJECT <pkg>"); return 1; }
        run_inject(pkg);
        reply_ok(o);
        return 1;
    }

    reply_err(o, "unknown command");
    return 1;
}

/* --------------------------------------------------------------- main loop */
static void serve_client(int cfd) {
    FILE *o = fdopen(cfd, "w");
    if (!o) { close(cfd); return; }
    char buf[16384];
    int r = 0;
    while (!g_stop && (r = read(cfd, buf, sizeof(buf) - 1)) > 0) {
        buf[r] = 0;
        char *cur = buf;
        char *nl;
        while ((nl = strchr(cur, '\n')) != NULL) {
            *nl = 0;
            handle_line(cur, o);
            fflush(o);
            cur = nl + 1;
        }
        /* keep leftover without newline for next read (best effort: ignore) */
        if (*cur) { handle_line(cur, o); fflush(o); }
    }
    fclose(o);
}

int main(void) {
    signal(SIGTERM, on_sig);
    signal(SIGINT, on_sig);

    mkdir(STATE_DIR, 0755);
    mkdir(JXP_STATE_DIR_OVERRIDE, 0755);
    load_config();
    JXP_LOG_INFO("jxp-mgr: started, config=%s", CONFIG);

    /* inject all enabled targets once at boot */
    inject_all_targets();

    int sfd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (sfd < 0) { JXP_LOG_ERR("jxp-mgr: socket: %s", strerror(errno)); return 1; }
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    /* abstract socket: leading NUL + name */
    addr.sun_path[0] = '\0';
    strncpy(addr.sun_path + 1, SOCK_NAME, sizeof(addr.sun_path) - 2);
    size_t alen = (size_t)(offsetof(struct sockaddr_un, sun_path) + 1 + strlen(SOCK_NAME));
    if (bind(sfd, (struct sockaddr *)&addr, alen) < 0) {
        JXP_LOG_ERR("jxp-mgr: bind: %s", strerror(errno));
        return 1;
    }
    listen(sfd, 8);
    JXP_LOG_INFO("jxp-mgr: listening on @%s", SOCK_NAME);

    while (!g_stop) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(sfd, &rfds);
        struct timeval tv = {1, 0};
        int n = select(sfd + 1, &rfds, NULL, NULL, &tv);
        if (n < 0) { if (errno == EINTR) continue; break; }
        if (n == 0) continue;
        int c = accept(sfd, NULL, NULL);
        if (c < 0) continue;
        serve_client(c);
    }

    JXP_LOG_INFO("jxp-mgr: stopping");
    if (g_cfg) jxp_json_free(g_cfg);
    close(sfd);
    return 0;
}
