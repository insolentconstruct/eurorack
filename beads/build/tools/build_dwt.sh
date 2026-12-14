#!/usr/bin/env bash
# Copyright 2026 Insolent Construct.
# Author: Insolent Construct (insolentconstruct@gmail.com)
#
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documentation files (the "Software"), to deal
# in the Software without restriction, including without limitation the rights
# to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
# copies of the Software, and to permit persons to whom the Software is
# furnished to do so, subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included in
# all copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
# THE SOFTWARE.
#
# See http://creativecommons.org/licenses/MIT/ for more information.

# Run with a remote Docker context from a clean committed Drizzlet root. No SWD.
set -euo pipefail
lane=${1:?absolute output directory required}
context=${BUILD_CONTEXT:-}
docker_cmd=(docker)
if [[ -n "$context" ]]; then docker_cmd+=(--context "$context"); fi
mkdir -p "$lane"
git archive HEAD > "$lane/source.tar"
git -C stmlib archive HEAD > "$lane/stmlib.tar"
container="dwt-build-$$"
"${docker_cmd[@]}" run -d --name "$container" "${BEADS_BUILD_IMAGE:-drizzlet}" sleep infinity
trap '"${docker_cmd[@]}" rm -f "$container" >/dev/null' EXIT
"${docker_cmd[@]}" cp "$lane/source.tar" "$container:/tmp/source.tar"
"${docker_cmd[@]}" cp "$lane/stmlib.tar" "$container:/tmp/stmlib.tar"
"${docker_cmd[@]}" exec "$container" bash -c '
set -eu
mkdir -p /src
cd /src
tar xf /tmp/source.tar
tar xf /tmp/stmlib.tar -C stmlib
for variant in release calibration; do
  calibration=0
  [ "$variant" != calibration ] || calibration=1
  nice -n 10 make -o beads/resources.cc -o beads/resources.h \
    -f beads/build/link-order.mk KIT_MAKEFILE=beads/makefile \
    BUILD_ROOT=/$variant/ TOOLCHAIN_PATH="$TOOLCHAIN_PATH" KIT_GCC9=1 \
    DWT_CALIBRATION=$calibration -j"$(nproc)" bin > /tmp/$variant.log 2>&1
done
sha256sum /release/beads/beads.bin /calibration/beads/beads.bin
'
for variant in release calibration; do
  "${docker_cmd[@]}" cp "$container:/$variant/beads" "$lane/$variant"
  "${docker_cmd[@]}" cp "$container:/tmp/$variant.log" "$lane/$variant.log"
done
