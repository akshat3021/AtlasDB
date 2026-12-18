# Install and private deployment

AtlasDB 0.1.0 is a development version, not a public release. Only local,
trusted clients are supported. No authentication, TLS, remote bind or
tenant separation. Do not publish port 6380, use host network mode or
proxy the protocol to an untrusted network. Any local client can mutate
the database. This is not a production deployment guide.

## Native installation (recommended on a small Windows laptop)

Build the full suite before creating an install or ZIP. Python 3 (stdlib)
is required for the complete suite, client and demo but not the C++ binary.
Use the toolchain already on PATH.

```powershell
cmake -S . -B build-phase7 -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release -DATLASDB_REQUIRE_PYTHON=ON
cmake --build build-phase7 --parallel 2
ctest --test-dir build-phase7 --output-on-failure
cmake --install build-phase7 --prefix ./install-phase7
python .\install-phase7\share\atlasdb\tools\demo.py --exe .\install-phase7\bin\atlasdb.exe --work-dir .
cpack --config build-phase7/CPackConfig.cmake -C Release -B dist
```

Linux: omit the generator flag and use forward slashes, python3 and
atlasdb instead of atlasdb.exe. For Visual Studio use --config Release
when building/installing and -C Release for CTest. CPack produces a ZIP
containing bin and share/atlasdb; no database contents or build objects.
The installed native binary needs compatible system/CRT libraries.
MinGW users must keep their matching toolchain runtime DLLs available on
PATH; the ZIP is not a self-contained Windows installer. MSVC binaries may
require a matching Visual C++ redistributable. Linux binaries are linked
against the build system's standard runtime libraries. No cross-platform
binary compatibility is claimed. CMake install tests the installed files.

The demo chooses an ephemeral loopback port, writes only disposable
data in --work-dir, verifies CRUD/TTL, kills and reopens the process,
checks a persistent key and expiry, and reads an offline checkpoint.
It cleans up temporary data on normal exit. A forcibly interrupted demo
may leave a temporary atlas-demo-* directory; inspect and remove only
after child processes terminate.

## Operations

Start a persistent server with an explicit, private data directory on a
trusted filesystem; parent must exist. Stop via Ctrl+C. Use the installed
Python healthcheck from a second terminal, or the copy under tools/.

```sh
atlasdb --serve --port 6380 --data-dir ./data
python3 tools/healthcheck.py --port 6380
```

Exit 0 means PING returned PONG and STATS reported healthy=1; nonzero means
unready/unhealthy or unreachable, including busy admission. No write command
is issued, but STATS may sweep expired keys. No authentication, durability
test or guarantee of future readiness. Timeouts apply per socket operation,
not an absolute probe deadline; container healthcheck also limits total time.
See STATS for WAL and payload caps; close and investigate IO_ERROR instead of
restarting repeatedly. Never delete the lock file or modify active files.

Stop the owner process before backup or upgrade. Copy the complete closed
data directory (including WAL, tables and manifest if present) into a
separate private backup. Verify restoration using a *copy* of the backup
with a separate port and known test keys. Do not downgrade timed-format data.
Offline checkpoint/compaction does not retire the WAL. See storage docs.

## Optional isolated Linux container

Docker is not required for native development. Build locally on a suitable
Docker host; base image and Debian packages need network access. Image build
runs the full Linux test suite. Image uses Debian bookworm-slim, non-root
UID/GID 10001, no exposed port, and a persistent /data volume. The base tag
is mutable; not a bit-for-bit reproducible/supply-chain-pinned build.

```sh
docker build -t atlasdb:local .
sh tools/container_smoke.sh atlasdb:local
docker volume create atlasdb-private-data
docker run -d --name atlasdb-private --network none --read-only --cap-drop ALL --security-opt no-new-privileges --memory 256m --mount type=volume,source=atlasdb-private-data,target=/data atlasdb:local
docker exec atlasdb-private python3 /opt/atlasdb/share/atlasdb/tools/atlas_client.py PING
docker exec atlasdb-private python3 /opt/atlasdb/share/atlasdb/tools/atlas_client.py SET project AtlasDB
docker exec atlasdb-private python3 /opt/atlasdb/share/atlasdb/tools/atlas_client.py GET project
docker stop atlasdb-private
docker start atlasdb-private
docker exec atlasdb-private python3 /opt/atlasdb/share/atlasdb/tools/atlas_client.py GET project
```

Use a fresh named volume initialized from the image; existing volumes or
bind mounts must already grant UID 10001 access. No blanket chmod 777.
Keep Docker access trusted (docker exec is privileged host access).
Container owns one volume, not shared with another running engine.
Stop/remove the container without deleting the named volume to preserve
data. Wait for HEALTHY before client access. Container limits are outer
resource constraints, not promises that AtlasDB can never be OOM-killed.

CI builds/test matrix, sanitizer suite, Release ZIP artifacts and a separate
container smoke job (health, nonroot, isolated network, graceful stop,
volume persistence). Results must be checked after push. No automatic
registry push, public endpoint, GitHub release or deployment. MIT was selected at the owner’s request; confirm distribution rights and
repository visibility before public release. Owner reported Phase 7 CI passed;
Phase 8 jobs are pending.
