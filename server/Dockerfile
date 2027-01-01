FROM debian:trixie-slim AS build

RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        build-essential cmake pkg-config libcpp-httplib-dev libssl-dev \
        libsqlite3-dev libpq-dev nlohmann-json3-dev libglm-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY server/CMakeLists.txt /src/CMakeLists.txt
COPY server/src/ /src/src/
COPY server/migrations/ /src/migrations/
COPY server/migrations_postgres/ /src/migrations_postgres/
COPY client/src/Studio/KlyroScript.h /client/src/Studio/KlyroScript.h
COPY client/src/Studio/KlyroScript.cpp /client/src/Studio/KlyroScript.cpp
COPY client/src/Studio/StudioProject.h /client/src/Studio/StudioProject.h
COPY client/src/Studio/StudioProject.cpp /client/src/Studio/StudioProject.cpp
RUN cmake -S /src -B /build -DCMAKE_BUILD_TYPE=Release \
    && cmake --build /build --parallel 2

FROM debian:trixie-slim

ARG KLYRO_COMMIT=unknown

RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        ca-certificates curl libcpp-httplib0.18 libsqlite3-0 libpq5 libssl3 \
    && rm -rf /var/lib/apt/lists/* \
    && useradd --system --uid 10001 --create-home klyro \
    && mkdir -p /app/migrations /data/assets \
    && chown -R klyro:klyro /data

COPY --from=build /build/klyro-backend /app/klyro-backend
COPY server/migrations/ /app/migrations/
COPY server/migrations_postgres/ /app/migrations_postgres/
COPY server/scripts/ /app/scripts/
COPY server/web/ /app/web/

# The running server replaces these files in place when it self-updates, so
# the service user owns them. KLYRO_COMMIT marks the build in the image.
RUN printf '%s\n' "$KLYRO_COMMIT" > /app/klyro-commit \
    && chown -R klyro:klyro /app

USER klyro
WORKDIR /app
ENV KLYRO_HOST=0.0.0.0 \
    KLYRO_DATABASE=/data/klyro.sqlite \
    KLYRO_ASSETS=/data/assets \
    KLYRO_WEB=/app/web
EXPOSE 8080
HEALTHCHECK --interval=30s --timeout=3s --start-period=10s --retries=3 \
    CMD curl --fail --silent "http://127.0.0.1:${PORT:-8080}/health" || exit 1
ENTRYPOINT ["/app/klyro-backend"]
