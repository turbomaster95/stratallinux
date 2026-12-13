
#define FUSE_USE_VERSION 31
#include "strata.h"
#include <fuse3/fuse.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <limits.h>

struct daemon_state { struct strata_config config; char strat_path[STRATA_PATH_MAX]; char config_path[STRATA_PATH_MAX]; char socket_path[108]; pthread_rwlock_t config_lock; };

static const char *command_dirs[] = { "bin", "sbin", "usr/bin", "usr/sbin", "." };

static int valid_cmd(const char *name) { return strata_valid_name(name) && strcmp(name, ".") != 0 && strcmp(name, "..") != 0; }
static struct daemon_state *state_from_context(void) { struct fuse_context *ctx = fuse_get_context(); return ctx ? (struct daemon_state *)ctx->private_data : NULL; }

static int resolve_visible(struct daemon_state *state, const char *name, char *resolved, size_t resolved_size) {
    char stratum[STRATA_NAME_MAX];
    int rc;
    if (!state || !valid_cmd(name)) return -ENOENT;
    (void)pthread_rwlock_rdlock(&state->config_lock);
    rc = strata_resolve(&state->config, name, resolved, resolved_size, stratum, sizeof(stratum));
    (void)pthread_rwlock_unlock(&state->config_lock);
    if (rc < 0) return errno == ENAMETOOLONG ? -ENAMETOOLONG : -ENOENT;
    return 0;
}

static int stratbd_getattr(const char *path, struct stat *st, struct fuse_file_info *fi) {
    struct daemon_state *state = state_from_context();
    char resolved[STRATA_PATH_MAX];
    (void)fi;
    memset(st, 0, sizeof(*st));
    if (strcmp(path, "/") == 0) { st->st_mode = S_IFDIR | 0555; st->st_nlink = 2; return 0; }
    if (path[0] != '/' || strchr(path + 1, '/')) return -ENOENT;
    if (resolve_visible(state, path + 1, resolved, sizeof(resolved)) < 0) return -ENOENT;
    st->st_mode = S_IFLNK | 0777;
    st->st_nlink = 1;
    st->st_size = (off_t)strlen(state->strat_path);
    st->st_uid = getuid();
    st->st_gid = getgid();
    return 0;
}

static int stratbd_readlink(const char *path, char *buf, size_t size) {
    struct daemon_state *state = state_from_context();
    char resolved[STRATA_PATH_MAX];
    size_t n;
    if (!state || path[0] != '/' || strchr(path + 1, '/') || resolve_visible(state, path + 1, resolved, sizeof(resolved)) < 0) return -ENOENT;
    if (size == 0) return -EINVAL;
    n = strlen(state->strat_path);
    if (n >= size) n = size - 1;
    memcpy(buf, state->strat_path, n);
    buf[n] = '\0';
    return 0;
}

static int name_seen(char **names, size_t count, const char *name) { size_t i; for (i = 0; i < count; ++i) if (strcmp(names[i], name) == 0) return 1; return 0; }

static int add_command(char ***names, size_t *count, size_t *capacity, const char *name) {
    char **next;
    if (name_seen(*names, *count, name)) return 0;
    if (*count == *capacity) {
        size_t next_capacity = *capacity ? *capacity * 2 : 32;
        next = realloc(*names, next_capacity * sizeof(**names));
        if (!next) return -ENOMEM;
        *names = next;
        *capacity = next_capacity;
    }
    (*names)[*count] = strdup(name);
    if (!(*names)[*count]) return -ENOMEM;
    ++*count;
    return 0;
}

static int stratbd_readdir(const char *path, void *buffer, fuse_fill_dir_t filler, off_t offset, struct fuse_file_info *fi, enum fuse_readdir_flags flags) {
    struct daemon_state *state = state_from_context();
    char **names = NULL;
    size_t count = 0, capacity = 0, i, j;
    int result = 0;
    (void)fi;
    (void)flags;
    if (strcmp(path, "/") != 0) return -ENOENT;
    if (!state) return -EIO;
    (void)pthread_rwlock_rdlock(&state->config_lock);
    if (offset < 1 && filler(buffer, ".", NULL, 1, 0) != 0) goto done;
    if (offset < 2 && filler(buffer, "..", NULL, 2, 0) != 0) goto done;
    for (i = 0; i < state->config.count && result == 0; ++i) {
        const struct stratum *stratum = &state->config.strata[i];
        if (!stratum->enabled || !stratum->root[0]) continue;
        for (j = 0; j < sizeof(command_dirs) / sizeof(command_dirs[0]) && result == 0; ++j) {
            char dirpath[STRATA_PATH_MAX];
            DIR *dir;
            struct dirent *entry;
            int n = strcmp(command_dirs[j], ".") == 0 ? snprintf(dirpath, sizeof(dirpath), "%s", stratum->root) : snprintf(dirpath, sizeof(dirpath), "%s/%s", stratum->root, command_dirs[j]);
            if (n < 0 || (size_t)n >= sizeof(dirpath)) continue;
            dir = opendir(dirpath);
            if (!dir) continue;
            while ((entry = readdir(dir)) != NULL) {
                char resolved[STRATA_PATH_MAX], selected_stratum[STRATA_NAME_MAX];
                if (!valid_cmd(entry->d_name) || name_seen(names, count, entry->d_name)) continue;
                if (strata_resolve(&state->config, entry->d_name, resolved, sizeof(resolved), selected_stratum, sizeof(selected_stratum)) < 0) continue;
                if (add_command(&names, &count, &capacity, entry->d_name) < 0) { result = -ENOMEM; break; }
            }
            closedir(dir);
        }
    }
    if (result == 0) {
        for (i = 0; i < count; ++i) {
            off_t next_offset = (off_t)i + 3;
            if (next_offset <= offset) continue;
            if (filler(buffer, names[i], NULL, next_offset, 0) != 0) break;
        }
    }
done:
    for (i = 0; i < count; ++i) free(names[i]);
    free(names);
    (void)pthread_rwlock_unlock(&state->config_lock);
    return result;
}

