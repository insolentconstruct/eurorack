# GNU Arm Embedded 9-2020-q2, with 4.9.3 for the golden build.
# Built for linux/amd64 and linux/arm64 (BuildKit sets TARGETARCH). 4.9.3 has no
# arm64 build, so arm64 runs it as i386: the host needs binfmt for i386, and for
# amd64 to build this image.
ARG DEBIAN_IMAGE=docker.io/library/debian:trixie-slim@sha256:a29215f6a35e51e22adffa17f89e9d2ef06214e64a2bad10d765c46aea49f11f

# The pinned package snapshot.
FROM ${DEBIAN_IMAGE} AS snapshot
SHELL ["nice", "-n", "10", "/bin/sh", "-c"]
ARG DEBIAN_SNAPSHOT=20260916T000000Z
RUN rm -f /etc/apt/sources.list.d/debian.sources \
 && printf '%s\n' \
      "deb http://snapshot.debian.org/archive/debian/${DEBIAN_SNAPSHOT} trixie main" \
      "deb http://snapshot.debian.org/archive/debian/${DEBIAN_SNAPSHOT} trixie-updates main" \
      "deb http://snapshot.debian.org/archive/debian-security/${DEBIAN_SNAPSHOT} trixie-security main" \
      > /etc/apt/sources.list

# The WAV encoder runs on an emulated x86-64 CPU, so an arm64 image carries an
# amd64 Python for it. An amd64 image uses its own.
FROM --platform=linux/amd64 ${DEBIAN_IMAGE} AS encoder-arm64
SHELL ["nice", "-n", "10", "/bin/sh", "-c"]
COPY --from=snapshot /etc/apt/sources.list /etc/apt/sources.list
RUN rm -f /etc/apt/sources.list.d/debian.sources \
 && apt-get -o Acquire::Check-Valid-Until=false -o Acquire::Retries=5 update \
 && apt-get install -y --no-install-recommends python3 python3-numpy python3-scipy \
 && rm -rf /var/lib/apt/lists/*
FROM scratch AS encoder-amd64
FROM encoder-${TARGETARCH} AS encoder

FROM snapshot AS compiler
ARG TARGETARCH
COPY --from=encoder / /opt/amd64

ARG TC_URL=https://launchpad.net/gcc-arm-embedded/4.9/4.9-2015-q2-update/+download/gcc-arm-none-eabi-4_9-2015q2-20150609-linux.tar.bz2
ARG TC_SHA256=3a574c5becfca496bafe07bbd76e9deae1fd0cc99c5a9de0f8c610750f2f89ac

RUN dpkg --add-architecture i386 \
 && apt-get -o Acquire::Check-Valid-Until=false -o Acquire::Retries=5 update \
 && apt-get install -y --no-install-recommends \
        ca-certificates curl bzip2 git make python3 python3-numpy python3-scipy g++ \
        qemu-user-static \
        libc6:i386 libstdc++6:i386 zlib1g:i386 \
 && rm -rf /var/lib/apt/lists/* \
 && dpkg-query -W -f='${binary:Package} ${Version}\n' | LC_ALL=C sort > /usr/local/share/mi-toolchain-packages.txt

ARG TC_LOCAL=
COPY . /kit-context/
RUN if [ -n "$TC_LOCAL" ]; then cp "/kit-context/$TC_LOCAL" /tmp/tc.tar.bz2; else curl -fsSL --retry 10 --retry-all-errors --retry-delay 30 --connect-timeout 30 --max-time 900 -o /tmp/tc.tar.bz2 "$TC_URL"; fi \
 && echo "$TC_SHA256  /tmp/tc.tar.bz2" | sha256sum -c - \
 && tar -xjf /tmp/tc.tar.bz2 -C /opt \
 && rm -f /tmp/tc.tar.bz2

ARG GCC9_URL=https://developer.arm.com/-/media/Files/downloads/gnu-rm/9-2020q2/gcc-arm-none-eabi-9-2020-q2-update-x86_64-linux.tar.bz2
ARG GCC9_SHA256=5adc2ee03904571c2de79d5cfc0f7fe2a5c5f54f44da5b645c17ee57b217f11f
ARG GCC9_LOCAL=
# The same GCC 9 release for arm64.
ARG GCC9_ARM64_URL=https://developer.arm.com/-/media/Files/downloads/gnu-rm/9-2020q2/gcc-arm-none-eabi-9-2020-q2-update-aarch64-linux.tar.bz2
ARG GCC9_ARM64_SHA256=1f4165c25e2cff80e29870f409862487ba470afd436e245ba3c743108e17b8ac
ARG GCC9_MD5=2b9eeccc33470f9d3cda26983b9d2dc6
ARG GCC9_ARM64_MD5=000b0888cbe7b171e2225b29be1c327c
# Verified Arm archive.
RUN if [ "$TARGETARCH" = arm64 ]; then GCC9_URL=$GCC9_ARM64_URL GCC9_SHA256=$GCC9_ARM64_SHA256 GCC9_MD5=$GCC9_ARM64_MD5; fi \
 && if [ -n "$GCC9_LOCAL" ]; then cp "/kit-context/$GCC9_LOCAL" /tmp/gcc9.tar.bz2; else curl -fsSL --retry 10 --retry-all-errors --retry-delay 30 --connect-timeout 30 --max-time 900 -o /tmp/gcc9.tar.bz2 "$GCC9_URL"; fi \
 && echo "$GCC9_SHA256  /tmp/gcc9.tar.bz2" | sha256sum -c - \
 && echo "$GCC9_MD5  /tmp/gcc9.tar.bz2" | md5sum -c - \
 && tar -xjf /tmp/gcc9.tar.bz2 -C /opt \
 && rm -f /tmp/gcc9.tar.bz2

ENV GOLDEN_TOOLCHAIN_PATH=/opt/gcc-arm-none-eabi-4_9-2015q2/
ENV TOOLCHAIN_PATH=/opt/gcc-arm-none-eabi-9-2020-q2-update/
ENV PATH=/opt/gcc-arm-none-eabi-9-2020-q2-update/bin:$PATH

# Smoke test.
RUN arm-none-eabi-gcc --version | sed -n 1p \
 && printf '#include <math.h>\n#include <stdint.h>\nfloat f(float x){return __builtin_sqrtf(x);}\n' > /tmp/probe.c \
 && arm-none-eabi-gcc -c -mcpu=cortex-m7 -mthumb -mfloat-abi=hard -mfpu=fpv5-d16 /tmp/probe.c -o /tmp/probe.o \
 && rm -f /tmp/probe.c /tmp/probe.o

LABEL org.opencontainers.image.title="mi-toolchain" \
      org.beads.toolchain="gcc-arm-none-eabi-9-2020-q2-update"

WORKDIR /src
