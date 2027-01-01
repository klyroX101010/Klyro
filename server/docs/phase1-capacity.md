# Phase 1 deployment and capacity

## Scope and production gate

`compose.production.yaml` provisions PostgreSQL, Redis, MinIO, nginx, and two
API containers. The API instances have no mounted data volume, and Redis is
configured through the API's existing `KLYRO_REDIS_URL` setting. The existing
server still stores application records in a per-container SQLite database
(`KLYRO_DATABASE`) and stores uploaded files on its local filesystem
(`KLYRO_ASSETS`). PostgreSQL and MinIO are provisioned for the next integration
step; the current API does not connect to either. The asset migration script
copies files to S3 but does not switch API reads or writes to S3.

This makes the supplied two-node topology an infrastructure and load-test
scaffold, **not a safe production deployment for persistent user data**:

* Each API container has an independent SQLite database in its writable layer.
  Requests routed to different nodes can observe different users and game
  state. Recreating a container loses that node's database and local assets.
* Redis shares realtime room-version notifications only; it does not replicate
  SQLite records or files. The API readiness endpoint checks its SQLite query,
  not Redis, PostgreSQL, or MinIO.
* The current message API limits each authenticated user to 30 posts per
  60-second window. Keep this policy in mind when interpreting a throughput
  test; the load script treats HTTP 4xx/5xx and network errors as failures.

Before using this topology for real user traffic, complete and validate the
PostgreSQL persistence migration and S3-compatible asset read/write integration
in the application, add a migration/import plan for existing SQLite data, and
exercise rollback and restore in a non-production environment. This Phase 1
change deliberately does not modify routes, schemas, or database/API source.

## Configuration and start

The committed `server/.env.staging` and `server/.env.production` contain only
example values. Replace every `CHANGE_ME` value with independently generated
secrets in a protected deployment secret store; never commit live secrets.
Use passwords of at least 32 characters. Use a unique `DEVICE_ID_HMAC_SECRET`
per environment and set `PUBLIC_BASE_URL` to the final HTTPS origin.
`KLYRO_IMAGE` should be an immutable `sha-<commit>` image tag for deployments;
the example `latest` tag is only for initial setup.

On the Linux host, install Docker Engine with the Compose plugin, copy the
appropriate env file into the deployment directory, protect it (`chmod 600`),
and validate before start:

```bash
cd /opt/klyro/server
python3 scripts/dry-run-config.py .env.staging
docker compose --env-file .env.staging -f compose.production.yaml up -d
docker compose --env-file .env.staging -f compose.production.yaml ps
docker run --rm --network klyro-staging_default \
  -v "$PWD/scripts:/scripts:ro" --entrypoint python python:3.13-alpine \
  /scripts/smoke-multinode.py \
    --proxy-url http://nginx \
    --api1-url http://api1:8080 \
    --api2-url http://api2:8080
```

The staging and production examples use the same compose definition. The API
containers intentionally publish no host ports; the smoke command runs a
short-lived Python container on the Compose network and tests each node and
nginx without exposing backend ports. The examples set
`COMPOSE_PROJECT_NAME=klyro-staging`, which gives that network its name; use the
matching project name for production. Nginx listens on the configured
`HTTP_PORT` (8080 by default); put the public TLS-terminating reverse
proxy/firewall in front of it, forward the original HTTPS scheme, and set
`PUBLIC_BASE_URL` to that HTTPS origin. MinIO's S3 API is bound to
`127.0.0.1` by default; change
`MINIO_BIND_ADDRESS` only when a controlled migration host needs to reach it.
PostgreSQL, Redis, and the MinIO console have no published ports.

For production, substitute `.env.production` in each command. The included
systemd updater at `server/systemd/klyro-update.service` pulls and restarts the
two API services and nginx; install it only after the on-host compose file and
protected `.env.production` are in place. The GitHub backend workflow validates
the compose model and publishes the API image; it does not deploy infrastructure
or install secrets on a host. Database and MinIO volumes require independent,
off-host backups and tested restore procedures.

The API health check uses `GET /ready` (SQLite query readiness). Nginx adds
`X-Klyro-Upstream` to API responses and serves `/nginx-health` for its own
liveness check. Compose health checks cover PostgreSQL, Redis, MinIO, both API
containers, and nginx. They are startup/liveness checks, not a complete
monitoring or alerting system.

## Capacity target and test procedure

The Phase 1 target profile is **100 rooms × 50 logical players = 5,000 logical
players, with 1,000 HTTP message requests/second per API node**. This is a
test target, not a measured capacity claim. No WebSocket room-session
implementation is added here: `load_test.py` cycles requests through the
provided room/player URL placeholders and reports an HTTP request rate. It does
not hold 5,000 persistent client connections. The current `/api/v1/messages`
endpoint is global/direct/group chat, not a room-scoped chat route.

Use an isolated staging deployment with synthetic users and data. Create a
text file outside the repository containing at least 5,000 valid bearer tokens,
one per logical player, and restrict its permissions. Do not put credentials in
shell history or commit the file. Run one command for each API node from the
Compose network; the token file is mounted read-only and never echoed:

