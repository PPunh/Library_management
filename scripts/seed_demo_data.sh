#!/bin/sh
set -eu

cd "$(dirname "$0")/.."
docker compose exec -T db sh -c \
  'exec psql -v ON_ERROR_STOP=1 -U "$POSTGRES_USER" -d "$POSTGRES_DB"' \
  < db/seed_demo.sql
