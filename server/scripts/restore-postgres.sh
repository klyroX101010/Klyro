#!/usr/bin/env bash
set -euo pipefail

if [[ $# -ne 1 ]]; then
    echo "Usage: ALLOW_DESTRUCTIVE_RESTORE=YES $0 BACKUP.dump" >&2
    exit 2
fi
if [[ "${ALLOW_DESTRUCTIVE_RESTORE:-}" != "YES" ]]; then
    echo "Refusing destructive restore. Set ALLOW_DESTRUCTIVE_RESTORE=YES explicitly." >&2
    exit 2
fi

env_file="${KLYRO_ENV_FILE:-/etc/klyro/klyro.env}"
[[ -r "$env_file" ]] || {
    echo "Klyro environment file is not readable: $env_file" >&2
    exit 2
}
set -a
# shellcheck disable=SC1090
source "$env_file"
set +a
[[ -n "${KLYRO_DATABASE_URL:-}" ]] || {
    echo "KLYRO_DATABASE_URL must be set for PostgreSQL restore" >&2
    exit 2
}
command -v pg_restore >/dev/null 2>&1 || {
    echo "pg_restore is required; install the PostgreSQL client tools" >&2
    exit 2
}

"$(dirname -- "${BASH_SOURCE[0]}")/verify-backup.sh" "$1"
echo "Restoring $1 over the configured PostgreSQL database; existing objects may be dropped."
pg_restore --clean --if-exists --no-owner --no-privileges \
    --dbname="$KLYRO_DATABASE_URL" "$1"
echo "PostgreSQL restore completed."
