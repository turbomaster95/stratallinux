#include "strata.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

int main(int argc, char **argv) {
    struct strata_config cfg;
    const char *conf = getenv("STRATA_CONFIG") ? getenv("STRATA_CONFIG") : STRATA_CONFIG_PATH;
    if (argc < 2) { fprintf(stderr, "usage: strata-ctl {status|check-config|hijack|unhijack|fetch|enable|disable|rescan}\n"); return 2; }
    if (strcmp(argv[1], "status") == 0 || strcmp(argv[1], "check-config") == 0) {
        if (argc == 3) conf = argv[2];
        if (strata_load_config(conf, &cfg) < 0) { perror("strata-ctl: config"); return 1; }
        printf("configuration: %s\nruntime: %s\nsocket: %s\n", conf, cfg.runtime_path, cfg.socket_path);
        for (size_t i = 0; i < cfg.count; ++i) printf("%s enabled=%s priority=%d root=%s\n", cfg.strata[i].name, cfg.strata[i].enabled ? "yes" : "no", cfg.strata[i].priority, cfg.strata[i].root);
        return 0;
    }
    fprintf(stderr, "strata-ctl: '%s' is not enabled in this prototype; boot and filesystem mutations are intentionally fail-closed. Use a VM integration build with transactional rollback before implementing this operation.\n", argv[1]);
    errno = ENOTSUP;
    return 2;
}
