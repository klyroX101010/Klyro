-- Remove legacy external WAF integrations and workspace plans. Klyro WAF
-- stores its own blocks and actor rules with integration_id = 0.
DELETE FROM waf_ip_blocks;
DELETE FROM waf_fingerprint_rules;
DROP TABLE IF EXISTS waf_integrations;
DELETE FROM enforcement_audit WHERE kind = 'plan';

CREATE TABLE enforcement_state_klyro (
  id INTEGER PRIMARY KEY CHECK (id = 1),
  organization_id TEXT NOT NULL,
  mode TEXT NOT NULL DEFAULT 'monitor',
  updated_at TEXT NOT NULL
);
INSERT INTO enforcement_state_klyro(id, organization_id, mode, updated_at)
  SELECT id, organization_id, mode, updated_at FROM enforcement_state;
DROP TABLE enforcement_state;
ALTER TABLE enforcement_state_klyro RENAME TO enforcement_state;

CREATE INDEX IF NOT EXISTS idx_waf_ip_blocks_address
    ON waf_ip_blocks(integration_id, address, expires_at);
CREATE INDEX IF NOT EXISTS idx_waf_fingerprint_rules_actor
    ON waf_fingerprint_rules(integration_id, actor_id, status);
