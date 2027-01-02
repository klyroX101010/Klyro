ALTER TABLE game_projects
  ADD COLUMN revision BIGINT NOT NULL DEFAULT 1;

CREATE TABLE IF NOT EXISTS game_project_versions (
  id BIGSERIAL PRIMARY KEY,
  game_id BIGINT NOT NULL,
  user_id BIGINT NOT NULL,
  revision BIGINT NOT NULL,
  project_json TEXT NOT NULL,
  created_at TEXT NOT NULL,
  FOREIGN KEY(game_id) REFERENCES games(id) ON DELETE CASCADE,
  FOREIGN KEY(user_id) REFERENCES users(id) ON DELETE CASCADE
);

CREATE INDEX IF NOT EXISTS idx_game_project_versions_game
  ON game_project_versions(game_id, id DESC);

CREATE UNIQUE INDEX IF NOT EXISTS idx_game_project_versions_revision
  ON game_project_versions(game_id, revision);

INSERT INTO game_project_versions(game_id, user_id, revision, project_json, created_at)
SELECT p.game_id, g.owner_id, p.revision, p.project_json, p.updated_at
FROM game_projects p
JOIN games g ON g.id = p.game_id;

CREATE TABLE IF NOT EXISTS game_collaborators (
  game_id BIGINT NOT NULL,
  user_id BIGINT NOT NULL,
  permission TEXT NOT NULL CHECK(permission IN ('viewer', 'editor')),
  invited_by BIGINT NOT NULL,
  created_at TEXT NOT NULL,
  PRIMARY KEY(game_id, user_id),
  FOREIGN KEY(game_id) REFERENCES games(id) ON DELETE CASCADE,
  FOREIGN KEY(user_id) REFERENCES users(id) ON DELETE CASCADE,
  FOREIGN KEY(invited_by) REFERENCES users(id) ON DELETE CASCADE
);

CREATE TABLE IF NOT EXISTS studio_part_locks (
  game_id BIGINT NOT NULL,
  part_name TEXT NOT NULL,
  user_id BIGINT NOT NULL,
  expires_at TEXT NOT NULL,
  PRIMARY KEY(game_id, part_name),
  FOREIGN KEY(game_id) REFERENCES games(id) ON DELETE CASCADE,
  FOREIGN KEY(user_id) REFERENCES users(id) ON DELETE CASCADE
);

CREATE INDEX IF NOT EXISTS idx_studio_part_locks_expiry
  ON studio_part_locks(expires_at);

CREATE TABLE IF NOT EXISTS studio_presence (
  game_id BIGINT NOT NULL,
  user_id BIGINT NOT NULL,
  selected_part TEXT NOT NULL DEFAULT '',
  cursor_json TEXT NOT NULL,
  updated_at TEXT NOT NULL,
  expires_at TEXT NOT NULL,
  PRIMARY KEY(game_id, user_id),
  FOREIGN KEY(game_id) REFERENCES games(id) ON DELETE CASCADE,
  FOREIGN KEY(user_id) REFERENCES users(id) ON DELETE CASCADE
);

CREATE INDEX IF NOT EXISTS idx_studio_presence_expiry
  ON studio_presence(expires_at);
