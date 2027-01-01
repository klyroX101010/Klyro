#!/usr/bin/env bash
set -euo pipefail

script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
compose_file="${COMPOSE_FILE:-$script_dir/../compose.production.yaml}"
compose_dir="$(cd -- "$(dirname -- "$compose_file")" && pwd)"
env_file="${COMPOSE_ENV_FILE:-$compose_dir/.env.production}"
destination="${1:-$script_dir/../backups}"
mkdir -p "$destination"

if ! command -v docker >/dev/null 2>&1; then
    echo "docker is required (with the Compose plugin)" >&2
    exit 2
fi

stamp="$(date -u +%Y%m%dT%H%M%SZ)"
archive="$destination/klyro-postgres-$stamp.dump"
partial="$archive.partial"
checksum="$archive.sha256"
checksum_partial="$checksum.partial"
cleanup() {
    rm -f -- "$partial" "$checksum_partial"
}
trap cleanup EXIT

docker compose --env-file "$env_file" -f "$compose_file" exec -T postgres sh -ec \
    'exec pg_dump --username="$POSTGRES_USER" --dbname="$POSTGRES_DB" --format=custom --no-owner' \
    > "$partial"
test -s "$partial"
docker compose --env-file "$env_file" -f "$compose_file" exec -T postgres sh -ec \
    'pg_restore --list' < "$partial" >/dev/null
sha256sum "$partial" | awk '{print $1}' > "$checksum_partial"
mv -- "$partial" "$archive"
mv -- "$checksum_partial" "$checksum"
printf 'Backup created: %s\nChecksum: %s\n' "$archive" "$checksum"
