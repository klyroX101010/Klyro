#!/usr/bin/env python3
"""Check readiness of each API node and confirm nginx reaches both nodes."""
import argparse
import json
import sys
import time
import urllib.error
import urllib.request


def fetch(url, timeout):
    request = urllib.request.Request(url, headers={"Accept": "application/json"})
    with urllib.request.urlopen(request, timeout=timeout) as response:
        return response.status, response.headers, response.read(65536)


def ready(url, timeout):
    status, _, body = fetch(url.rstrip("/") + "/ready", timeout)
    if status != 200:
        raise RuntimeError(f"{url}/ready returned HTTP {status}")
    document = json.loads(body)
    if document.get("status") != "ready" or document.get("database") != "ok":
        raise RuntimeError(f"{url}/ready did not report status=ready and database=ok")
    return document.get("instanceId", "unknown")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--proxy-url", required=True, help="nginx origin, for example http://localhost:8080")
    parser.add_argument("--api1-url", required=True, help="direct API 1 origin reachable from this runner")
    parser.add_argument("--api2-url", required=True, help="direct API 2 origin reachable from this runner")
    parser.add_argument("--probes", type=int, default=20)
    parser.add_argument("--timeout", type=float, default=3)
    args = parser.parse_args()
    if args.probes < 2:
        parser.error("--probes must be at least 2")

    try:
        for name, url in (("api1", args.api1_url), ("api2", args.api2_url)):
            instance = ready(url, args.timeout)
            print(f"{name} readiness OK (instanceId={instance})")

        upstreams = set()
        for _ in range(args.probes):
            status, headers, body = fetch(args.proxy_url.rstrip("/") + "/ready", args.timeout)
            document = json.loads(body)
            if status != 200 or document.get("status") != "ready":
                raise RuntimeError(f"proxy readiness request returned HTTP {status} or non-ready status")
            upstream = headers.get("X-Klyro-Upstream", "")
            if not upstream:
                raise RuntimeError("nginx response is missing X-Klyro-Upstream")
            upstreams.add(upstream)
        if len(upstreams) < 2:
            raise RuntimeError(f"proxy probes reached fewer than two API upstreams: {sorted(upstreams)}")
        print(f"nginx readiness and round-robin OK across {len(upstreams)} upstreams: {', '.join(sorted(upstreams))}")
        return 0
    except (OSError, urllib.error.URLError, json.JSONDecodeError, RuntimeError) as exc:
        print(f"Multinode smoke check failed: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
