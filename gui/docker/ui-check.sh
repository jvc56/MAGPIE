#!/bin/sh
# Builds the desktop app in the toolchain image, runs it under Xvfb with the
# repository's data, plays a short scripted flow with xdotool, and saves a
# screenshot after each step in gui/target-docker/ui/. For eyeballing
# changes; not a test.
#   ./gui/docker/ui-check.sh
set -eu
repo=$(cd "$(dirname "$0")/../.." && pwd)
DOCKER_RUN_ARGS="-e WEBKIT_DISABLE_DMABUF_RENDERER=1" \
  "$repo/gui/docker/run.sh" sh -c 'cd gui && dx build --platform desktop >/dev/null && sh docker/ui-flow.sh'
echo "screenshots: $repo/gui/target-docker/ui/"
