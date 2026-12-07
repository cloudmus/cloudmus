# Sourced by build-appimage.sh and build-windows.sh: gets the Docker image
# they build in.
#
#   builder_image TAG PLATFORM [docker build argument ...]
#
# makes TAG from packaging/PLATFORM/Dockerfile. With CLOUDMUS_BUILDER_REGISTRY
# (CI: ghcr.io/<owner>/<repository>) it first tries to pull the image that an
# earlier run built from the very same Dockerfile, whose hash is the tag; with
# CLOUDMUS_BUILDER_PUSH=true too, it leaves one it had to build there for the next.
# The registry only saves time: whatever fails there, the image is built here.
#
# The hash covers the Dockerfile alone, so it must COPY nothing from its folder.
builder_image() {
    local tag=$1 platform=$2 remote=
    shift 2
    local dockerfile=packaging/$platform/Dockerfile
    if [ -n "${CLOUDMUS_BUILDER_REGISTRY:-}" ]; then
        remote="$CLOUDMUS_BUILDER_REGISTRY/$platform-builder:$(sha256sum "$dockerfile" | cut -c1-32)"
        if docker pull --quiet "$remote"; then
            docker tag "$remote" "$tag"
            return
        fi
        echo "No $remote yet: building it"
    fi
    docker build "$@" -t "$tag" -f "$dockerfile" "packaging/$platform"
    if [ -n "$remote" ] && [ "${CLOUDMUS_BUILDER_PUSH:-}" = true ]; then
        docker tag "$tag" "$remote"
        docker push --quiet "$remote" ||
            echo "::warning::Could not save the builder image as $remote: the next run builds it again"
    fi
}
