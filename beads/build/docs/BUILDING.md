# Building Drizzlet

From the repository root on an amd64 or arm64 host with Docker, using the published build image:

```sh
git submodule update --init stmlib stm_audio_bootloader
docker pull ghcr.io/insolentconstruct/mi-toolchain@sha256:06d243bb94bb7d714cd3a5a79f8de48745f0f99c0ce95011cbafdd89041156fd
docker tag ghcr.io/insolentconstruct/mi-toolchain@sha256:06d243bb94bb7d714cd3a5a79f8de48745f0f99c0ce95011cbafdd89041156fd drizzlet
bash beads/build/build.sh "$PWD/artifacts" --wav
```

This repository's CI builds that image from `beads/build/Dockerfile`, with the same pinned toolchain hashes.
On arm64, GCC 4.9 and the WAV encoder run emulated, so the host needs binfmt support for i386 (and for amd64 to build the image); Docker Desktop has both.
The published digest above is amd64 only, so arm64 builds the image from source.

To build the image from source instead, replace the pull and tag with:

```sh
docker build --target compiler -t drizzlet beads/build
```

The first image build downloads two pinned compilers, GCC 9 for the firmware and GCC 4.9 to reproduce Mutable Instruments' bootloader exactly, and pinned Debian packages, so it takes a while; later builds reuse the image.
The build runs entirely in Docker, with Python 3. Running the Python 2 makefiles on the host is not supported; use the commands above.
Use build.sh. Plain `make` may try to regenerate the resource tables with `python`; if you use it, add `-o beads/resources.cc -o beads/resources.h`.

## Without Docker

These steps were checked on x86-64 Debian 13 (trixie); on other hosts use Docker. They build and check the bootloader and the application only. An update also carries the synth data after the application, so build the update WAV and combo image with build.sh. They replace build.sh and skip the resource-table regeneration, so the Docker-only notes above do not apply. The two pinned Arm compilers are GCC 9-2020-q2 for the firmware and GCC 4.9-2015-q2 for Mutable Instruments' bootloader; the GCC 4.9 build is 32-bit, hence the i386 libraries. Outside the repository:

```sh
sudo dpkg --add-architecture i386
sudo apt-get update
sudo apt-get install --no-install-recommends ca-certificates curl bzip2 git make \
  python3 python3-numpy libc6:i386 libstdc++6:i386 zlib1g:i386
curl -fLO https://launchpad.net/gcc-arm-embedded/4.9/4.9-2015-q2-update/+download/gcc-arm-none-eabi-4_9-2015q2-20150609-linux.tar.bz2
curl -fLO https://developer.arm.com/-/media/Files/downloads/gnu-rm/9-2020q2/gcc-arm-none-eabi-9-2020-q2-update-x86_64-linux.tar.bz2
printf '%s\n' \
  '3a574c5becfca496bafe07bbd76e9deae1fd0cc99c5a9de0f8c610750f2f89ac  gcc-arm-none-eabi-4_9-2015q2-20150609-linux.tar.bz2' \
  '5adc2ee03904571c2de79d5cfc0f7fe2a5c5f54f44da5b645c17ee57b217f11f  gcc-arm-none-eabi-9-2020-q2-update-x86_64-linux.tar.bz2' \
  | sha256sum -c -
sudo tar -xjf gcc-arm-none-eabi-4_9-2015q2-20150609-linux.tar.bz2 -C /opt
sudo tar -xjf gcc-arm-none-eabi-9-2020-q2-update-x86_64-linux.tar.bz2 -C /opt
```

Then, from the repository root, build the bootloader and the application, and check them:

```sh
git submodule update --init stmlib stm_audio_bootloader
export LC_ALL=C
mkdir -p build/beads_bootloader build/beads
make -o beads/resources.cc -o beads/resources.h -f beads/build/link-order.mk \
  KIT_MAKEFILE=beads/bootloader/makefile KIT_GCC9=0 \
  TOOLCHAIN_PATH=/opt/gcc-arm-none-eabi-4_9-2015q2/ -j"$(nproc)" bin hex
make -o beads/resources.cc -o beads/resources.h -f beads/build/link-order.mk \
  KIT_MAKEFILE=beads/makefile KIT_GCC9=1 \
  TOOLCHAIN_PATH=/opt/gcc-arm-none-eabi-9-2020-q2-update/ -j"$(nproc)" bin hex
mkdir -p artifacts
cp build/beads_bootloader/beads_bootloader.bin artifacts/bootloader.bin
cp build/beads/beads.bin artifacts/app.bin
(cd artifacts && grep -E ' (bootloader|app)\.bin$' ../beads/build/expected-hashes.sha256 | sha256sum -c -)
```

Matching the published hashes needs exactly these compilers; other compiler versions may build, but produce different binaries. `app.elf` also records build paths: it matches only when built from `/src` with `BUILD_ROOT=/out/objects/`.
