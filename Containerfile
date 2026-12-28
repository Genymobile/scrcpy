# Build environment for a Debian testing client build (system dependencies,
# dynamically linked).
#
# Usage (from the repository root):
#
#     podman build -t scrcpy-debian-testing .
#     podman run --rm -v "$PWD:/workspace" scrcpy-debian-testing \
#         release/build_linux_debian.sh x86_64
#
# The GitHub Actions workflow builds the image and runs the same command.
FROM debian:testing-slim

RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates \
    git \
    build-essential \
    meson \
    ninja-build \
    pkg-config \
    wget \
    unzip \
    perl \
    libavcodec-dev \
    libavdevice-dev \
    libavformat-dev \
    libavutil-dev \
    libswresample-dev \
    libsdl3-dev \
    libusb-1.0-0-dev \
    libv4l-dev \
    libdrm-dev \
    libva-dev \
    && rm -rf /var/lib/apt/lists/*

# The sources are mounted from the host, possibly owned by another user
RUN git config --system --add safe.directory '*'

WORKDIR /workspace
