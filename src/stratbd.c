#define FUSE_USE_VERSION 31
#include "strata.h"
#include <fuse3/fuse.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <poll.h>
#include <time.h>

static char socket_path[STRATA_PATH_MAX] = STRATA_SOCKET;
static const char *strat_path = "/var/lib/strata/bin/strat";
static pthread_mutex_t cache_lock = PTHREAD_MUTEX_INITIALIZER;

static int valid_cmd(const char *s) { return strata_valid_name(s) && strcmp(s, ".") != 0 && strcmp(s, "..") != 0; }
static int stub_getattr(const char *path, struct stat *st, struct fuse_file_info *fi) {
    (void)fi; memset(st, 0, sizeof(*st));
    if (strcmp(path, "/") == 0) { st->st_mode = S_IFDIR | 0755; st->st_nlink = 2; return 0; }
    if (path[0] == '/' && valid_cmd(path + 1)) { st->st_mode = S_IFLNK | 0777; st->st_nlink = 1; st->st_size = (off_t)strlen(strat_path); return 0; }
    return -ENOENT;
}
static int stub_readlink(const char *path, char *buf, size_t size) {
    if (path[0] != '/' || !valid_cmd(path + 1)) return -ENOENT;
    if (size == 0) return -EINVAL;
    (void)snprintf(buf, size, "%s", strat_path);
    return 0;
}
static int stub_readdir(const char *path, void *buf, fuse_fill_dir_t filler, off_t off, struct fuse_file_info *fi, enum fuse_readdir_flags flags) {
    (void)off; (void)fi; (void)flags;
    if (strcmp(path, "/") != 0) return -ENOENT;
    filler(buf, ".", NULL, 0, 0); filler(buf, "..", NULL, 0, 0);
    return 0;
}
static int stub_open(const char *path, struct fuse_file_info *fi) { (void)fi; return (path[0] == '/' && valid_cmd(path + 1)) ? 0 : -ENOENT; }
static const struct fuse_operations ops = { .getattr = stub_getattr, .readlink = stub_readlink, .readdir = stub_readdir, .open = stub_open };

static int verify_command(const char *cmd) {
    pid_t pid = fork(); int status = 0;
    if (pid < 0) return -1;
    if (pid == 0) { execl(strat_path, "strat", "verify", cmd, (char *)NULL); _exit(127); }
    {
        struct timespec start, now; clock_gettime(CLOCK_MONOTONIC, &start);
        for (;;) {
            pid_t r = waitpid(pid, &status, WNOHANG);
            if (r == pid) return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
            if (r < 0 && errno != EINTR) return -1;
            clock_gettime(CLOCK_MONOTONIC, &now);
            if ((now.tv_sec - start.tv_sec) * 1000L + (now.tv_nsec - start.tv_nsec) / 1000000L > 1500) { (void)kill(pid, SIGKILL); (void)waitpid(pid, &status, 0); return -1; }
            usleep(10000);
        }
    }
}
static void *invalidation_worker(void *unused) {
    int fd; struct sockaddr_un addr; char cmd[STRATA_NAME_MAX];
    (void)unused;
    fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return NULL;
    memset(&addr, 0, sizeof(addr)); addr.sun_family = AF_UNIX;
    (void)snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", socket_path);
    (void)unlink(socket_path);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) { close(fd); return NULL; }
    (void)chmod(socket_path, 0600);
    for (;;) {
        ssize_t n = recv(fd, cmd, sizeof(cmd) - 1, 0);
        if (n < 0) { if (errno == EINTR) continue; break; }
        cmd[n] = '\0';
        if (!valid_cmd(cmd)) continue;
        pthread_mutex_lock(&cache_lock);
        if (verify_command(cmd) == 1) {
            char cache_tmp[STRATA_PATH_MAX];
            int cfd;
            (void)snprintf(cache_tmp, sizeof(cache_tmp), "%s.tmp", STRATA_CACHE);
            cfd = open(cache_tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
            if (cfd >= 0) { (void)fsync(cfd); close(cfd); (void)rename(cache_tmp, STRATA_CACHE); }
        }
        pthread_mutex_unlock(&cache_lock);
    }
    close(fd); return NULL;
}
int main(int argc, char **argv) {
    pthread_t worker;
    if (argc < 2) { fprintf(stderr, "usage: stratbd <mountpoint> [fuse options]\n"); return 2; }
    {
        pthread_attr_t attr; pthread_attr_init(&attr); pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        if (pthread_create(&worker, &attr, invalidation_worker, NULL) != 0) { perror("stratbd: pthread_create"); pthread_attr_destroy(&attr); return 1; }
        pthread_attr_destroy(&attr);
    }
    return fuse_main(argc, argv, &ops, NULL);
}
