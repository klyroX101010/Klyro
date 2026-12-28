ALTER TABLE games ADD COLUMN share_code TEXT NOT NULL DEFAULT '';

UPDATE games
SET share_code = 'K' || printf('%07d', id)
WHERE share_code = '';

CREATE UNIQUE INDEX IF NOT EXISTS idx_games_share_code
  ON games(share_code);
