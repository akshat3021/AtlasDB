# Optional isolated Linux runtime; no port publication or remote bind.
FROM debian:bookworm-slim AS build
RUN apt-get update && apt-get install -y --no-install-recommends build-essential cmake python3 && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY CMakeLists.txt README.md ARCHITECTURE.md CHANGELOG.md LICENSE ./
COPY app/ app/
COPY include/ include/
COPY src/ src/
COPY tests/ tests/
COPY tools/ tools/
COPY docs/ docs/
RUN cmake -S . -B /build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DATLASDB_REQUIRE_PYTHON=ON \
 && cmake --build /build --parallel 2 \
 && ctest --test-dir /build --output-on-failure --no-tests=error \
 && cmake --install /build --prefix /opt/atlasdb

FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends libstdc++6 python3 \
 && rm -rf /var/lib/apt/lists/* \
 && mkdir -p /data && chown 10001:10001 /data && chmod 0700 /data
COPY --from=build /opt/atlasdb /opt/atlasdb
ENV PATH="/opt/atlasdb/bin:${PATH}" PYTHONDONTWRITEBYTECODE=1
USER 10001:10001
WORKDIR /data
HEALTHCHECK --interval=15s --timeout=8s --start-period=15s --retries=3 CMD ["python3", "/opt/atlasdb/share/atlasdb/tools/healthcheck.py"]
ENTRYPOINT ["/opt/atlasdb/bin/atlasdb"]
CMD ["--serve", "--port", "6380", "--data-dir", "/data"]
