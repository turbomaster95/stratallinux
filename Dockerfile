FROM debian:bookworm-slim

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential \
    ca-certificates \
    pkg-config \
    libfuse3-dev \
    fuse3 \
    git \
    gdb \
    strace \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /work

CMD ["bash"]
