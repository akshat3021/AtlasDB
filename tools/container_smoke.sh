#!/bin/sh
# Requires a Linux Docker host. Creates and removes only its own resources.
set -eu
image="${1:-atlasdb:local}"
name="atlasdb-smoke-$$"
volume="${name}-data"
client=/opt/atlasdb/share/atlasdb/tools/atlas_client.py
probe=/opt/atlasdb/share/atlasdb/tools/healthcheck.py
container_created=0
volume_created=0
cleanup() {
    if [ "$container_created" = 1 ]; then docker rm -f "$name" >/dev/null 2>&1 || true; fi
    if [ "$volume_created" = 1 ]; then docker volume rm "$volume" >/dev/null 2>&1 || true; fi
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
# Fail instead of touching preexisting resources.
if docker container inspect "$name" >/dev/null 2>&1 || docker volume inspect "$volume" >/dev/null 2>&1; then
    echo "Smoke resource name already exists" >&2; exit 1
fi
docker volume create "$volume" >/dev/null
volume_created=1
docker create --name "$name" --network none --read-only --cap-drop ALL \
    --security-opt no-new-privileges --memory 256m --mount "type=volume,source=$volume,target=/data" "$image" >/dev/null
container_created=1
ready() {
    i=0
    while [ "$i" -lt 30 ]; do
        if docker exec "$name" python3 "$probe" --timeout 1; then return 0; fi
        i=$((i+1))
        sleep 1
    done
    docker logs "$name" >&2
    return 1
}
docker start "$name" >/dev/null
ready
test "$(docker exec "$name" id -u)" = 10001
test "$(docker inspect --format '{{.HostConfig.NetworkMode}}' "$name")" = none
docker exec "$name" python3 "$client" SET phase7 container
docker stop --time 10 "$name" >/dev/null
test "$(docker inspect --format '{{.State.ExitCode}}' "$name")" = 0
# Remove/recreate to check volume persistence independent of writable layer.
docker rm "$name" >/dev/null
container_created=0
docker create --name "$name" --network none --read-only --cap-drop ALL \
    --security-opt no-new-privileges --memory 256m --mount "type=volume,source=$volume,target=/data" "$image" >/dev/null
container_created=1
docker start "$name" >/dev/null
ready
result="$(docker exec "$name" python3 "$client" GET phase7)"
test "$result" = "$(printf "OK\nb'container'")"
echo "Container isolation, health, graceful stop and volume recovery passed"
