#!/usr/bin/env python3
"""Run a bounded HTTP load profile over the API's configured room/player shape."""
import argparse
import json
import queue
import sys
import time
import urllib.error
import urllib.request
from concurrent.futures import ThreadPoolExecutor


def render(template, room, player, sequence):
    return (template.replace("{room_id}", str(room))
            .replace("{player_id}", str(player))
            .replace("{sequence}", str(sequence)))


def percentile(samples, value):
    if not samples:
        return 0.0
    ordered = sorted(samples)
    return ordered[min(len(ordered) - 1, int((len(ordered) - 1) * value))]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--url-template", required=True,
                        help="HTTP URL; may use {room_id}, {player_id}, and {sequence}")
    parser.add_argument("--method", choices=("GET", "POST"), default="GET")
    parser.add_argument("--body-template", help="JSON body with the same format placeholders")
    parser.add_argument("--token", help="Bearer token for the API, if required")
    parser.add_argument("--token-file", help="one bearer token per logical player, one per line")
    parser.add_argument("--rooms", type=int, default=100)
    parser.add_argument("--players-per-room", type=int, default=50)
    parser.add_argument("--target-rps", type=int, default=1000,
                        help="request/message rate for this one API node")
    parser.add_argument("--duration-seconds", type=int, default=60)
    parser.add_argument("--workers", type=int, default=256)
    parser.add_argument("--timeout", type=float, default=5)
    parser.add_argument("--min-achieved-ratio", type=float, default=0.95)
    args = parser.parse_args()
    if min(args.rooms, args.players_per_room, args.target_rps, args.duration_seconds, args.workers) < 1:
        parser.error("rooms, players-per-room, target-rps, duration-seconds, and workers must be positive")
    if not 0 < args.min_achieved_ratio <= 1:
        parser.error("--min-achieved-ratio must be between 0 and 1")
    if args.method == "POST" and args.body_template is None:
        parser.error("--body-template is required for POST")

    body_template = args.body_template
    if body_template is not None:
        try:
            json.loads(render(body_template, 0, 0, 0))
        except ValueError as exc:
            parser.error(f"--body-template must be valid JSON with supported placeholders: {exc}")

    headers = {"Accept": "application/json", "User-Agent": "Klyro-Phase1-LoadTest/1.0"}
    tokens = []
    if args.token_file:
        try:
            with open(args.token_file, encoding="utf-8") as token_file:
                tokens = [line.strip() for line in token_file if line.strip()]
        except OSError as exc:
            parser.error(f"cannot read --token-file: {exc}")
        required_tokens = args.rooms * args.players_per_room
        if len(tokens) < required_tokens:
            parser.error(f"--token-file must contain at least {required_tokens} non-empty player tokens")
    elif args.token:
        headers["Authorization"] = "Bearer " + args.token
    failures = 0
    latencies = []
    completed = 0
    in_flight = 0
    completions = queue.Queue()
    started = time.monotonic()
    deadline = started + args.duration_seconds
    next_request = started
    sequence = 0

    def request_one(number):
        room = number % args.rooms
        player = (number // args.rooms) % args.players_per_room
        request_headers = dict(headers)
        if tokens:
            request_headers["Authorization"] = "Bearer " + tokens[room * args.players_per_room + player]
        url = render(args.url_template, room, player, number)
        body = None
        if body_template is not None:
            body = render(body_template, room, player, number).encode("utf-8")
            request_headers["Content-Type"] = "application/json"
        request = urllib.request.Request(url, data=body, headers=request_headers, method=args.method)
        before = time.monotonic()
        try:
            with urllib.request.urlopen(request, timeout=args.timeout) as response:
                response.read(4096)
                status = response.status
        except urllib.error.HTTPError as error:
            status = error.code
            error.read(4096)
        except (urllib.error.URLError, TimeoutError, OSError):
            status = 0
        elapsed = (time.monotonic() - before) * 1000
        return status, elapsed

    try:
        with ThreadPoolExecutor(max_workers=args.workers) as executor:
            while time.monotonic() < deadline:
                now = time.monotonic()
                if now >= next_request:
                    if in_flight < args.workers * 4:
                        future = executor.submit(request_one, sequence)
                        future.add_done_callback(completions.put)
                        in_flight += 1
                        sequence += 1
                    next_request += 1 / args.target_rps
                else:
                    time.sleep(min(next_request - now, 0.002))
                while True:
                    try:
                        future = completions.get_nowait()
                    except queue.Empty:
                        break
                    status, elapsed = future.result()
                    in_flight -= 1
                    completed += 1
                    latencies.append(elapsed)
                    if status < 200 or status >= 400:
                        failures += 1
            while in_flight:
                future = completions.get()
                status, elapsed = future.result()
                in_flight -= 1
                completed += 1
                latencies.append(elapsed)
                if status < 200 or status >= 400:
                    failures += 1
    except KeyboardInterrupt:
        print("Load test interrupted.", file=sys.stderr)
        return 130

    elapsed_seconds = time.monotonic() - started
    achieved_rps = completed / elapsed_seconds if elapsed_seconds else 0
    print(json.dumps({
        "node_target_rps": args.target_rps,
        "achieved_rps": round(achieved_rps, 2),
        "rooms": args.rooms,
        "players_per_room": args.players_per_room,
        "logical_players": args.rooms * args.players_per_room,
        "requests": completed,
        "failed_requests": failures,
        "duration_seconds": round(elapsed_seconds, 2),
        "latency_ms": {
            "p50": round(percentile(latencies, 0.50), 2),
            "p95": round(percentile(latencies, 0.95), 2),
            "p99": round(percentile(latencies, 0.99), 2),
        },
    }, indent=2))
    if not completed:
        print("No responses completed.", file=sys.stderr)
        return 1
    if achieved_rps < args.target_rps * args.min_achieved_ratio:
        print("Achieved throughput was below the configured acceptance ratio.", file=sys.stderr)
        return 1
    if failures / completed > 0.01:
        print("More than 1% of requests failed (HTTP status >= 400 or network error).", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
