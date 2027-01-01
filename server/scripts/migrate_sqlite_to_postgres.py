#!/usr/bin/env python3
import argparse
import csv
import io
import os
import sqlite3
import subprocess
import sys
from pathlib import Path


def quote_identifier(value):
    return '"' + value.replace('"', '""') + '"'


def psql(database_url, sql, input_bytes=None):
    command = ["psql", database_url, "-v", "ON_ERROR_STOP=1", "-q"]
    result = subprocess.run(command, input=input_bytes, stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE)
    if sql:
        result = subprocess.run(command + ["-A", "-t", "-c", sql], input=input_bytes,
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if result.returncode:
        raise RuntimeError(result.stderr.decode("utf-8", "replace").strip())
    return result.stdout


def tables(connection):
    rows = connection.execute(
        "SELECT name FROM sqlite_master WHERE type='table' "
        "AND name NOT LIKE 'sqlite_%' ORDER BY name"
    ).fetchall()
    return [row[0] for row in rows]


def export_sqlite(sqlite_path, output_dir):
    connection = sqlite3.connect(sqlite_path)
    connection.row_factory = sqlite3.Row
    output = Path(output_dir)
    output.mkdir(parents=True, exist_ok=True)
    counts = {}
    for table in tables(connection):
        rows = connection.execute('SELECT * FROM ' + quote_identifier(table)).fetchall()
        if not rows:
            columns = [row[1] for row in connection.execute(
                'PRAGMA table_info(' + quote_identifier(table) + ')')]
        else:
            columns = list(rows[0].keys())
        with (output / (table + '.csv')).open("w", newline="", encoding="utf-8") as handle:
            writer = csv.writer(handle)
            writer.writerow(columns)
            for row in rows:
                writer.writerow([None if row[column] is None else row[column]
                                 for column in columns])
        counts[table] = len(rows)
    connection.close()
    return counts


def import_postgres(database_url, input_dir, truncate=False):
    input_path = Path(input_dir)
    files = sorted(input_path.glob("*.csv"))
    if truncate:
        names = [quote_identifier(path.stem) for path in files]
        psql(database_url, "TRUNCATE TABLE " + ", ".join(names) + " CASCADE")
    for path in files:
        table = path.stem
        with path.open("r", newline="", encoding="utf-8") as handle:
            reader = csv.reader(handle)
            columns = next(reader)
        if not columns:
            continue
        with path.open("rb") as handle:
            csv_bytes = handle.read()
        copy_sql = (
            "\\copy " + quote_identifier(table) + " (" +
            ", ".join(quote_identifier(column) for column in columns) +
            ") FROM STDIN WITH (FORMAT csv, HEADER true)\n"
        )
        payload = copy_sql.encode("utf-8") + csv_bytes
        psql(database_url, None, payload)


def verify(sqlite_path, database_url):
    connection = sqlite3.connect(sqlite_path)
    mismatches = []
    for table in tables(connection):
        sqlite_count = connection.execute(
            'SELECT COUNT(*) FROM ' + quote_identifier(table)).fetchone()[0]
        output = psql(database_url,
            "SELECT COUNT(*) FROM " + quote_identifier(table)).decode("utf-8", "replace")
        postgres_count = int(output.strip().splitlines()[-1].strip().strip('|').strip())
        if sqlite_count != postgres_count:
            mismatches.append((table, sqlite_count, postgres_count))
    connection.close()
    if mismatches:
        for table, sqlite_count, postgres_count in mismatches:
            print(f"MISMATCH {table}: SQLite={sqlite_count} PostgreSQL={postgres_count}",
                  file=sys.stderr)
        return False
    print("Row-count verification passed")
    return True


def main():
    parser = argparse.ArgumentParser(
        description="Export SQLite data and import it into PostgreSQL")
    subcommands = parser.add_subparsers(dest="command", required=True)
    export = subcommands.add_parser("export")
    export.add_argument("sqlite", help="SQLite database path")
    export.add_argument("output_dir", help="CSV export directory")
    transfer = subcommands.add_parser("import")
    transfer.add_argument("sqlite", help="SQLite database used for verification")
    transfer.add_argument("input_dir", help="CSV export directory")
    transfer.add_argument("--truncate", action="store_true")
    transfer.add_argument("--database-url", default=os.getenv("KLYRO_DATABASE_URL"))
    args = parser.parse_args()

    if args.command == "export":
        counts = export_sqlite(args.sqlite, args.output_dir)
        for table, count in counts.items():
            print(f"{table}: {count}")
        return
    if not args.database_url:
        raise RuntimeError("Set KLYRO_DATABASE_URL or pass --database-url")
    import_postgres(args.database_url, args.input_dir, args.truncate)
    if not verify(args.sqlite, args.database_url):
        raise SystemExit(2)


if __name__ == "__main__":
    try:
        main()
    except Exception as error:
        print(f"Migration failed: {error}", file=sys.stderr)
        raise SystemExit(1)
