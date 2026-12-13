#ifndef STRATA_H
#define STRATA_H

#include <stddef.h>

#define STRATA_CONFIG_PATH "/var/lib/strata/strata.conf"
#define STRATA_RUNTIME "/run/strata"
#define STRATA_SOCKET "/run/strata/stratbd.sock"
#define STRATA_CACHE "/run/strata/stubs.tsv"
#define STRATA_MAX_STRATA 64
#define STRATA_NAME_MAX 64
#define STRATA_PATH_MAX 4096
#define STRATA_LINE_MAX 8192

struct stratum {
    char name[STRATA_NAME_MAX];
    char root[STRATA_PATH_MAX];
    int enabled;
    int priority;
};

struct strata_config {
    char socket_path[STRATA_PATH_MAX];
    char runtime_path[STRATA_PATH_MAX];
    size_t count;
    struct stratum strata[STRATA_MAX_STRATA];
};

int strata_load_config(const char *path, struct strata_config *cfg);
int strata_valid_name(const char *s);
int strata_resolve(const struct strata_config *cfg, const char *cmd, char *out, size_t outsz, char *stratum, size_t stratum_sz);
int strata_send_invalidation(const char *socket_path, const char *cmd);
int strata_write_all(int fd, const void *buf, size_t len);

#endif
