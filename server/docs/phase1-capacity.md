# Phase 1 deployment and capacity

## Native Linux deployment

The supported self-hosted deployment is a native x86_64 Linux binary managed
by systemd. `server/install.sh` installs it on Debian or Ubuntu, downloads the
prebuilt bundle published by `.github/workflows/backend.yml`, verifies its
SHA-256 checksum, and configures the `klyro` service. No compiler or local
source checkout is required on the server.

Install or update with:

```bash
curl -fL https://raw.githubusercontent.com/klyroX101010/Klyro/main/server/install.sh \
  -o klyro-install.sh
sudo bash klyro-install.sh
```

The installer creates `/etc/klyro/klyro.env`, a service account, and the
`klyro.service` systemd unit. It binds the API to `127.0.0.1:8080` by default;
it can optionally install and configure Caddy when you provide a domain during
the initial interactive install. For an existing installation, run
`sudo klyro setup --domain api.example.com`. Before doing so, point the domain's
DNS A record to the VM and allow inbound TCP ports 80 and 443 in the cloud
firewall. Caddy obtains and renews TLS certificates automatically; the backend
stays restricted to localhost.
The release bundle includes the matching cpp-httplib shared library so it does
not depend on the distribution's potentially different library ABI.
Run `klyro` in an interactive terminal to open the full-screen console. Use the
arrow keys (or `j`/`k`) to navigate, Enter to perform an action, and `q` to
quit. The menu provides health checks, service controls, logs, Caddy HTTPS
setup, release updates, and rollback. For scripts and non-interactive shells,
`klyro status` prints a text snapshot.

```bash
klyro
klyro status
klyro help
```

Check `klyro logs caddy` if HTTPS is not yet available; certificate issuance
requires public DNS resolution and reachable ports 80/443. `klyro config` opens
the protected environment file for editing.

The installer preserves the existing environment file when updating. Each
release is installed into a versioned directory and activated via an atomic
symlink replacement. The previous release remains available for:

```bash
sudo /usr/local/sbin/klyro-install --rollback
```

SQLite data and local assets live in `/var/lib/klyro`. To use PostgreSQL, set
`KLYRO_DATABASE_URL` in the protected environment file and change
`KLYRO_MIGRATIONS` to `/opt/klyro/current/migrations_postgres`. PostgreSQL,
PostgreSQL, Redis, and S3-compatible object storage remain separately operated
services. The optional Caddy setup is managed by `klyro setup`. The current
object-storage code and Redis room state do not make local database records or
asset files shared automatically; do not treat the backend as horizontally
scalable until those application paths have been exercised on the intended
infrastructure.

The GitHub Actions workflow compiles and tests the backend natively on Linux.
On pushes to `main`, it packages the binary, web files, both migration sets,
systemd unit, and installer into a release bundle. Pull requests do not publish
server artifacts.

## Capacity target and test procedure

The Phase 1 target profile is **100 rooms × 50 logical players = 5,000 logical
players, with 1,000 HTTP message requests/second per API node**. This is a
test target, not a measured capacity claim. No WebSocket room-session
implementation is added here: `load_test.py` cycles requests through the
provided room/player URL placeholders and reports an HTTP request rate. It does
not hold 5,000 persistent client connections. The current `/api/v1/messages`
endpoint is global/direct/group chat, not a room-scoped chat route.

Use an isolated staging host with synthetic users and data. Create a text file
outside the repository containing at least 5,000 valid bearer tokens, one per
logical player, and restrict its permissions. Do not put credentials in shell
history or commit the file. Run the load test from a machine that can reach the
backend:

```bash
python3 server/scripts/load_test.py \
  --url-template 'https://staging.example.com/api/v1/messages' \
  --method POST \
  --body-template '{"body":"capacity message {sequence}","channel":"global"}' \
  --token-file /secure/staging-player-tokens.txt \
  --rooms 100 --players-per-room 50 \
  --target-rps 1000 --duration-seconds 300 --workers 128
```

The runner reuses each token for its corresponding logical player while
round-robin cycling across rooms and players. The `{room_id}` and `{player_id}`
URL placeholders are useful when the selected endpoint accepts those
identifiers; the global chat endpoint shown here does not. The script reports
achieved RPS, failures, and p50/p95/p99 latency; it exits unsuccessfully when
it achieves less than 95% of the requested rate or more than 1% of requests
fail. Run it only against systems you operate and at a time agreed with the
on-call team. Record host specifications, data set, exact command, results,
and resource metrics with each capacity result.

If existing user/message rate limits or authentication prevent the target,
report that outcome rather than bypassing those controls. A target run with
5,000 seeded authenticated users is required to exercise the advertised
profile; using one token is a smoke/endpoint test, not the 5,000-player result.

## PostgreSQL backup and restore

The backup scripts use `KLYRO_DATABASE_URL` from `/etc/klyro/klyro.env` and the
standard PostgreSQL client tools. The environment file must be readable by the
operator running the script. Store backups in encrypted off-host storage and
schedule a restore test:

```bash
sudo apt-get install -y postgresql-client
sudo bash server/scripts/backup-postgres.sh /secure/backups/klyro
bash server/scripts/verify-backup.sh \
  /secure/backups/klyro/klyro-postgres-<UTC timestamp>.dump
```

Each custom-format dump has an adjacent `.sha256` checksum file. Verification
checks the checksum and inspects the archive; it does not prove the database
can be restored. Restore only into an isolated, explicitly selected database:

```bash
sudo env ALLOW_DESTRUCTIVE_RESTORE=YES \
  bash server/scripts/restore-postgres.sh \
  /secure/backups/klyro/klyro-postgres-<UTC timestamp>.dump
```

Restore drops conflicting database objects. The script requires the explicit
`ALLOW_DESTRUCTIVE_RESTORE=YES` opt-in.

## Asset migration to S3-compatible storage

The migration utility defaults to a non-mutating listing. Install its optional
dependency and provide the endpoint and credentials through the operator's
secret environment:

```bash
python3 -m pip install boto3
S3_ENDPOINT_URL=https://s3.example.com \
S3_BUCKET=klyro-assets \
AWS_ACCESS_KEY_ID="$S3_ACCESS_KEY" \
AWS_SECRET_ACCESS_KEY="$S3_SECRET_KEY" \
python3 server/scripts/migrate-assets.py /path/to/old/assets
```

Review the source keys and sizes, then repeat with `--execute` to upload each
regular file and verify its object size. The tool does not delete source files
or destination objects, preserve POSIX metadata, or redirect running API reads
and writes to S3. Verify object contents and application compatibility before
any cutover.
