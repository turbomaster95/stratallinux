#!/usr/bin/env bash
set -Eeuo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
IMAGE="${STRATA_DEV_IMAGE:-strata-dev:local}"

usage() { printf 'Usage: %s [build|test|shell|fuse|clean]\n' "$0"; }

build_image() { docker build -t "$IMAGE" "$ROOT"; }

case "${1:-test}" in
    build)
        build_image
        ;;
    test)
        build_image
        docker run --rm --network none --read-only --tmpfs /tmp:rw,nosuid,nodev,size=64m -v "$ROOT:/work" -w /work "$IMAGE" bash -lc 'make clean && make && make check'
        ;;
    shell)
        build_image
        docker run --rm -it --network none -v "$ROOT:/work" -w /work "$IMAGE" bash
        ;;
    fuse)
        build_image
        if [[ ! -e /dev/fuse ]]; then
            printf 'Error: /dev/fuse is unavailable on the host. Load the fuse kernel module and try again.\n' >&2
            exit 1
        fi
        docker run --rm -it --network none --device /dev/fuse --cap-add SYS_ADMIN --security-opt apparmor:unconfined -v "$ROOT:/work" -w /work "$IMAGE" bash
        ;;
    clean)
        docker image rm "$IMAGE"
        ;;
    -h|--help|help)
        usage
        ;;
    *)
        usage >&2
        exit 2
        ;;
esac
