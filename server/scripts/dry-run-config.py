#!/usr/bin/env python3
"""Validate a native Klyro server environment file without printing secrets."""
import argparse
import re
import sys
from pathlib import Path

PLACEHOLDER = re.compile(r"(change[_ -]?me|replace[_ -]?me|example|your[_ -])", re.I)
KEY = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")


def read_env(path):
    values = {}
    for line_number, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        if "=" not in line:
            raise ValueError(f"{path}:{line_number}: expected KEY=value")
        key, value = (part.strip() for part in line.split("=", 1))
        if not KEY.fullmatch(key):
            raise ValueError(f"{path}:{line_number}: invalid environment variable name")
        if value.startswith(("'", '"')) and value.endswith(value[0]):
            value = value[1:-1]
        values[key] = value
    return values


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("env_file", type=Path, help="native server environment file")
    args = parser.parse_args()
    try:
        values = read_env(args.env_file)
    except (OSError, ValueError) as exc:
        print(f"Config error: {exc}", file=sys.stderr)
        return 2

    errors = []
    for key in ("KLYRO_HOST", "KLYRO_PORT", "KLYRO_MIGRATIONS", "KLYRO_WEB",
                "KLYRO_ASSETS", "PUBLIC_BASE_URL"):
        if not values.get(key):
            errors.append(f"{key} is missing or empty")

    for key, value in values.items():
        if value and PLACEHOLDER.search(value):
            errors.append(f"{key} still contains a placeholder")

    database_url = values.get("KLYRO_DATABASE_URL", "")
    if database_url and not database_url.startswith(("postgresql://", "postgres://")):
        errors.append("KLYRO_DATABASE_URL must be a PostgreSQL URL or be empty")
    if not database_url and not values.get("KLYRO_DATABASE"):
        errors.append("set KLYRO_DATABASE or KLYRO_DATABASE_URL")

    redis_url = values.get("KLYRO_REDIS_URL", "")
    if redis_url and not redis_url.startswith("redis://"):
        errors.append("KLYRO_REDIS_URL must use redis:// or be empty")

    asset_provider = values.get("KLYRO_ASSET_PROVIDER", "")
    if asset_provider == "s3":
        for key in ("KLYRO_ASSET_SIGNING_SECRET", "KLYRO_S3_PUBLIC_URL"):
            if not values.get(key):
                errors.append(f"{key} is required when KLYRO_ASSET_PROVIDER=s3")
        secret = values.get("KLYRO_ASSET_SIGNING_SECRET", "")
        if secret and len(secret) < 32:
            errors.append("KLYRO_ASSET_SIGNING_SECRET must contain at least 32 characters")

    public_url = values.get("PUBLIC_BASE_URL", "")
    if public_url and not public_url.startswith("https://"):
        errors.append("PUBLIC_BASE_URL must use https://")

    port = values.get("KLYRO_PORT", "")
    if port:
        try:
            if not 1 <= int(port) <= 65535:
                raise ValueError
        except ValueError:
            errors.append("KLYRO_PORT must be an integer from 1 to 65535")

    pool_size = values.get("KLYRO_DATABASE_POOL_SIZE", "")
    if pool_size:
        try:
            if int(pool_size) < 1:
                raise ValueError
        except ValueError:
            errors.append("KLYRO_DATABASE_POOL_SIZE must be a positive integer")

    for key in ("DEVICE_ID_HMAC_SECRET", "EDGE_TELEMETRY_SECRET"):
        secret = values.get(key, "")
        if secret and len(secret) < 32:
            errors.append(f"{key} must contain at least 32 characters when set")

    if errors:
        print("Configuration checks failed:")
        for error in errors:
            print(f"- {error}")
        return 1
    print("Klyro environment values are valid.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