static void *invalidation_worker(void *argument) {
    struct daemon_state *state = argument;
    struct sockaddr_un address;
    char command[STRATA_NAME_MAX];
    int fd;
    if (strlen(state->socket_path) >= sizeof(address.sun_path)) { fprintf(stderr, "stratbd: invalidation socket path is too long\n"); return NULL; }
    fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) { perror("stratbd: socket"); return NULL; }
    memset(&address, 0, sizeof(address));
    address.sun_family = AF_UNIX;
    memcpy(address.sun_path, state->socket_path, strlen(state->socket_path) + 1);
    (void)unlink(state->socket_path);
    if (bind(fd, (struct sockaddr *)&address, sizeof(address)) < 0) { perror("stratbd: bind invalidation socket"); close(fd); return NULL; }
    (void)chmod(state->socket_path, 0600);
    for (;;) {
        ssize_t length = recv(fd, command, sizeof(command) - 1, 0);
        if (length < 0) { if (errno == EINTR) continue; perror("stratbd: recv"); break; }
        command[length] = '\0';
        if (strcmp(command, "*") == 0) {
            struct strata_config next;
            if (strata_load_config(state->config_path, &next) < 0) perror("stratbd: reload configuration");
            else if (strcmp(next.socket_path, state->socket_path) != 0) fprintf(stderr, "stratbd: configuration reload rejected because the active socket path changed\n");
            else { (void)pthread_rwlock_wrlock(&state->config_lock); state->config = next; (void)pthread_rwlock_unlock(&state->config_lock); }
        }
    }
    (void)unlink(state->socket_path);
    close(fd);
    return NULL;
}

static void *stratbd_init(struct fuse_conn_info *connection, struct fuse_config *config) {
    (void)connection;
    config->entry_timeout = 0.0;
    config->attr_timeout = 0.0;
    config->negative_timeout = 0.0;
    config->kernel_cache = 0;
    return state_from_context();
}

static const struct fuse_operations operations = { .getattr = stratbd_getattr, .readlink = stratbd_readlink, .readdir = stratbd_readdir, .init = stratbd_init };

int main(int argc, char **argv) {
    struct daemon_state state;
    pthread_t worker;
    int fuse_status;
    const char *config_path = getenv("STRATA_CONFIG");
    const char *strat_path = getenv("STRATA_STRAT_PATH");
    if (argc < 2) { fprintf(stderr, "usage: stratbd <mountpoint> [fuse options]\n"); return 2; }
    memset(&state, 0, sizeof(state));
    if (!config_path || !*config_path) config_path = STRATA_CONFIG_PATH;
    if (!strat_path || !*strat_path) strat_path = "/var/lib/strata/bin/strat";
    if (strlen(config_path) >= sizeof(state.config_path)) { fprintf(stderr, "stratbd: configuration path is too long\n"); return 1; }
    memcpy(state.config_path, config_path, strlen(config_path) + 1);
    if (strata_load_config(config_path, &state.config) < 0) { perror("stratbd: configuration"); return 1; }
    if (strlen(state.config.socket_path) >= sizeof(state.socket_path)) { fprintf(stderr, "stratbd: invalidation socket path is too long\n"); return 1; }
    memcpy(state.socket_path, state.config.socket_path, strlen(state.config.socket_path) + 1);
    if (strlen(strat_path) >= sizeof(state.strat_path)) { fprintf(stderr, "stratbd: strat executable path is too long\n"); return 1; }
    memcpy(state.strat_path, strat_path, strlen(strat_path) + 1);
    if (pthread_rwlock_init(&state.config_lock, NULL) != 0) { fprintf(stderr, "stratbd: could not initialize configuration lock\n"); return 1; }
    if (pthread_create(&worker, NULL, invalidation_worker, &state) != 0) { fprintf(stderr, "stratbd: could not start invalidation worker\n"); (void)pthread_rwlock_destroy(&state.config_lock); return 1; }
    fuse_status = fuse_main(argc, argv, &operations, &state);
    (void)pthread_cancel(worker);
    (void)pthread_join(worker, NULL);
    (void)unlink(state.socket_path);
    (void)pthread_rwlock_destroy(&state.config_lock);
    return fuse_status;
}
