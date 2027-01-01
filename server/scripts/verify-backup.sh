#!/usr/bin/env bash
set -euo pipefail

if [[ $# -ne 1 ]]; then
    echo "Usage: $0 BACKUP.dump" >&2
    exit 2
fi

archive="$1"
checksum="$archive.sha256"
[[ -s "$archive" ]] || { echo "Backup is missing or empty: $archive" >&2; exit 1; }
[[ -s "$checksum" ]] || { echo "Checksum file is missing: $checksum" >&2; exit 1; }
command -v pg_restore >/dev/null 2>&1 || {
    echo "pg_restore is required to verify a custom-format archive" >&2
    exit 2
}

expected="$(tr -d '[:space:]' < "$checksum")"
actual="$(sha256sum "$archive" | awk '{print $1}')"
[[ "$expected" =~ ^[[:xdigit:]]{64}$ ]] || {
    echo "Checksum file must contain one SHA-256 digest" >&2
    exit 1
}
[[ "$actual" == "$expected" ]] || { echo "Checksum mismatch" >&2; exit 1; }
pg_restore --list "$archive" >/dev/null
echo "Backup checksum and PostgreSQL archive contents are valid."
