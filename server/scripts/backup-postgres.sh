#!/usr/bin/env bash
set -euo pipefail

destination="${1:-/var/backups/klyro}"
env_file="${KLYRO_ENV_FILE:-/etc/klyro/klyro.env}"
[[ -r "$env_file" ]] || {
    echo "Klyro environment file is not readable: $env_file" >&2
    exit 2
}
# This file is root-owned and mode 0640; it is the service's trusted environment.
set -a
# shellcheck disable=SC1090
source "$env_file"
set +a

[[ -n "${KLYRO_DATABASE_URL:-}" ]] || {
    echo "KLYRO_DATABASE_URL must be set for PostgreSQL backups" >&2
    exit 2
}
command -v pg_dump >/dev/null 2>&1 || {
    echo "pg_dump is required; install the PostgreSQL client tools" >&2
    exit 2
}
mkdir -p "$destination"

stamp="$(date -u +%Y%m%dT%H%M%SZ)"
archive="$destination/klyro-postgres-$stamp.dump"
partial="$archive.partial"
checksum="$archive.sha256"
checksum_partial="$checksum.partial"
cleanup() {
    rm -f -- "$partial" "$checksum_partial"
}
trap cleanup EXIT

pg_dump --dbname="$KLYRO_DATABASE_URL" --format=custom --no-owner > "$partial"
test -s "$partial"
pg_restore --list "$partial" >/dev/null
sha256sum "$partial" | awk '{print $1}' > "$checksum_partial"
mv -- "$partial" "$archive"
mv -- "$checksum_partial" "$checksum"
printf 'Backup created: %s\nChecksum: %s\n' "$archive" "$checksum"
