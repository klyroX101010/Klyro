#!/usr/bin/env python3
"""Check a Compose environment file without printing any secret values."""
import argparse
import re
import subprocess
import sys
from pathlib import Path

REQUIRED = (
    "KLYRO_IMAGE",
    "PUBLIC_BASE_URL",
    "POSTGRES_DB",
    "POSTGRES_USER",
    "POSTGRES_PASSWORD",
    "MINIO_ROOT_USER",
    "MINIO_ROOT_PASSWORD",
    "DEVICE_ID_HMAC_SECRET",
    "KLYRO_ASSET_SIGNING_SECRET",
)
PLACEHOLDER = re.compile(r"(change[_ -]?me|replace[_ -]?me|example|your[_ -])", re.I)


def read_env(path):
    values = {}
    for line_number, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        if "=" not in line:
            raise ValueError(f"{path}:{line_number}: expected KEY=value")
        key, value = line.split("=", 1)
        key = key.strip()
        value = value.strip()
        if not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", key):
            raise ValueError(f"{path}:{line_number}: invalid environment variable name")
        if value.startswith(("'", '"')) and value.endswith(value[0]):
            value = value[1:-1]
        values[key] = value
    return values


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("env_file", type=Path, help="staging or production Compose env file")
    parser.add_argument("--compose", type=Path, default=Path(__file__).resolve().parents[1] /
                        "compose.production.yaml", help="Compose file to validate")
    args = parser.parse_args()
    errors = []
    try:
        values = read_env(args.env_file)
    except (OSError, ValueError) as exc:
        print(f"Config error: {exc}", file=sys.stderr)
        return 2

    for key in REQUIRED:
        value = values.get(key, "")
        if not value:
            errors.append(f"{key} is missing or empty")
        elif PLACEHOLDER.search(value):
            errors.append(f"{key} still contains a placeholder")

    secret_names = ("POSTGRES_PASSWORD", "MINIO_ROOT_PASSWORD",
                    "DEVICE_ID_HMAC_SECRET", "KLYRO_ASSET_SIGNING_SECRET")
    for key in secret_names:
        value = values.get(key, "")
        if value and not PLACEHOLDER.search(value) and len(value) < 32:
            errors.append(f"{key} must contain at least 32 characters")

    base_url = values.get("PUBLIC_BASE_URL", "")
    if base_url and not base_url.startswith("https://"):
        errors.append("PUBLIC_BASE_URL must use https://")

    if errors:
        print("Configuration checks failed:")
        for error in errors:
            print(f"- {error}")
        return 1

    command = [
        "docker", "compose", "--env-file", str(args.env_file.resolve()),
        "-f", str(args.compose.resolve()), "config", "--quiet",
    ]
    try:
        result = subprocess.run(command, check=False, capture_output=True, text=True)
    except FileNotFoundError:
        print("Environment checks passed; Docker Compose is unavailable, so YAML interpolation was not checked.")
        return 0
    if result.returncode:
        print("Environment checks passed, but docker compose config failed:", file=sys.stderr)
        print(result.stderr.strip(), file=sys.stderr)
        return result.returncode
    print("Environment values and docker compose config are valid.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
