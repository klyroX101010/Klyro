ALTER TABLE edge_requests ADD COLUMN IF NOT EXISTS ai_scraper_name TEXT NOT NULL DEFAULT '';
ALTER TABLE edge_requests ADD COLUMN IF NOT EXISTS ai_scraper_operator TEXT NOT NULL DEFAULT '';
ALTER TABLE edge_requests ADD COLUMN IF NOT EXISTS ai_scraper_category TEXT NOT NULL DEFAULT '';
ALTER TABLE edge_requests ADD COLUMN IF NOT EXISTS ai_scraper_score INTEGER NOT NULL DEFAULT 0;
ALTER TABLE edge_requests ADD COLUMN IF NOT EXISTS ai_scraper_confidence REAL NOT NULL DEFAULT 0;
ALTER TABLE edge_requests ADD COLUMN IF NOT EXISTS referrer_origin TEXT NOT NULL DEFAULT '';
ALTER TABLE edge_requests ADD COLUMN IF NOT EXISTS landing_path TEXT NOT NULL DEFAULT '';
ALTER TABLE edge_requests ADD COLUMN IF NOT EXISTS llm_platform TEXT NOT NULL DEFAULT '';
ALTER TABLE edge_requests ADD COLUMN IF NOT EXISTS llm_category TEXT NOT NULL DEFAULT '';
ALTER TABLE edge_requests ADD COLUMN IF NOT EXISTS llm_referral_signal TEXT NOT NULL DEFAULT '';

ALTER TABLE bot_detections ADD COLUMN IF NOT EXISTS source TEXT NOT NULL DEFAULT 'bot_scanner';
ALTER TABLE bot_detections ADD COLUMN IF NOT EXISTS agent TEXT NOT NULL DEFAULT '';
ALTER TABLE bot_detections ADD COLUMN IF NOT EXISTS automation TEXT NOT NULL DEFAULT '';
ALTER TABLE bot_detections ADD COLUMN IF NOT EXISTS automation_reason TEXT NOT NULL DEFAULT '';
ALTER TABLE bot_detections ADD COLUMN IF NOT EXISTS flags_score INTEGER NOT NULL DEFAULT 0;
ALTER TABLE bot_detections ADD COLUMN IF NOT EXISTS form_score INTEGER NOT NULL DEFAULT 0;
ALTER TABLE bot_detections ADD COLUMN IF NOT EXISTS ai_scraper_name TEXT NOT NULL DEFAULT '';
ALTER TABLE bot_detections ADD COLUMN IF NOT EXISTS ai_scraper_operator TEXT NOT NULL DEFAULT '';
ALTER TABLE bot_detections ADD COLUMN IF NOT EXISTS ai_scraper_category TEXT NOT NULL DEFAULT '';
ALTER TABLE bot_detections ADD COLUMN IF NOT EXISTS ai_scraper_score INTEGER NOT NULL DEFAULT 0;
ALTER TABLE bot_detections ADD COLUMN IF NOT EXISTS ai_scraper_confidence REAL NOT NULL DEFAULT 0;
ALTER TABLE bot_detections ADD COLUMN IF NOT EXISTS is_llm_referral INTEGER NOT NULL DEFAULT 0;
ALTER TABLE bot_detections ADD COLUMN IF NOT EXISTS llm_platform TEXT NOT NULL DEFAULT '';
ALTER TABLE bot_detections ADD COLUMN IF NOT EXISTS llm_category TEXT NOT NULL DEFAULT '';
ALTER TABLE bot_detections ADD COLUMN IF NOT EXISTS llm_referral_signal TEXT NOT NULL DEFAULT '';
ALTER TABLE bot_detections ADD COLUMN IF NOT EXISTS referrer_origin TEXT NOT NULL DEFAULT '';
ALTER TABLE bot_detections ADD COLUMN IF NOT EXISTS landing_path TEXT NOT NULL DEFAULT '';
ALTER TABLE bot_detections ADD COLUMN IF NOT EXISTS threat_level TEXT NOT NULL DEFAULT '';

ALTER TABLE bot_heartbeats ADD COLUMN IF NOT EXISTS ai_category TEXT NOT NULL DEFAULT '';
ALTER TABLE bot_heartbeats ADD COLUMN IF NOT EXISTS referral_signal TEXT NOT NULL DEFAULT '';
ALTER TABLE bot_heartbeats ADD COLUMN IF NOT EXISTS landing_page TEXT NOT NULL DEFAULT '';
ALTER TABLE bot_heartbeats ADD COLUMN IF NOT EXISTS likely_platform TEXT NOT NULL DEFAULT '';

CREATE INDEX IF NOT EXISTS idx_edge_requests_ai_scraper
  ON edge_requests(ai_scraper_name, created_at);
CREATE INDEX IF NOT EXISTS idx_bot_heartbeats_platform
  ON bot_heartbeats(ai_platform, created_at);
CREATE INDEX IF NOT EXISTS idx_bot_detections_agent
  ON bot_detections(agent, updated_at);
