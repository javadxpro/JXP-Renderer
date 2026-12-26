/*
 * Protocol tests for jxp-mgr.
 *
 * These drive the real daemon over its real UNIX socket, exactly as jxp-ctl and
 * the WebUI do. They exist because two bugs shipped once that nothing caught:
 *
 *   - `SET '{"json":...}'` answered "ERR invalid JSON object", so saving a
 *     configuration from the WebUI silently did nothing. The daemon did not
 *     strip the quotes that escapeshellarg() adds.
 *   - `ENABLE "com.x; rm -rf /"` answered "OK" and wrote "com.x;" into the
 *     config. The daemon never validated package names, so any caller could
 *     put arbitrary text into the configuration file.
 *
 * The daemon now validates names itself and accepts a quoted or bare JSON
 * payload; this test pins both behaviours down.
 */
#define _GNU_SOURCE
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>

static int pass = 0, fail = 0;

/* Send one command to the daemon and return its single-line reply. */
static int ask(const char *sock, const char *cmd, char *out, size_t outsz) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    addr.sun_path[0] = '\0';
    strncpy(addr.sun_path + 1, sock, sizeof(addr.sun_path) - 2);
    size_t alen = (size_t)(offsetof(struct sockaddr_un, sun_path) + 1 + strlen(sock));

    if (connect(fd, (struct sockaddr *)&addr, alen) < 0) { close(fd); return -1; }

    char line[8192];
    snprintf(line, sizeof(line), "%s\n", cmd);
    if (write(fd, line, strlen(line)) < 0) { close(fd); return -1; }

    size_t got = 0;
    while (got + 1 < outsz) {
        ssize_t r = read(fd, out + got, outsz - 1 - got);
        if (r <= 0) break;
        got += (size_t)r;
        out[got] = '\0';
        if (memchr(out, '\n', got)) break;
    }
    close(fd);
    while (got && (out[got-1] == '\n' || out[got-1] == '\r')) out[--got] = '\0';
    return 0;
}

static void expect(const char *sock, const char *label, const char *cmd,
                   const char *want, int want_exact) {
    char out[8192];
    if (ask(sock, cmd, out, sizeof(out)) != 0) {
        printf("FAIL  %-46s (daemon unreachable)\n", label);
        fail++;
        return;
    }
    int ok = want_exact ? (strcmp(out, want) == 0) : (strstr(out, want) != NULL);
    if (ok) {
        printf("PASS  %-46s -> %s\n", label, out);
        pass++;
    } else {
        printf("FAIL  %-46s -> got \"%s\", wanted %s\"%s\"\n",
               label, out, want_exact ? "" : "containing ", want);
        fail++;
    }
}

int main(int argc, char **argv) {
    const char *sock = (argc > 1) ? argv[1] : "jxp_renderer_test";

    /* --- basic liveness ------------------------------------------------ */
    expect(sock, "PING replies PONG", "PING", "PONG", 1);
    expect(sock, "STATUS is JSON", "STATUS", "\"global_enabled\"", 0);
    expect(sock, "GET returns the config", "GET", "\"version\"", 0);
    expect(sock, "unknown command is rejected", "NOSUCHTHING", "ERR ", 0);

    /* --- SET: the WebUI sends the JSON wrapped in single quotes --------- */
    expect(sock, "SET with single-quoted JSON",
           "SET '{\"version\":1,\"global\":{\"enabled\":true,\"log_level\":1},"
           "\"defaults\":{},\"targets\":{}}'", "OK", 1);
    expect(sock, "SET with double-quoted JSON",
           "SET \"{\\\"version\\\":1,\\\"global\\\":{\\\"enabled\\\":true,\\\"log_level\\\":2},"
           "\\\"defaults\\\":{},\\\"targets\\\":{}}\"", "OK", 1);
    expect(sock, "SET with bare JSON",
           "SET {\"version\":1,\"global\":{\"enabled\":true,\"log_level\":1},"
           "\"defaults\":{},\"targets\":{}}", "OK", 1);
    expect(sock, "SET rejects non-JSON", "SET not json at all", "ERR ", 0);
    expect(sock, "SET rejects a JSON array (must be an object)",
           "SET [1,2,3]", "ERR ", 0);
    expect(sock, "SET does not wipe the config on failure",
           "STATUS", "\"global_enabled\"", 0);

    /* --- package name validation --------------------------------------- */
    const char *bad[] = {
        "com.x; rm -rf /",
        "com.x|reboot",
        "com.x`id`",
        "com.x$(id)",
        "$(id)",
        "`id`",
        "com..x",
        ".com.x",
        "com.x.",
        "1com.x",
        "nodots",
        "",
        "com.x y",
    };
    for (size_t i = 0; i < sizeof(bad)/sizeof(bad[0]); i++) {
        char cmd[512], label[256];
        snprintf(cmd, sizeof(cmd), "ENABLE '%s'", bad[i]);
        snprintf(label, sizeof(label), "ENABLE rejects bad name '%s'", bad[i]);
        expect(sock, label, cmd, "ERR ", 0);
    }

    const char *good[] = {
        "com.example.game",
        "com.example.game_2",
        "com.x:remote",
        "a.b",
    };
    for (size_t i = 0; i < sizeof(good)/sizeof(good[0]); i++) {
        char cmd[512], label[256];
        snprintf(cmd, sizeof(cmd), "ENABLE %s", good[i]);
        snprintf(label, sizeof(label), "ENABLE accepts good name '%s'", good[i]);
        expect(sock, label, cmd, "OK", 1);
    }

    /* the injected nonsense must never reach the config file */
    {
        char out[8192];
        ask(sock, "GET", out, sizeof(out));
        if (strstr(out, "rm -rf") || strstr(out, "reboot") || strstr(out, "`id`")) {
            printf("FAIL  %-46s -> dangerous text found in the config!\n",
                   "config stays clean of rejected names");
            fail++;
        } else {
            printf("PASS  %-46s\n", "config stays clean of rejected names");
            pass++;
        }
    }

    /* --- the rest of the protocol -------------------------------------- */
    expect(sock, "GLOBAL 1", "GLOBAL 1", "OK", 1);
    expect(sock, "GLOBAL 0", "GLOBAL 0", "OK", 1);
    expect(sock, "FPS sets a rate", "FPS com.example.game 90", "OK", 1);
    expect(sock, "FPS rejects a bad name", "FPS 'com.x;id' 60", "ERR ", 0);
    expect(sock, "SCALE sets a factor", "SCALE com.example.game 0.75", "OK", 1);
    expect(sock, "SCALE rejects a bad name", "SCALE 'com.x;id' 0.5", "ERR ", 0);
    expect(sock, "SHARPEN is accepted or unknown (never fatal)",
           "SHARPEN com.example.game 0.4", "OK", 1);
    expect(sock, "RESET removes a target", "RESET com.example.game", "OK", 1);
    expect(sock, "RESET rejects a bad name", "RESET 'com.x;id'", "ERR ", 0);
    expect(sock, "DISABLE works", "DISABLE com.example.game_2", "OK", 1);
    expect(sock, "DISABLE rejects a bad name", "DISABLE 'com.x;id'", "ERR ", 0);
    expect(sock, "RELOAD keeps the config readable", "RELOAD", "OK", 1);
    expect(sock, "STATUS still valid at the end", "STATUS", "\"targets\"", 0);

    printf("-------------------------------------------\n");
    printf("daemon protocol: passed: %d   failed: %d\n", pass, fail);
    return fail ? 1 : 0;
}
