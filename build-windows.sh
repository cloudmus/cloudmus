#!/bin/bash
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
# The keys and IDs of a production build, from .env.local if it exists.
. packaging/load-env.sh

proxy_build_args=()
proxy_run_envs=()
for var in HTTP_PROXY HTTPS_PROXY NO_PROXY http_proxy https_proxy no_proxy; do
    if [ -n "${!var:-}" ]; then
        proxy_build_args+=(--build-arg "${var}=${!var}")
        proxy_run_envs+=(-e "${var}=${!var}")
    fi
done

ga4_run_envs=()
if [ -n "${CLOUDMUS_GA4_MEASUREMENT_ID:-}" ]; then
    ga4_run_envs+=(-e "CLOUDMUS_GA4_MEASUREMENT_ID")
fi

sentry_run_envs=()
if [ -n "${CLOUDMUS_SENTRY_DSN:-}" ]; then
    sentry_run_envs+=(-e "CLOUDMUS_SENTRY_DSN")
fi

# A separate tag lets worktrees with different Dockerfiles build independently.
image="${CLOUDMUS_WINDOWS_IMAGE:-cloudmus-windows-builder}"
docker build "${proxy_build_args[@]}" -t "${image}" \
    -f packaging/windows/Dockerfile packaging/windows
# Only worktrees need this: their .git file points outside the workspace
# mount, and even git config fails before version detection without it.
git_mounts=()
if [ -f .git ]; then
    read -r _ git_dir < .git
    git_dir="$(realpath "${git_dir}")"
    common_dir="$(realpath "${git_dir}/$(cat "${git_dir}/commondir")")"
    git_mounts=(-v "${common_dir}:${common_dir}:ro")
fi

mkdir -p dist
docker run --rm "${git_mounts[@]}" "${proxy_run_envs[@]}" "${ga4_run_envs[@]}" "${sentry_run_envs[@]}" \
    -v "$PWD":/workspace:z -w /workspace "${image}" \
    bash packaging/windows/build-in-docker.sh
