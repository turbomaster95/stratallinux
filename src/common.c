
#include "strata.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <unistd.h>
#include <limits.h>

static const char *command_dirs[] = { "bin", "sbin", "usr/bin", "usr/sbin", "." };

int strata_valid_name(const char *s) {
    size_t i;
    if (!s || !*s) return 0;
    for (i = 0; s[i]; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (i >= STRATA_NAME_MAX - 1) return 0;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) return 0;
    }
    return 1;
}

int strata_write_all(int fd, const void *buf, size_t len) {
    const char *p = (const char *)buf;
    while (len) {
        ssize_t n = write(fd, p, len);
        if (n < 0) { if (errno == EINTR) continue; return -1; }
        if (n == 0) { errno = EIO; return -1; }
        p += (size_t)n;
        len -= (size_t)n;
    }
    return 0;
}

int strata_load_config(const char *path, struct strata_config *cfg) {
    FILE *fp;
    char line[STRATA_LINE_MAX];
    struct stratum *cur = NULL;
    memset(cfg, 0, sizeof(*cfg));
    (void)snprintf(cfg->socket_path, sizeof(cfg->socket_path), "%s", STRATA_SOCKET);
    (void)snprintf(cfg->runtime_path, sizeof(cfg->runtime_path), "%s", STRATA_RUNTIME);
    fp = fopen(path, "r");
    if (!fp) return -1;
    while (fgets(line, sizeof(line), fp)) {
        char *p = line, *eq, *end;
        while (*p == ' ' || *p == '\t') ++p;
        end = p + strlen(p);
        while (end > p && (end[-1] == '\n' || end[-1] == '\r' || end[-1] == ' ' || end[-1] == '\t')) *--end = '\0';
        if (!*p || *p == '#' || *p == ';') continue;
        if (*p == '[') {
            char name[STRATA_NAME_MAX];
            if (sscanf(p, "[stratum %63[^]]]", name) == 1) {
                if (!strata_valid_name(name) || cfg->count >= STRATA_MAX_STRATA) { fclose(fp); errno = EINVAL; return -1; }
                cur = &cfg->strata[cfg->count++];
                memset(cur, 0, sizeof(*cur));
                (void)snprintf(cur->name, sizeof(cur->name), "%s", name);
                cur->priority = 100;
            } else if (strcmp(p, "[global]") == 0) cur = NULL;
            else { fclose(fp); errno = EINVAL; return -1; }
            continue;
        }
        eq = strchr(p, '=');
        if (!eq) { fclose(fp); errno = EINVAL; return -1; }
        *eq++ = '\0';
        while (*eq == ' ' || *eq == '\t') ++eq;
        end = p + strlen(p);
        while (end > p && (end[-1] == ' ' || end[-1] == '\t')) *--end = '\0';
        if (!cur) {
            if (strcmp(p, "socket") == 0) { if (strlen(eq) >= sizeof(cfg->socket_path)) { fclose(fp); errno = ENAMETOOLONG; return -1; } strcpy(cfg->socket_path, eq); }
            else if (strcmp(p, "runtime") == 0) { if (strlen(eq) >= sizeof(cfg->runtime_path)) { fclose(fp); errno = ENAMETOOLONG; return -1; } strcpy(cfg->runtime_path, eq); }
        } else {
            if (strcmp(p, "enabled") == 0) cur->enabled = (strcmp(eq, "true") == 0 || strcmp(eq, "yes") == 0 || strcmp(eq, "1") == 0);
            else if (strcmp(p, "priority") == 0) cur->priority = atoi(eq);
            else if (strcmp(p, "root") == 0) { if (eq[0] != '/' || strlen(eq) >= sizeof(cur->root)) { fclose(fp); errno = EINVAL; return -1; } strcpy(cur->root, eq); }
        }
    }
    if (ferror(fp)) { int e = errno; fclose(fp); errno = e; return -1; }
    fclose(fp);
    return 0;
}

static int executable_in_root(const struct stratum *s, const char *cmd, char *candidate, size_t candidate_size) {
    struct stat st;
    char *root_real, *file_real;
    size_t root_len, i;
    int found = 0;
    for (i = 0; i < sizeof(command_dirs) / sizeof(command_dirs[0]); ++i) {
        int n;
        if (strcmp(command_dirs[i], ".") == 0) n = snprintf(candidate, candidate_size, "%s/%s", s->root, cmd);
        else n = snprintf(candidate, candidate_size, "%s/%s/%s", s->root, command_dirs[i], cmd);
        if (n < 0 || (size_t)n >= candidate_size) continue;
        if (access(candidate, X_OK) < 0 || stat(candidate, &st) < 0 || !S_ISREG(st.st_mode)) continue;
        found = 1;
        break;
    }
    if (!found) return 0;
    root_real = realpath(s->root, NULL);
    file_real = realpath(candidate, NULL);
    if (!root_real || !file_real) { free(root_real); free(file_real); return 0; }
    root_len = strlen(root_real);
    if (strncmp(file_real, root_real, root_len) != 0 || file_real[root_len] != '/') { free(root_real); free(file_real); errno = EACCES; return 0; }
    if (strlen(file_real) >= candidate_size) { free(root_real); free(file_real); errno = ENAMETOOLONG; return 0; }
    strcpy(candidate, file_real);
    free(root_real);
    free(file_real);
    return 1;
}

int strata_resolve(const struct strata_config *cfg, const char *cmd, char *out, size_t outsz, char *stratum, size_t stratum_sz) {
    size_t i;
    int best = INT_MAX;
    char candidate[STRATA_PATH_MAX];
    if (!cfg || !out || !stratum || !outsz || !stratum_sz || !strata_valid_name(cmd) || strchr(cmd, '/') || strcmp(cmd, ".") == 0 || strcmp(cmd, "..") == 0) { errno = EINVAL; return -1; }
    for (i = 0; i < cfg->count; ++i) {
        const struct stratum *s = &cfg->strata[i];
        if (!s->enabled || !s->root[0] || s->priority > best) continue;
        if (executable_in_root(s, cmd, candidate, sizeof(candidate)) && s->priority < best) best = s->priority;
    }
    if (best == INT_MAX) { errno = ENOENT; return -1; }
    for (i = 0; i < cfg->count; ++i) {
        const struct stratum *s = &cfg->strata[i];
        if (!s->enabled || s->priority != best || !s->root[0]) continue;
        if (executable_in_root(s, cmd, candidate, sizeof(candidate))) {
            if (snprintf(out, outsz, "%s", candidate) >= (int)outsz || snprintf(stratum, stratum_sz, "%s", s->name) >= (int)stratum_sz) { errno = ENAMETOOLONG; return -1; }
            return 0;
        }
    }
    errno = ENOENT;
    return -1;
}

int strata_send_invalidation(const char *socket_path, const char *cmd) {
    int fd;
    struct sockaddr_un addr;
    size_t n;
    if (!socket_path || !cmd || strlen(socket_path) >= sizeof(addr.sun_path) || strlen(cmd) >= STRATA_NAME_MAX) { errno = EINVAL; return -1; }
    fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    (void)snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", socket_path);
    n = strlen(cmd);
    if (sendto(fd, cmd, n, MSG_DONTWAIT | MSG_NOSIGNAL, (struct sockaddr *)&addr, sizeof(addr)) < 0) { int e = errno; close(fd); errno = e; return -1; }
    close(fd);
    return 0;
}
