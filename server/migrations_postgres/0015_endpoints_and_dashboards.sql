ALTER TABLE decoys ADD COLUMN IF NOT EXISTS allowed_methods TEXT NOT NULL DEFAULT '[]';
ALTER TABLE decoys ADD COLUMN IF NOT EXISTS capture_body INTEGER NOT NULL DEFAULT 0;
ALTER TABLE decoys ADD COLUMN IF NOT EXISTS expected_content_type TEXT NOT NULL DEFAULT '';

ALTER TABLE decoy_detections ADD COLUMN IF NOT EXISTS property_id BIGINT;
ALTER TABLE decoy_detections ADD COLUMN IF NOT EXISTS source TEXT NOT NULL DEFAULT 'decoy_link';
ALTER TABLE decoy_detections ADD COLUMN IF NOT EXISTS request_body TEXT NOT NULL DEFAULT '';
ALTER TABLE decoy_detections ADD COLUMN IF NOT EXISTS attack_signatures TEXT NOT NULL DEFAULT '[]';
ALTER TABLE decoy_detections ADD COLUMN IF NOT EXISTS request_body_size INTEGER NOT NULL DEFAULT 0;
ALTER TABLE decoy_detections ADD COLUMN IF NOT EXISTS content_type TEXT NOT NULL DEFAULT '';
ALTER TABLE decoy_detections ADD COLUMN IF NOT EXISTS has_auth_header INTEGER NOT NULL DEFAULT 0;
ALTER TABLE decoy_detections ADD COLUMN IF NOT EXISTS attack_signature_score INTEGER NOT NULL DEFAULT 0;
ALTER TABLE decoy_detections ADD COLUMN IF NOT EXISTS unified_score INTEGER NOT NULL DEFAULT 0;
ALTER TABLE decoy_detections ADD COLUMN IF NOT EXISTS threat_category TEXT NOT NULL DEFAULT '';
ALTER TABLE decoy_detections ADD COLUMN IF NOT EXISTS mitre TEXT NOT NULL DEFAULT '';
ALTER TABLE decoy_detections ADD COLUMN IF NOT EXISTS metadata TEXT NOT NULL DEFAULT '';

ALTER TABLE api_keys ADD COLUMN IF NOT EXISTS last_used_at TEXT NOT NULL DEFAULT '';

CREATE INDEX IF NOT EXISTS idx_decoy_detections_property
  ON decoy_detections(property_id, id);

CREATE INDEX IF NOT EXISTS idx_decoy_detections_source
  ON decoy_detections(source, id);
