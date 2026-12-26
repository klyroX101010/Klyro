CREATE TABLE IF NOT EXISTS game_passes (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  game_id INTEGER NOT NULL,
  name TEXT NOT NULL,
  description TEXT NOT NULL DEFAULT '',
  price INTEGER NOT NULL DEFAULT 0,
  perk TEXT NOT NULL DEFAULT 'speed',
  created_at TEXT NOT NULL,
  FOREIGN KEY(game_id) REFERENCES games(id) ON DELETE CASCADE
);

CREATE INDEX IF NOT EXISTS idx_game_passes_game
  ON game_passes(game_id, price);

CREATE TABLE IF NOT EXISTS game_pass_ownership (
  pass_id INTEGER NOT NULL,
  user_id INTEGER NOT NULL,
  acquired_at TEXT NOT NULL,
  PRIMARY KEY(pass_id, user_id),
  FOREIGN KEY(pass_id) REFERENCES game_passes(id) ON DELETE CASCADE,
  FOREIGN KEY(user_id) REFERENCES users(id) ON DELETE CASCADE
);

INSERT OR IGNORE INTO users(username, display_name, password_salt, password_hash, bio, role, created_at)
VALUES('klyro_shop', 'Klyro Shop', 'disabled', 'disabled',
       'Official Klyro Marketplace items.', 'shop', '2026-01-01T00:00:00.000Z');

INSERT INTO assets(creator_id, name, description, asset_type, content_url, price, state, created_at)
SELECT id, 'Explorer Hat', 'A classic hat for new explorers.', 'Hat', '', 25, 'approved', '2026-01-01T00:00:00.000Z'
FROM users WHERE username = 'klyro_shop'
  AND NOT EXISTS (SELECT 1 FROM assets a WHERE a.creator_id = users.id AND a.name = 'Explorer Hat');

INSERT INTO assets(creator_id, name, description, asset_type, content_url, price, state, created_at)
SELECT id, 'Speed Sneakers', 'Light shoes that look fast.', 'Shoes', '', 40, 'approved', '2026-01-01T00:00:00.000Z'
FROM users WHERE username = 'klyro_shop'
  AND NOT EXISTS (SELECT 1 FROM assets a WHERE a.creator_id = users.id AND a.name = 'Speed Sneakers');

INSERT INTO assets(creator_id, name, description, asset_type, content_url, price, state, created_at)
SELECT id, 'Star Trail', 'Leave a trail of stars behind you.', 'Trail', '', 60, 'approved', '2026-01-01T00:00:00.000Z'
FROM users WHERE username = 'klyro_shop'
  AND NOT EXISTS (SELECT 1 FROM assets a WHERE a.creator_id = users.id AND a.name = 'Star Trail');

INSERT INTO assets(creator_id, name, description, asset_type, content_url, price, state, created_at)
SELECT id, 'Neon Shirt', 'A bright shirt that stands out at night.', 'Shirt', '', 75, 'approved', '2026-01-01T00:00:00.000Z'
FROM users WHERE username = 'klyro_shop'
  AND NOT EXISTS (SELECT 1 FROM assets a WHERE a.creator_id = users.id AND a.name = 'Neon Shirt');

INSERT INTO assets(creator_id, name, description, asset_type, content_url, price, state, created_at)
SELECT id, 'Floating Crown', 'A crown for players at the top.', 'Hat', '', 100, 'approved', '2026-01-01T00:00:00.000Z'
FROM users WHERE username = 'klyro_shop'
  AND NOT EXISTS (SELECT 1 FROM assets a WHERE a.creator_id = users.id AND a.name = 'Floating Crown');

INSERT INTO assets(creator_id, name, description, asset_type, content_url, price, state, created_at)
SELECT id, 'Founder Cape', 'A cape for the first Klyro founders.', 'Back', '', 150, 'approved', '2026-01-01T00:00:00.000Z'
FROM users WHERE username = 'klyro_shop'
  AND NOT EXISTS (SELECT 1 FROM assets a WHERE a.creator_id = users.id AND a.name = 'Founder Cape');
