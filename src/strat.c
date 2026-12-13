#include "strata.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <limits.h>

extern char **environ;

int main(int argc, char **argv) {
    struct strata_config cfg;
    char path[STRATA_PATH_MAX], name[STRATA_NAME_MAX], target[STRATA_PATH_MAX], cwd[STRATA_PATH_MAX];
    const char *cmd, *base, *bin_path = getenv("STRATA_BIN_PATH");
    int verify = 0, invoked_as_stub = 0;
    size_t i, rootlen;
    if (!bin_path || !*bin_path) bin_path = "/run/strata/bin";
    { size_t bin_len = strlen(bin_path); if (strncmp(argv[0], bin_path, bin_len) == 0 && argv[0][bin_len] == '/' && argv[0][bin_len + 1]) { base = argv[0] + bin_len + 1; cmd = base; invoked_as_stub = 1; if (!strata_valid_name(cmd)) { fprintf(stderr, "strat: invalid stub invocation\n"); return 2; } } else {
        if (argc < 2) { fprintf(stderr, "usage: strat [verify] <command> [args...]\n"); return 2; }
        if (strcmp(argv[1], "verify") == 0) { verify = 1; if (argc != 3) { fprintf(stderr, "usage: strat verify <command>\n"); return 2; } cmd = argv[2]; }
        else cmd = argv[1];
    } }
    if (strata_load_config(getenv("STRATA_CONFIG") ? getenv("STRATA_CONFIG") : STRATA_CONFIG_PATH, &cfg) < 0) { perror("strat: configuration"); return 2; }
    if (strata_resolve(&cfg, cmd, path, sizeof(path), name, sizeof(name)) < 0) {
        if (verify) { fprintf(stderr, "command not found\n"); return 1; }
        fprintf(stderr, "%s: command not found\n", cmd);
        (void)strata_send_invalidation(cfg.socket_path, cmd);
        return 127;
    }
    if (verify) return 0;
    if (geteuid() != 0) { fprintf(stderr, "strat: executing a stratum requires root (chroot)\n"); return 126; }
    for (i = 0; i < cfg.count; ++i) if (strcmp(cfg.strata[i].name, name) == 0) break;
    if (i == cfg.count) { fprintf(stderr, "strat: resolved stratum disappeared from configuration\n"); return 126; }
    rootlen = strlen(cfg.strata[i].root);
    if (strncmp(path, cfg.strata[i].root, rootlen) != 0 || path[rootlen] != '/') { fprintf(stderr, "strat: resolver returned an invalid path\n"); return 126; }
    if (snprintf(target, sizeof(target), "%s", path + rootlen) >= (int)sizeof(target)) { errno = ENAMETOOLONG; perror("strat: target"); return 126; }
    if (!getcwd(cwd, sizeof(cwd))) (void)snprintf(cwd, sizeof(cwd), "/");
    if (chdir(cfg.strata[i].root) < 0 || chroot(cfg.strata[i].root) < 0) { perror("strat: chroot"); return 126; }
    if (strncmp(cwd, "/home/", 6) == 0 || strncmp(cwd, "/tmp/", 5) == 0 || strcmp(cwd, "/home") == 0 || strcmp(cwd, "/tmp") == 0) { if (chdir(cwd) < 0 && chdir("/") < 0) { perror("strat: chdir"); return 126; } }
    else if (chdir("/") < 0) { perror("strat: chdir"); return 126; }
    if (invoked_as_stub) {
        argv[0] = (char *)cmd;
        execve(target, argv, environ);
    } else {
        argv += 1;
        argv[0] = (char *)cmd;
        execve(target, argv, environ);
    }
    perror("strat: execve");
    return errno == ENOENT ? 127 : 126;
}
