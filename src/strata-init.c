#include "strata.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <signal.h>
#include <limits.h>

static int make_dir(const char *p, mode_t mode) { if (mkdir(p, mode) == 0 || errno == EEXIST) return 0; return -1; }
static int make_path(const char *path, mode_t mode) { char tmp[STRATA_PATH_MAX]; size_t i, n = strlen(path); if (!n || n >= sizeof(tmp) || path[0] != '/') { errno = EINVAL; return -1; } memcpy(tmp, path, n + 1); for (i = 1; i <= n; ++i) if (tmp[i] == '/' || tmp[i] == 0) { char saved = tmp[i]; tmp[i] = 0; if (mkdir(tmp, mode) < 0 && errno != EEXIST) return -1; tmp[i] = saved; } return 0; }

int main(int argc, char **argv) {
    struct strata_config cfg;
    size_t i, mounted_count = 0;
    char mounted[STRATA_MAX_STRATA][STRATA_PATH_MAX];
    int runtime_mounted = 0;
    pid_t daemon_pid = -1;
    const char *init_path = "/var/lib/strata/orig_init";
    (void)argc; (void)argv;
    if (getpid() != 1) { fprintf(stderr, "strata-init: refusing to run outside PID 1\n"); return 1; }
    if (strata_load_config(STRATA_CONFIG_PATH, &cfg) < 0) { perror("strata-init: config"); goto fallback; }
    if (mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL) < 0) { perror("strata-init: mount propagation"); goto fallback; }
    if (make_dir("/run/strata", 0755) < 0) { perror("strata-init: mkdir"); goto fallback; }
    if (mount("strata", "/run/strata", "tmpfs", MS_NOSUID | MS_NODEV, "mode=0755,size=16m") == 0) runtime_mounted = 1; else if (errno != EBUSY) { perror("strata-init: tmpfs"); goto fallback; }
    if (make_dir("/run/strata/bin", 0755) < 0 || make_dir("/run/strata/root", 0755) < 0 || make_dir("/run/strata/root/strata", 0755) < 0) { perror("strata-init: runtime dirs"); goto fallback; }
    for (i = 0; i < cfg.count; ++i) {
        const struct stratum *s = &cfg.strata[i];
        char source[STRATA_PATH_MAX], target[STRATA_PATH_MAX], upper[STRATA_PATH_MAX], work[STRATA_PATH_MAX];
        struct stat lower_st;
        if (!s->enabled) continue;
        if (strncmp(s->root, "/run/strata/root/strata/", 24) != 0) { fprintf(stderr, "strata-init: refusing stratum root outside /run/strata/root/strata/: %s\n", s->root); goto fallback; }
        if (snprintf(source, sizeof(source), "/var/lib/strata/ro/%s", s->name) >= (int)sizeof(source) || snprintf(target, sizeof(target), "%s", s->root) >= (int)sizeof(target) || snprintf(upper, sizeof(upper), "/var/lib/strata/rw/%s/upper", s->name) >= (int)sizeof(upper) || snprintf(work, sizeof(work), "/var/lib/strata/rw/%s/work", s->name) >= (int)sizeof(work)) { errno = ENAMETOOLONG; perror("strata-init: path"); goto fallback; }
        if (stat(source, &lower_st) < 0 || !S_ISDIR(lower_st.st_mode) || make_path(target, 0755) < 0 || make_path(upper, 0755) < 0 || make_path(work, 0755) < 0) { perror("strata-init: stratum directories"); goto fallback; }
        {
            char opts[STRATA_PATH_MAX * 3 + 64];
            if (snprintf(opts, sizeof(opts), "lowerdir=%s,upperdir=%s,workdir=%s", source, upper, work) >= (int)sizeof(opts)) { errno = ENAMETOOLONG; goto fallback; }
            if (mount("overlay", target, "overlay", 0, opts) < 0) { perror("strata-init: overlay mount"); goto fallback; }
            if (mounted_count < STRATA_MAX_STRATA) { (void)snprintf(mounted[mounted_count], sizeof(mounted[mounted_count]), "%s", target); ++mounted_count; }
        }
    }
    if (access("/var/lib/strata/bin/stratbd", X_OK) == 0) {
        pid_t child = fork();
        if (child == 0) { execl("/var/lib/strata/bin/stratbd", "stratbd", "-f", "/run/strata/bin", (char *)NULL); _exit(127); }
        if (child < 0) { perror("strata-init: fork stratbd"); goto fallback; }
        daemon_pid = child;
    }
    execv(init_path, (char *const[]){(char *)init_path, NULL});
    perror("strata-init: exec original init");
fallback:
    if (daemon_pid > 0) { (void)kill(daemon_pid, SIGTERM); (void)waitpid(daemon_pid, NULL, 0); daemon_pid = -1; }
    while (mounted_count > 0) { --mounted_count; if (umount2(mounted[mounted_count], MNT_DETACH) < 0) perror("strata-init: rollback overlay"); }
    if (runtime_mounted && umount2("/run/strata", MNT_DETACH) < 0) perror("strata-init: rollback runtime tmpfs");
    fprintf(stderr, "strata-init: setup failed; attempting saved init fallback\n");
    execv(init_path, (char *const[]){(char *)init_path, NULL});
    perror("strata-init: saved init unavailable");
    for (;;) pause();
}
