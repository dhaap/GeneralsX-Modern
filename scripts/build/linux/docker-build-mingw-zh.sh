#!/usr/bin/env bash
# Cross-build GeneralsXZH.exe and GeneralsX.exe for Windows with MinGW-w64 in Docker.
# Usage: ./scripts/build/linux/docker-build-mingw-zh.sh [preset] [targets...]
#   preset   mingw-w64-i686 (default)
#   targets  z_generals (default), g_generals, generalsx_big
# Environment: JOBS (default 2), CMAKE_ARGS (extra configure arguments)

set -euo pipefail

PRESET="${1:-mingw-w64-i686}"
[ $# -gt 0 ] && shift
TARGETS="${*:-z_generals}"
JOBS="${JOBS:-2}"
LOG_FILE="logs/build_zh_${PRESET}_docker.log"
DOCKER_IMAGE="generalsx/mingw-builder:latest"
CONTAINER_NAME="generalsx-build-mingw-zh-${PRESET}"

mkdir -p logs

if docker ps --format '{{.Names}}' | grep -q "^${CONTAINER_NAME}$"; then
    echo "Container '${CONTAINER_NAME}' is already running; wait for that build to finish."
    exit 1
fi

if ! docker image inspect "$DOCKER_IMAGE" &> /dev/null; then
    echo "Docker image not found: $DOCKER_IMAGE - building it"
    ./scripts/env/docker/docker-build-images.sh mingw
fi

# GeneralsX @build dhaap 26/12/2026 In a git worktree .git points outside the source folder: mount the real one read-only
# so the version information in the executable is right.
GIT_MOUNT=()
GIT_COMMON="$(cd "$(git rev-parse --git-common-dir)" && pwd)"
if [ "$GIT_COMMON" != "$PWD/.git" ]; then
    GIT_MOUNT=(-v "$GIT_COMMON:$GIT_COMMON:ro")
fi

echo "Building $TARGETS (preset $PRESET, $JOBS jobs), log: $LOG_FILE"
# Host user: files created in the bind mount stay owned by the caller.
docker run --rm --cpus "$JOBS" \
    --name "$CONTAINER_NAME" \
    --user "$(id -u):$(id -g)" \
    -e HOME=/tmp/generalsx-home \
    -e XDG_CACHE_HOME=/tmp/generalsx-cache \
    -v "$PWD:/work" ${GIT_MOUNT[@]+"${GIT_MOUNT[@]}"} \
    -w /work \
    "$DOCKER_IMAGE" \
    bash -c "
        set -e
        mkdir -p \"\$HOME\" \"\$XDG_CACHE_HOME\"
        git config --global --add safe.directory '*'
        cmake --preset ${PRESET} ${CMAKE_ARGS:-}
        cmake --build build/${PRESET} -j ${JOBS} --target ${TARGETS} -- ${MAKE_ARGS:-}
    " > "$LOG_FILE" 2>&1 || { grep -nE '(error|Error)( |:)' "$LOG_FILE" | head -40; echo "Build FAILED, log: $LOG_FILE"; exit 1; }

echo "Build complete."
find "build/${PRESET}" -name 'Generals*.exe' -exec ls -lh {} +
