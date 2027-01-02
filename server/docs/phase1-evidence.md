# Phase 1 evidence

The infrastructure evidence below predates the native systemd installation.
It validates application components exercised at the time, but not the current
Linux installer or its systemd lifecycle. The native release/install workflow
must be validated on a Debian or Ubuntu host before production use.

## Build and smoke tests

- `klyro-backend --help`: PASS.
- `klyro-backend --dry-run`: PASS.
- Game-logic smoke test: PASS (`GAME_LOGIC_TEST_OK`).
- Multiplayer smoke test: PASS.

## PostgreSQL and shared-state checks

- PostgreSQL 17 and Redis 7 health checks: PASS.
- Two API nodes concurrently started against one PostgreSQL database: PASS.
- Both `/ready` responses reported `database=ok` and `realtime=ok`.
- Reverse-proxy probes reached both API instances: PASS.
- Migration count: 22 migration versions.
- Timed restore to a separate `klyro_restore_test` PostgreSQL database:
  0.850 seconds.
- Restored migration count: 22.

These checks used disposable local services and are not production staging
evidence. Native systemd deployment and external database/Redis connectivity
still need a current end-to-end check.

## Load test

- Target profile: 100 rooms, 50 players/room, 5,000 logical players.
- 1,000 RPS run: NOT PASSED. Valid no-failure run achieved 354.13 RPS,
  6,289 requests, 0 failures, p50 693.53 ms, p95 825.61 ms, p99 906.85 ms.
- 400 RPS run: NOT PASSED. Achieved 201.79 RPS, 2,489 requests, 0 failures,
  p50 610.33 ms, p95 749.26 ms, p99 1168.78 ms.
- A 512-worker 1,000 RPS retry saturated the local host and is not valid
  capacity evidence.

This evidence does not establish the 1,000 RPS/node target. Repeat it on
provisioned staging hardware with 5,000 seeded authenticated users.

## Remaining infrastructure blockers

- A reachable authenticated S3-compatible service is needed to validate asset
  migration and the production bucket/CDN path.
- A real WebSocket server implementation requires a WebSocket-capable server
  library or a separate socket listener. SSE remains the working fallback.
  UDP position transport remains feature-gated off.
- Native installer/package validation, production restore testing, and target
  load testing remain outstanding.
