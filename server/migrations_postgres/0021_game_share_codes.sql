ALTER TABLE games ADD COLUMN IF NOT EXISTS share_code TEXT NOT NULL DEFAULT '';

UPDATE games
SET share_code = 'K' || LPAD(id::TEXT, 7, '0')
WHERE share_code = '';

CREATE UNIQUE INDEX IF NOT EXISTS idx_games_share_code
  ON games(share_code);
