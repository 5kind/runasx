# Generic container build environment for runasx.
#
# Build:
#   docker build -f Dockerfile -t runasx-build:local .
# Run a full four-ABI build from the repository root:
#   docker run --rm -v "$PWD":/src -w /src runasx-build:local
#
# The image is also the single build environment used by CI; see SPEC.md §7/§8.

FROM ubuntu:24.04

ARG DEBIAN_FRONTEND=noninteractive
ARG NDK_VERSION=r26d

ENV ANDROID_NDK_HOME=/opt/android-ndk-${NDK_VERSION} \
    ANDROID_NDK_ROOT=/opt/android-ndk-${NDK_VERSION} \
    PATH=/opt/android-ndk-${NDK_VERSION}/toolchains/llvm/prebuilt/linux-x86_64/bin:${PATH}

RUN apt-get update \
 && apt-get install -y --no-install-recommends \
      build-essential \
      ca-certificates \
      cmake \
      curl \
      file \
      git \
      ninja-build \
      python3 \
      tar \
      unzip \
      xz-utils \
 && rm -rf /var/lib/apt/lists/*

RUN set -eux; \
    curl -fsSL "https://dl.google.com/android/repository/android-ndk-${NDK_VERSION}-linux.zip" -o /tmp/ndk.zip; \
    unzip -q /tmp/ndk.zip -d /opt; \
    rm -f /tmp/ndk.zip; \
    test -x "${ANDROID_NDK_HOME}/toolchains/llvm/prebuilt/linux-x86_64/bin/clang"

WORKDIR /src

CMD ["bash", "scripts/container_build.sh"]
