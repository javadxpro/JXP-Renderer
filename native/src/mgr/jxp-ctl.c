/*
 * jxp-ctl — thin client for the JXP-Renderer manager daemon.
 *
 *   jxp-ctl <command> [args...]
 *
 * Connects to the daemon's abstract unix socket (@jxp_renderer), sends one
 * command line, prints the reply. Used by the `jxp` shell wrapper and by the
 * Magisk WebUI (through the bridge script).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <unistd.h>
#include <errno.h>
#include <sys/socket.h>
#include <sys/un.h>

#include "jxp_common.h"

static int connect_mgr(void) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    addr.sun_path[0] = '\0';
    /* same override the daemon honours, so a test can drive its own instance */
    const char *sname = getenv(JXP_SOCK_NAME_ENV);
    if (!sname || !*sname) sname = JXP_SOCK_NAME;
    strncpy(addr.sun_path + 1, sname, sizeof(addr.sun_path) - 2);
    size_t alen = (size_t)(offsetof(struct sockaddr_un, sun_path) + 1 + strlen(sname));
    if (connect(fd, (struct sockaddr *)&addr, alen) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

int main(int argc, char **argv) {
    char line[8192];
    line[0] = '\0';
    for (int i = 1; i < argc; i++) {
        if (i > 1) strncat(line, " ", sizeof(line) - strlen(line) - 2);
        strncat(line, argv[i], sizeof(line) - strlen(line) - 2);
    }
    if (!line[0]) snprintf(line, sizeof(line), "PING");
    strncat(line, "\n", sizeof(line) - strlen(line) - 2);

    int fd = connect_mgr();
    if (fd < 0) {
        fprintf(stderr, "ERR daemon not running (start it: su -c 'sh /data/adb/modules/jxp_renderer/bin/jxp-service.sh start')\n");
        return 2;
    }
    if (write(fd, line, strlen(line)) < 0) {
        fprintf(stderr, "ERR write failed: %s\n", strerror(errno));
        close(fd);
        return 2;
    }
    char buf[65536];
    int r;
    while ((r = read(fd, buf, sizeof(buf) - 1)) > 0) {
        buf[r] = '\0';
        fputs(buf, stdout);
        if (memchr(buf, '\n', (size_t)r)) break; /* one reply per command */
    }
    close(fd);
    return 0;
}
