#!/usr/bin/env python3
"""Copy a local asset tree into an S3-compatible bucket and verify each upload."""
import argparse
import mimetypes
import os
import sys
from pathlib import Path


def ensure_bucket(client, bucket):
    from botocore.exceptions import ClientError
    try:
        client.head_bucket(Bucket=bucket)
    except ClientError as error:
        status = error.response.get("ResponseMetadata", {}).get("HTTPStatusCode")
        code = error.response.get("Error", {}).get("Code")
        if status != 404 and code not in ("404", "NoSuchBucket"):
            raise
        client.create_bucket(Bucket=bucket)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="local asset directory to migrate")
    parser.add_argument("--bucket", default=os.environ.get("S3_BUCKET", "klyro-assets"))
    parser.add_argument("--prefix", default=os.environ.get("S3_PREFIX", "").strip("/"))
    parser.add_argument("--execute", action="store_true", help="perform uploads (default is a listing-only dry run)")
    args = parser.parse_args()

    root = args.source.resolve()
    if not root.is_dir():
        parser.error(f"asset source is not a directory: {root}")
    files = sorted(path for path in root.rglob("*") if path.is_file() and not path.is_symlink())
    if not files:
        print(f"No regular files found under {root}")
        return 0

    client = None
    if args.execute:
        try:
            import boto3
            from botocore.config import Config
        except ImportError:
            print("Install the migration dependency with: python -m pip install boto3", file=sys.stderr)
            return 2
        endpoint = os.environ.get("S3_ENDPOINT_URL")
        access_key = os.environ.get("AWS_ACCESS_KEY_ID")
        secret_key = os.environ.get("AWS_SECRET_ACCESS_KEY")
        if not endpoint or not access_key or not secret_key:
            print("Set S3_ENDPOINT_URL, AWS_ACCESS_KEY_ID, and AWS_SECRET_ACCESS_KEY.", file=sys.stderr)
            return 2
        client = boto3.client(
            "s3", endpoint_url=endpoint, region_name=os.environ.get("AWS_DEFAULT_REGION", "us-east-1"),
            aws_access_key_id=access_key, aws_secret_access_key=secret_key,
            config=Config(signature_version="s3v4", retries={"max_attempts": 5}),
        )
        try:
            ensure_bucket(client, args.bucket)
        except Exception as error:
            print(f"Could not ensure destination bucket {args.bucket}: {error}", file=sys.stderr)
            return 1

    for path in files:
        relative = path.relative_to(root).as_posix()
        key = "/".join(part for part in (args.prefix, relative) if part)
        if not args.execute:
            print(f"Would upload {relative} -> s3://{args.bucket}/{key}")
            continue
        content_type = mimetypes.guess_type(path.name)[0] or "application/octet-stream"
        client.upload_file(str(path), args.bucket, key, ExtraArgs={"ContentType": content_type})
        remote = client.head_object(Bucket=args.bucket, Key=key)
        if remote.get("ContentLength") != path.stat().st_size:
            print(f"Verification failed for s3://{args.bucket}/{key}: size differs", file=sys.stderr)
            return 1
        print(f"Uploaded and verified s3://{args.bucket}/{key}")
    if not args.execute:
        print(f"Dry run complete: {len(files)} files; pass --execute to upload.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
