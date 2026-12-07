#!/bin/sh
# Runs a command in the GUI's Linux toolchain image, building the image first
# if needed: ./gui/docker/run.sh dx build --platform desktop
# The repository is mounted at /src; caches go to .gui-docker-cache/.
set -eu
repo=$(cd "$(dirname "$0")/../.." && pwd)
image=magpie-gui-toolchain:2
if ! docker image inspect "$image" >/dev/null 2>&1; then
  docker build -t "$image" "$repo/gui/docker"
fi
cache="$repo/.gui-docker-cache"
mkdir -p "$cache/home" "$cache/cargo"
# Cargo's own binaries (rustup's proxies) stay in the image.
tty_flag=""
if [ -t 0 ] && [ -t 1 ]; then
  tty_flag="-it"
fi
exec docker run --rm $tty_flag --user "$(id -u):$(id -g)" \
  -v "$repo":/src -v "$cache":/cache \
  -e PATH=/cache/cargo/bin:/opt/cargo/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin \
  -e CARGO_TARGET_DIR=/src/gui/target-docker \
  ${DOCKER_RUN_ARGS:-} \
  "$image" "$@"
