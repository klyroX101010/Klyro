CREATE TABLE IF NOT EXISTS game_projects (
  game_id BIGINT PRIMARY KEY,
  project_json TEXT NOT NULL,
  updated_at TEXT NOT NULL,
  FOREIGN KEY(game_id) REFERENCES games(id) ON DELETE CASCADE
);
