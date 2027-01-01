CREATE TABLE IF NOT EXISTS roles (
  name TEXT PRIMARY KEY ,
  label TEXT NOT NULL,
  description TEXT NOT NULL DEFAULT '',
  is_system INTEGER NOT NULL DEFAULT 0,
  created_at TEXT NOT NULL,
  updated_at TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS role_permissions (
  role TEXT NOT NULL ,
  permission TEXT NOT NULL,
  PRIMARY KEY (role, permission)
);

INSERT INTO roles(name, label, description, is_system, created_at, updated_at) VALUES
  ('admin', 'Administrator', 'Full access to every admin page and action.', 1,
   CURRENT_TIMESTAMP, CURRENT_TIMESTAMP),
  ('moderator', 'Moderator', 'Reviews reports, detections, and moderation actions. Cannot change settings, roles, or users.', 1,
   CURRENT_TIMESTAMP, CURRENT_TIMESTAMP),
  ('user', 'Player', 'Standard account with no admin access.', 1,
   CURRENT_TIMESTAMP, CURRENT_TIMESTAMP),
  ('shop', 'Klyro Shop', 'System account that owns marketplace items.', 1,
   CURRENT_TIMESTAMP, CURRENT_TIMESTAMP);

INSERT INTO role_permissions(role, permission) VALUES
  ('moderator', 'decoys.view'),
  ('moderator', 'verified_agents.view'),
  ('moderator', 'edge.view'),
  ('moderator', 'bot.view'),
  ('moderator', 'ai.view'),
  ('moderator', 'captcha.view'),
  ('moderator', 'enforcement.view'),
  ('moderator', 'actors.view'),
  ('moderator', 'moderation.view'),
  ('moderator', 'moderation.manage'),
  ('moderator', 'reports.view'),
  ('moderator', 'reports.manage'),
  ('moderator', 'crash_reports.view');
