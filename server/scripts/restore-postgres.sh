#!/usr/bin/env bash
set -euo pipefail

script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
compose_file="${COMPOSE_FILE:-$script_dir/../compose.production.yaml}"
compose_dir="$(cd -- "$(dirname -- "$compose_file")" && pwd)"
env_file="${COMPOSE_ENV_FILE:-$compose_dir/.env.production}"

if [[ $# -ne 1 ]]; then
    echo "Usage: ALLOW_DESTRUCTIVE_RESTORE=YES $0 BACKUP.dump" >&2
    exit 2
fi
if [[ "${ALLOW_DESTRUCTIVE_RESTORE:-}" != "YES" ]]; then
    echo "Refusing destructive restore. Set ALLOW_DESTRUCTIVE_RESTORE=YES explicitly." >&2
    exit 2
fi
"$script_dir/verify-backup.sh" "$1"

echo "Restoring $1 over the configured PostgreSQL database; existing objects may be dropped."
docker compose --env-file "$env_file" -f "$compose_file" exec -T postgres sh -ec \
    'exec pg_restore --clean --if-exists --no-owner --no-privileges --username="$POSTGRES_USER" --dbname="$POSTGRES_DB"' \
    < "$1"
echo "PostgreSQL restore completed."
