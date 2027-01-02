ALTER TABLE edge_requests ADD COLUMN IF NOT EXISTS proof_method TEXT NOT NULL DEFAULT '';
ALTER TABLE edge_requests ADD COLUMN IF NOT EXISTS delegated INTEGER NOT NULL DEFAULT 0;
ALTER TABLE edge_requests ADD COLUMN IF NOT EXISTS handshake_class TEXT NOT NULL DEFAULT '';
ALTER TABLE edge_requests ADD COLUMN IF NOT EXISTS handshake TEXT NOT NULL DEFAULT '';

ALTER TABLE edge_config ADD COLUMN IF NOT EXISTS agent_exceptions TEXT NOT NULL DEFAULT '[]';

CREATE TABLE IF NOT EXISTS agent_keys (
  id BIGSERIAL PRIMARY KEY,
  agent TEXT NOT NULL,
  key_id TEXT NOT NULL,
  public_key TEXT NOT NULL,
  source TEXT NOT NULL DEFAULT 'manual',
  directory_url TEXT NOT NULL DEFAULT '',
  expires_at INTEGER,
  created_at TEXT NOT NULL,
  updated_at TEXT NOT NULL,
  UNIQUE(agent, key_id)
);

CREATE INDEX IF NOT EXISTS idx_agent_keys_key
  ON agent_keys(key_id);

CREATE TABLE IF NOT EXISTS agent_poppy_keys (
  id BIGSERIAL PRIMARY KEY,
  agent TEXT NOT NULL,
  client_id TEXT NOT NULL,
  key_id TEXT NOT NULL,
  algorithm TEXT NOT NULL,
  jwk TEXT NOT NULL,
  source TEXT NOT NULL DEFAULT 'manual',
  created_at TEXT NOT NULL,
  updated_at TEXT NOT NULL,
  UNIQUE(client_id, key_id)
);

CREATE TABLE IF NOT EXISTS agent_ranges (
  id BIGSERIAL PRIMARY KEY,
  agent TEXT NOT NULL,
  cidr TEXT NOT NULL,
  source_url TEXT NOT NULL DEFAULT '',
  updated_at TEXT NOT NULL,
  UNIQUE(agent, cidr, source_url)
);

CREATE INDEX IF NOT EXISTS idx_agent_ranges_agent
  ON agent_ranges(agent);

CREATE TABLE IF NOT EXISTS trust_sources (
  id BIGSERIAL PRIMARY KEY,
  kind TEXT NOT NULL,
  agent TEXT NOT NULL,
  url TEXT NOT NULL,
  directory_url TEXT NOT NULL DEFAULT '',
  last_attempt_at TEXT NOT NULL DEFAULT '',
  last_success_at TEXT NOT NULL DEFAULT '',
  status TEXT NOT NULL DEFAULT 'never',
  error TEXT NOT NULL DEFAULT '',
  UNIQUE(kind, agent, url)
);
