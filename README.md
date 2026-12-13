# Strata

A Linux multi-stratum prototype in C99. The initial release is deliberately a **VM-first, opt-in prototype**: it provides configuration parsing, command resolution/verification, a FUSE stub filesystem, invalidation IPC, and a boot-wrapper skeleton. It does not silently alter a host installation.

## Status

- `strat`: resolves commands in enabled strata and can execute them in a chroot.
- `strat verify`: checks availability without execution or invalidation.
- `stratbd`: libfuse3 stub filesystem plus a non-blocking UNIX datagram invalidation receiver.
- `strata-init`: mount-namespace and OverlayFS preparation, then `execve()` of the saved init.
- `strata-ctl`: configuration validation and status; destructive boot installation is intentionally not implemented in this prototype.
- `fetch`, `enable`, `disable`, `rescan`, `hijack`, and `unhijack` are reserved CLI verbs and fail closed with an explanatory message.

This is not yet a production-safe PID 1 replacement. In particular, shared mount setup, signal/reaping behavior, rollback journaling, init discovery, and bootloader-specific recovery need integration testing before enabling boot integration.

## Build

```sh
make
make check
```

`stratbd` requires `fuse3` development headers and `pkg-config`. The other binaries use libc and Linux kernel interfaces only. Static linking is optional (`STATIC=1`) and may not be supported by a system's static libc/libfuse packages.

## Configuration

`/var/lib/strata/strata.conf`:

```ini
[global]
socket=/run/strata/stratbd.sock
runtime=/run/strata

[stratum debian]
enabled=true
priority=10
root=/run/strata/root/strata/debian

[stratum arch]
enabled=true
priority=20
root=/run/strata/root/strata/arch
```

Lower priority numbers are searched first. The prototype accepts absolute root paths and stratum names containing only ASCII letters, digits, `_`, `-`, and `.`.

## Runtime layout

Persistent rootfs source trees belong under `/var/lib/strata/ro/<name>` and writable OverlayFS state under `/var/lib/strata/rw/<name>/{upper,work}`. Runtime merged roots are mounted under `/run/strata/root/strata/<name>`. `/run/strata/bin` is the only FUSE mount.

## Safe test sequence

1. Build and run `make check`.
2. Create disposable rootfs trees and a test config; never point the config at an important host root.
3. Run `strat verify sh` as an ordinary user to test resolution (execution requires root for chroot).
4. Run `stratbd` manually against a temporary mountpoint in a disposable VM with `/dev/fuse` available.
5. Test invalidation by sending a datagram containing a single command name to the configured socket.
6. Test `strata-init` only from a disposable VM snapshot with a known-good rescue boot entry.
7. Do not use the prototype's boot integration on a daily-driver system.

## Security and correctness notes

- `strat` uses `execve()` after `chroot()`; executable lookup is performed against configured root directories.
- `strat verify` never emits invalidations.
- The invalidation socket is non-blocking and best-effort.
- Cache updates use write-to-temp + `fsync()` + `rename()`.
- This prototype intentionally does not claim complete race-free per-command locking across multiple daemon processes; run exactly one `stratbd`.
- Do not expose the UNIX socket to untrusted users. The daemon checks peer credentials where supported.
- A stratum rootfs is executable code and must be treated as untrusted.


## Docker development environment

A Debian-based development image is provided for reproducible builds. On an Arch Linux host with Docker installed and running:

```sh
./scripts/dev.sh test
```

This builds the image, compiles all four programs, and runs `make check` in a network-disabled container. The project directory is bind-mounted so source edits remain on the host. The container does not start `strata-init` or change the host's boot configuration.

Other commands:

```sh
./scripts/dev.sh build  # Build the development image only
./scripts/dev.sh shell  # Open an interactive development shell
./scripts/dev.sh fuse   # Open a shell with /dev/fuse and extra container privileges
./scripts/dev.sh clean  # Remove the local development image
```

The `fuse` mode grants the container `SYS_ADMIN` and access to `/dev/fuse`; use it only for disposable FUSE experiments. It is not needed for compilation or `make check`. Docker itself must be installed and running on the host. The optional `.devcontainer/devcontainer.json` can also be used by compatible development environments.
