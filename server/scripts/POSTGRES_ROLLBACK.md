# PostgreSQL migration and rollback

## Deploy

1. Start with PostgreSQL and run the migrations using `KLYRO_DATABASE_URL`.
2. Export SQLite data:
   `python3 server/scripts/migrate_sqlite_to_postgres.py export /data/klyro.sqlite postgres_export`
3. Import and verify:
   `python3 server/scripts/migrate_sqlite_to_postgres.py import /data/klyro.sqlite postgres_export --database-url "$KLYRO_DATABASE_URL"`

The import verifies every exported table's row count against SQLite. Use `--truncate` only when re-importing into a disposable database.

## Rollback

Unset `KLYRO_DATABASE_URL` and restart with `KLYRO_DATABASE=/data/klyro.sqlite` (the SQLite migrations and data remain intact). If PostgreSQL import was partial, restore the PostgreSQL database or drop/recreate it, then repeat the export/import. Re-run migrations is safe because the server tracks applied migration versions.