```bash
docker run --rm --network klyro-staging_default \
  -v "$PWD/server/scripts:/scripts:ro" \
  -v "$PWD/staging-player-tokens.txt:/run/tokens:ro" \
  --entrypoint python python:3.13-alpine /scripts/load_test.py \
  --url-template 'http://api1:8080/api/v1/messages' \
  --method POST \
  --body-template '{"body":"capacity message {sequence}","channel":"global"}' \
  --token-file /run/tokens \
  --rooms 100 --players-per-room 50 \
  --target-rps 1000 --duration-seconds 300 --workers 512

docker run --rm --network klyro-staging_default \
  -v "$PWD/server/scripts:/scripts:ro" \
  -v "$PWD/staging-player-tokens.txt:/run/tokens:ro" \
  --entrypoint python python:3.13-alpine /scripts/load_test.py \
  --url-template 'http://api2:8080/api/v1/messages' \
  --method POST \
  --body-template '{"body":"capacity message {sequence}","channel":"global"}' \
  --token-file /run/tokens \
  --rooms 100 --players-per-room 50 \
  --target-rps 1000 --duration-seconds 300 --workers 512
```

The runner reuses each token for its corresponding logical player while
round-robin cycling across rooms and players. The `{room_id}` and `{player_id}`
URL placeholders are useful when the selected endpoint actually accepts those
identifiers; the global chat endpoint shown here does not. The script prints
achieved RPS, failures, and p50/p95/p99 latency; it exits unsuccessfully when it
achieves less than 95% of the requested rate or more than 1% of requests fail.
To test the combined path, repeat with `--url-template
'http://nginx/api/v1/messages'`. Run it only against
systems you operate and at a time agreed with the on-call team. Record host
specifications, container limits, image digest, data set, exact command,
results, and resource metrics alongside each capacity result.

If existing user/message rate limits or authentication prevent the target,
report that outcome rather than bypassing those controls. A target run with
5,000 seeded authenticated users is required to exercise the advertised profile;
using one token is a smoke/endpoint test, not the 5,000-player result.

## PostgreSQL backup and restore

The scripts use the Compose PostgreSQL service, so the protected env file must
be present as `server/.env.production`; set `COMPOSE_ENV_FILE` to select another
env file. Ensure PostgreSQL is healthy, and run backups off-host on a schedule:

```bash
bash server/scripts/backup-postgres.sh /secure/backups/klyro
bash server/scripts/verify-backup.sh /secure/backups/klyro/klyro-postgres-<UTC timestamp>.dump
```

For a host with cron, after confirming `/secure/backups/klyro` is encrypted
storage and the service account can run Docker Compose, install this daily
02:15 UTC job with `crontab -e` (adjust the time and path for that host):

```cron
15 2 * * * /usr/bin/bash /opt/klyro/server/scripts/backup-postgres.sh /secure/backups/klyro >> /var/log/klyro-postgres-backup.log 2>&1
```

Each custom-format dump has an adjacent `.sha256` file. Copy both files to
encrypted off-host storage, retain according to policy, and monitor job success
and restore-point age. Verification checks the checksum and asks `pg_restore`
to inspect the archive; it does not prove a full database can be restored.
Practice a restore into an isolated PostgreSQL instance before relying on it:

```bash
ALLOW_DESTRUCTIVE_RESTORE=YES bash server/scripts/restore-postgres.sh \
  /secure/backups/klyro/klyro-postgres-<UTC timestamp>.dump
```

Restore drops conflicting database objects. The script requires the explicit
`ALLOW_DESTRUCTIVE_RESTORE=YES` opt-in and should only be used after confirming
the selected environment and backup.

## Asset migration to MinIO/S3

The migration utility defaults to a non-mutating listing. Install its optional
dependency, bring up MinIO, and set the endpoint and credentials through the
operator's secret environment (the MinIO root credentials in the protected
compose env file can be used for a controlled initial migration):

```bash
python3 -m pip install boto3
S3_ENDPOINT_URL=http://127.0.0.1:9000 \
S3_BUCKET=klyro-assets \
AWS_ACCESS_KEY_ID="$MINIO_ROOT_USER" \
AWS_SECRET_ACCESS_KEY="$MINIO_ROOT_PASSWORD" \
python3 server/scripts/migrate-assets.py /path/to/old/assets
```

Review the listed source keys and sizes. Repeat with `--execute` to create the
bucket if needed, upload each regular file with its detected content type, and
verify each uploaded object size:

```bash
S3_ENDPOINT_URL=http://127.0.0.1:9000 \
S3_BUCKET=klyro-assets \
AWS_ACCESS_KEY_ID="$MINIO_ROOT_USER" \
AWS_SECRET_ACCESS_KEY="$MINIO_ROOT_PASSWORD" \
python3 server/scripts/migrate-assets.py /path/to/old/assets --execute
```

The tool does not delete source files or destination objects, preserve POSIX
metadata, or redirect the running API to MinIO. Verify object contents and
application compatibility separately before any cutover.

## Compose config dry run

With Docker Compose installed, validate a replaced environment file before
deployment:

```bash
python3 server/scripts/dry-run-config.py server/.env.staging
python3 server/scripts/dry-run-config.py server/.env.production
```

This checks required variables, obvious placeholders, minimum secret length,
HTTPS public URL, and `docker compose config --quiet`; it never prints secret
values. The checked-in sample env files intentionally fail until their
placeholder values are replaced.
