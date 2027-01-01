# Phase 1 evidence

Recorded in the repository worktree on 2027-01-02.

## Build

- Docker image build: PASS.
- `klyro-backend --help`: PASS.
- `klyro-backend --dry-run`: PASS.
- Game-logic smoke test: PASS (`GAME_LOGIC_TEST_OK`).
- Multiplayer smoke test: PASS.

## PostgreSQL and multi-node startup

- PostgreSQL 17 and Redis 7 health: PASS.
- API 1 and API 2 health: PASS.
- Both `/ready` responses reported `database=ok` and `realtime=ok`.
- nginx routed probes to both API instance IPs.
- Two API nodes concurrently started against one PostgreSQL database.
- Migration count: 22 migration versions.
- Timed restore to a separate `klyro_restore_test` PostgreSQL database: 0.850 seconds.
- Restored migration count: 22.

## Load test

The local Docker Desktop host is not a production-capacity environment.

- Target profile: 100 rooms, 50 players/room, 5,000 logical players.
- 1,000 RPS run: NOT PASSED. Valid no-failure run achieved 354.13 RPS,
  6,289 requests, 0 failures, p50 693.53 ms, p95 825.61 ms, p99 906.85 ms.
- 400 RPS run: NOT PASSED. Achieved 201.79 RPS, 2,489 requests, 0 failures,
  p50 610.33 ms, p95 749.26 ms, p99 1168.78 ms.
- The 512-worker 1,000 RPS retry saturated the host and was not valid capacity
  evidence (5,632 total requests were observed and the Docker daemon became
  unavailable).

This evidence does not establish the 1,000 RPS/node target. It must be repeated
on staging hardware with a 64/128-core or otherwise provisioned node and no
other containers consuming the host.

## Remaining infrastructure blockers

- MinIO is not available through Docker Hub or Quay credentials in this
  environment. The PostgreSQL/Redis/nginx/API emulator is validated, but the
  S3-compatible object-storage service needs a reachable authenticated image or
  service.
- A real WebSocket server implementation requires a WebSocket-capable server
  library or a separate socket listener. SSE remains retained as the working
  fallback. UDP position transport remains feature-gated off.
- Restore and load evidence above are local disposable-service evidence, not
  production staging evidence.
