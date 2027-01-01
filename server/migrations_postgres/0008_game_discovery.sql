ALTER TABLE games ADD COLUMN IF NOT EXISTS is_featured INTEGER NOT NULL DEFAULT 0;

CREATE INDEX IF NOT EXISTS idx_games_featured
  ON games(is_featured, visits DESC);

CREATE INDEX IF NOT EXISTS idx_game_visits_recent
  ON game_visits(game_id, visited_at DESC);
