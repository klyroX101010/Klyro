# Klyro roadmap: from current client to a full Roblox-style platform

This is the full roadmap document for Klyro. It lists the work between
today's client and backend and a full Roblox-style platform. A full clone is
a multi-year effort for a team. The phases are in order: each phase makes
the next one possible.

What this document contains:
- **How to read this document:** terms and rules.
- **Current state (baseline):** what exists today and the main gap in each
  area.
- **Progress:** what is already built, the phase percent, and the files that
  map to each phase.
- **Milestones:** all 28 milestones, M0 to M27, with rough times.
- **Phase index:** all 28 phases in one table.
- **Phases 1 to 28:** each with a goal, why it matters, dependencies, progress
  today, work items, done checks, and risks.
- **Planning and tracking:** owners, rules to keep current features working,
  success numbers, cost groups, dependencies, and what to cut.
- **Suggested first 90 days, team shape, success measures, open decisions,
  and glossary.**

How to use it: read the milestones table first. Then read the phase that
matches your next task. Mark a work item done only when the phase "done when"
list is true.

## How to read this document

- **Client** means the Klyro desktop app. **Backend** means the Klyro server.
- **Place** means a game or world that a creator builds. **Experience** means a
  place that players can visit.
- **Studio** means the Klyro Studio editor.
- A **tick** is one step of the game simulation on the server. At 60 ticks per
  second, the server advances the game 60 times each second.
- **Authoritative** means the server decides what is true. Clients ask the
  server for a change; clients do not declare their own state.
- **UGC** means user-generated content: items that players and creators make.
- Each work item is one deliverable. Mark items as done only when the "done
  when" list for its phase is true.
- Each phase ends with a **Stretch ideas and future work** list. These ideas
  are optional. They are not part of the phase's done checks. Move them to a
  later phase, split them out, or drop them.

## Current state (baseline)

Klyro has these parts today:

| Area | What exists | Main gap |
|---|---|---|
| Backend | C++20 REST API, native Linux installer, SQLite/PostgreSQL storage, Railway site | One API process per installed service; no production load-capacity evidence |
| Desktop client | Windows OpenGL client, third-person and first-person camera with scroll-wheel zoom, UI pages, Studio, play test, branded startup splash, genre-aware Discover artwork | Windows only, no physics engine, no rigged avatar animation |
| Multiplayer | Shared rooms over Server-Sent Events (the server pushes updates), sync endpoint, proximity chat | Clients send their own positions; the server only rejects some moves |
| Scripting | KlyroScript: small, bounded, non-Turing-complete command set | No functions with return values, no client scripts, no data stores |
| Studio | Parts, spawns, hazards, multi-select, grid snap, materials, textures, prefabs, undo/redo, local and cloud projects, terrain, glTF/ASCII FBX mesh import, solid modeling, animation editor, GUI editor, Team Create, version history, plugins and shared asset library | No skeletal rig or binary FBX, polling collaboration, capped version history |
| Social | Accounts, friends, groups, messages, avatars (color) | No avatars with rigs and items, no voice, no trading |
| Economy | Coins, play rewards, marketplace catalog, game passes (speed, jump) | No real money, no payouts, no UGC marketplace |
| Safety | Reports, moderation, sanctions, bans, Klyro Captcha, bot detection, edge sensor, WAF | No age checks, no chat filter, no appeal flow at scale |
| Admin | Web console at `/admin`, roles and permissions | No creator analytics, no support tools |
| Quality | 7 client C++ unit tests, Python smoke tests, server load-test tooling | No launch-scale load evidence, no staging environment |

## Progress

Last updated: 2027-01-02, branch `fix/client-first-person-heads-and-quit-button`.

Percent numbers are rough estimates of the work items in this file. Update this
section when a milestone or phase item is done.

Status key: **Done** = works today in the repo. **Partly** = some code or
feature exists, but a phase item is still open. **Not started** = no code.

### Milestones reached

None yet. M0 is the current target.

### Phase progress

| Phase | Status | Rough % | What is done now | What is next |
|---|---|---|---|---|
| 1. Core solid | Partly | ~75% | C++ REST backend (`server/src/ApiServer.*`), SQLite/PostgreSQL storage (`Database.*`), native Linux installer and systemd service, Railway site, API docs in `README.md` | Complete service separation, two-way transport, production multi-instance validation, staging capacity target |
| 2. Server-authoritative game servers | Partly | ~10% | Room join and leave, position sync endpoint, server checks on some moves (`GameLogic.*`), ray cast (`Raycast.h`), proximity chat, UltimateAntiCheat integration, crash log | Server tick loop, server-owned movement and physics, prediction and correction, room scheduler |
| 3. Real scripting language | Partly | ~10% | KlyroScript command set with limits (`KlyroScript.*`), unit tests (`client/tests/klyro_script_test.cpp`), script docs in `README.md` | Full Lua-style language, sandbox, server and client scripts, data stores, debugger |
| 4. Studio depth | Partly | ~75% | Parts, spawns, hazards, multi-select, grid snap, materials, textures, prefabs, undo/redo (`StudioEditor.h`, `StudioHistory.*`), local and cloud projects (`StudioProject.*`), play test, terrain and PGM height maps, glTF/ASCII FBX mesh import, solid modeling, animation editor, GUI editor, Team Create, version history, plugins and shared asset library (`StudioFeatures.*`, `StudioGeometry.*`, `StudioPlugin.*`), Studio docs in `README.md` | Skeletal rig and binary FBX, live collaboration delivery, unlimited version history, independent fake-player runtimes |
| 5. Platforms | Partly | ~5% | Windows desktop client with OpenGL, third-person and first-person camera with scroll-wheel zoom (`Camera.*`, `Player.*`, `Character.*`), UI pages, branded startup splash and genre-aware Discover artwork (`client/src/Core/main.cpp`), welcome intro (`WelcomeAnimation.h`), settings, auth session store | Web player, macOS, Linux, phone apps, controller and touch input, voice chat |
| 6. Economy and real money | Partly | ~10% | Coins, play rewards, marketplace catalog and UI (`MarketPlace.h`), game passes (speed, jump), avatar color | Ledger, paid currency, real checkout, payouts, UGC marketplace, fraud tools |
| 7. Discovery and growth | Not started | ~0% | No recommendation, search, or creator analytics. The admin console exists but is not a creator dashboard | Recommendation, search, creator analytics, dashboard, ads, localization |
| 8. Trust, safety, compliance | Partly | ~30% | Reports, moderation, sanctions, bans, Klyro Captcha (`Captcha*`), bot detection (`AgentIdentity.*`), AI detections (`AiDetections.*`), edge sensor (`EdgeSensor.*`), decoys (`Decoys.*`), response actions and WAF (`ResponseActions.*`), admin console, docs in `docs/` | Age checks, chat filter for young players, appeals, two-factor sign-in, data export and delete, independent audit, legal review |
| 9. Reliability and release | Partly | ~10% | 7 client unit tests (`client/tests/`: settings, combat, KlyroScript, Studio features, geometry, history, plugins), smoke test scripts, crash log, native server release workflow | Staging, load tests, client and server integration tests, service targets, staged rollouts |
| 10. Rendering, avatars, audio | Partly | ~15% | Shaders (`Shader.*`), textures (`Texture.*`), materials (`Material.*`), configurable 1024/2048/4096/8192 shadow maps (`ShadowMap.*`), sky (`Sky.*`), models and meshes (`Model.*`, `Mesh.*`), HUD and UI kit (`Hud.h`, `UiKit.h`), procedural avatar poses (`Character.*`) and first-person head fade for the local player only | Physically based rendering, rigged avatars, clothing, 3D sound, animation, post effects, platform tuning |
| 11. Remaining product areas | Partly | ~5% | API keys with scopes (`docs/api-keys.md`), roles and permissions (`Roles.*`), admin console, client settings (`ClientSettings.*`), crash log | Accessibility, membership, multi-place games, global data, creator APIs, events, notifications, parental controls, copyright, support, cost plan |
| 12. Data, analytics, experimentation | Not started | ~0% | No event pipeline, warehouse, dashboards, or A/B tests | Event schema, warehouse load, first dashboards, privacy rules |
| 13. Community, docs, education | Partly | ~10% | `README.md` API and Studio docs, `docs/` pages, `CONTRIBUTING.md`, `SECURITY.md`, `CODE_OF_CONDUCT.md`, `ROADMAP.md`, PR template | Docs site, templates, community hub, academy, status page |
| 14. AI tools with guardrails | Not started | ~0% | No creator AI tools. Bot and scraper detection in Phase 8 is not a creator tool | Creator assistant, labeled asset tools, AI triage, guardrails |
| 15. Security operations, certifications | Partly | ~20% | Klyro Captcha, WAF, response actions, edge sensor, bot detection, AI detections, `SECURITY.md`, UltimateAntiCheat integration, crash log | Incident plan and drill, SIEM, pen tests, bug bounty, SOC 2 |
| 16. Regions, currency, local rules | Not started | ~0% | One region, English only, one in-game currency (coins) | Region servers, local currency, per-country legal review, localization pipeline |
| 17. Marketing, distribution, partnerships | Partly | ~10% | Website landing page (`server/web/`), GitHub repo, README, contributing guide | Store listings, referrals, creator outreach, press kit, license records |
| 18. Live operations, launch readiness | Not started | ~0% | No launch plan, event calendar, or spike test | Launch checklist, release calendar, capacity plan, spike test |
| 19. Identity, profiles, social graph | Partly | ~25% | Accounts, sign-in, profiles, friends, groups, messages (`ApiServer.*`, `server/web/`), admin roles | Privacy controls, display names, verified badges, player block and mute on every surface, group payouts, social graph API |
| 20. First-party content, editorial | Not started | ~0% | No Klyro-made games or editorial calendar | Internal studio, showcase places, event content, curation log |
| 21. Console and VR platforms | Not started | ~0% | Windows desktop only | Shared core port, console certification, VR comfort mode, platform agreements |
| 22. Cloud streaming | Not started | ~0% | No remote rendering or streaming servers | Streaming protocol, GPU servers, session queue, cost meter |
| 23. Company operations, finance | Not tracked | ~0% | No company records in the repo | Legal documents, budgets, hiring plan, insurance, trademarks, vendor contracts |
| 24. User research, discovery | Not started | ~0% | No formal playtest or survey program | Playtests, surveys, usability tests, research repository, experiment review |
| 25. Education and schools | Not started | ~0% | No school mode or teacher tools | School-safe accounts, teacher dashboard, consent flow, curriculum |
| 26. Original audio, art studio | Not started | ~0% | `client/assets/` has shaders, a font, and legal texts; no audio or art library | Commissioned music and sound library, art and model library, contributor payouts, rights database |
| 27. Hardware, merchandise, brand | Not started | ~0% | No store or brand products | Brand store plan, licensing rules, fulfillment partner, brand kit |
| 28. Developer ecosystem, SDKs | Partly | ~5% | REST API, API keys with scopes (`docs/api-keys.md`), API docs in `README.md` | JavaScript and Python SDKs, CLI, CI actions, plugin marketplace, open-source examples |

### Already built, mapped to the plan

Use this table when you pick up a phase item. These files are the starting
point.

| Existing feature | Files | Feeds phase |
|---|---|---|
| REST API, routes, auth | `server/src/ApiServer.*`, `server/src/main.cpp` | 1, 6, 7 |
| Storage and migrations | `server/src/Database.*` | 1, 3, 6 |
| Room checks and game rules | `server/src/GameLogic.*` | 2 |
| Anti-cheat and client safety | `client/ThirdParty/UltimateAntiCheat/`, `client/src/Core/UltimateAntiCheatRuntime.*`, `DebugGuard.*` | 2, 8 |
| Captcha and bot checks | `server/src/Captcha*`, `AgentIdentity.*`, `AiDetections.*` | 8 |
| Edge, decoy, and WAF actions | `server/src/EdgeSensor.*`, `Decoys.*`, `ResponseActions.*` | 8 |
| Admin console and roles | `server/web/`, `server/src/Roles.*` | 7, 8, 9, 11 |
| Studio editor and projects | `client/src/Studio/StudioEditor.h`, `StudioProject.*`, `StudioHistory.*` | 4 |
| KlyroScript | `client/src/Studio/KlyroScript.*` | 3 |
| Client rendering | `client/src/Rendering/`, `client/assets/Shaders/` | 5, 10 |
| Client UI and startup experience | `client/src/Core/main.cpp`, `client/src/UI/` | 5, 11 |
| Client networking | `client/src/Net/` | 2, 5 |
| Client tests | `client/tests/` | 9 |

### What "done" looks like for the progress section

- Every work item has a status: `[ ]` not started, `[~]` partly, or `[x]`
  done, with a short note and a link to the issue.
- The phase table percent comes from those item counts.
- The "Last updated" date and branch change with each update.

## Milestones

Estimates assume a small team (6-10 engineers plus design, art, and operations)
working full time. Treat them as planning ranges. Review them at the end of
each phase.

| Milestone | Phase | Outcome | Rough time |
|---|---|---|---|
| M0 | 1 | Backend can scale past one server; staging and monitoring exist | 3-4 months |
| M1 | 2 | Server-authoritative rooms; one playable experience with trusted movement | 4-6 months |
| M2 | 3 | Full Lua-style scripting with server scripts, client scripts, data stores | 4-6 months |
| M3 | 4 | Studio that creators can build real games in | 6-9 months |
| M4 | 5 | Web, mobile, and other platforms with one account | 6-9 months |
| M5 | 6 | Real money, creator payouts, paid items with receipt checks | 4-6 months |
| M6 | 7 | Discovery, analytics, and creator growth tools | 4-6 months |
| M7 | 8 | Safety and compliance that can pass a public launch review | 6-9 months |
| M8 | 9 | Reliability, testing, and release process at target scale | Runs from M1; complete before public launch |
| M9 | 10 | Rendering, avatars, audio, and performance for a modern look | Runs in parallel from M2 |
| M10 | 11 | Remaining product areas: accessibility, membership, multi-place games, global data, creator APIs, events, notifications, parental controls, copyright, support, and cost plan | 5-7 months (starts at M3) |
| M11 | 12 | Data and analytics platform with an experiment system | 3-5 months (starts at M2) |
| M12 | 13 | Docs site, templates, and a creator community hub | 3-5 months (starts at M3) |
| M13 | 14 | AI tools for creators and safety, with guardrails | 4-6 months (starts at M4) |
| M14 | 15 | Security operations and compliance certifications | 4-6 months (starts at M1) |
| M15 | 16 | Region servers, local currency, and local rules | 4-6 months (starts at M5) |
| M16 | 17 | Website, store listings, referrals, licenses, and partnerships | 3-5 months (starts at M6) |
| M17 | 18 | Live operations and launch readiness | 2-3 months (finishes before public launch) |
| M18 | 19 | Identity, profiles, and social graph | 3-5 months (starts at M2) |
| M19 | 20 | First-party content and editorial | 4-6 months (starts at M3) |
| M20 | 21 | Console and VR platforms | 6-9 months (starts at M4) |
| M21 | 22 | Cloud streaming | 6-9 months (starts at M5) |
| M22 | 23 | Company operations and finance | Ongoing from the start |
| M23 | 24 | User research and product discovery | Ongoing from M1 |
| M24 | 25 | Education and schools program | 4-6 months (starts at M4) |
| M25 | 26 | Original audio, art, and asset studio | 3-5 months (starts at M3) |
| M26 | 27 | Hardware, merchandise, and brand products | 6-9 months (after M16) |
| M27 | 28 | Developer ecosystem, SDKs, and open tools | 3-5 months (starts at M3) |

Phases 1-11 are the core build, in order. Phases 12-28 are support phases.
They run beside the core phases where the table says so.

First public creator beta: after M3, M7, and the launch-marked items in M10.
Full public launch: after M5, M7, M8, M10, M14, M15, and M17.

## Phase index (all 28 phases)

This is the full phase list. The 11 core phases build the platform. The 17
support phases make it trusted, known, safe, and ready to run.

| # | Phase | One-line goal | Core or support |
|---|---|---|---|
| 1 | Make the core solid | Scale past one server and keep state safe | Core |
| 2 | Server-authoritative game servers | The server runs the game; cheating is hard | Core |
| 3 | A real scripting language | Creators write real games, not small command lists | Core |
| 4 | Studio depth | Build a full 3D game in Studio without outside tools | Core |
| 5 | Web, mobile, and other platforms | Join from any common device with one account | Core |
| 6 | Economy and real money | Players pay, creators earn, fraud is contained | Core |
| 7 | Discovery and creator growth | Players find good games; creators see results | Core |
| 8 | Trust, safety, and compliance | Public user content is safe and lawful | Core |
| 9 | Reliability, testing, and release | Changes ship safely and the service stays up | Core |
| 10 | Rendering, avatars, audio, and performance | Modern look and feel on weak hardware too | Core |
| 11 | Remaining product areas | Accessibility, membership, multi-place, global data, events, support, cost | Core |
| 12 | Data, analytics, and experimentation | Trusted numbers for decisions and A/B tests | Support |
| 13 | Community, docs, and developer education | Creators learn and get help without staff | Support |
| 14 | AI tools with guardrails | Useful AI for creators and moderators, safely | Support |
| 15 | Security operations and compliance certifications | Handle incidents and prove trust with audits | Support |
| 16 | Regions, currency, and local compliance | Serve each country by its laws, money, and latency | Support |
| 17 | Marketing, distribution, and partnerships | Players and creators can find Klyro | Support |
| 18 | Live operations and launch readiness | Launch, events, and spikes run on a plan | Support |
| 19 | Identity, profiles, and social graph | Trusted identity and safe social ties | Support |
| 20 | First-party content and editorial | Klyro seeds the platform with quality games and events | Support |
| 21 | Console and VR platforms | Klyro runs on consoles and VR headsets | Support |
| 22 | Cloud streaming | Heavy games run on cheap devices through remote servers | Support |
| 23 | Company operations and finance | Legal, finance, and people processes for a real company | Support |
| 24 | User research and product discovery | Build what players and creators need, from evidence | Support |
| 25 | Education and schools program | Schools can use Studio safely in class | Support |
| 26 | Original audio, art, and asset studio | Licensed audio and art that creators use freely | Support |
| 27 | Hardware, merchandise, and brand products | Brand products when the community asks for them | Support |
| 28 | Developer ecosystem, SDKs, and open tools | Outside developers build on Klyro easily | Support |

---

## Phase 1: Make the core solid

**Goal:** The backend can run on more than one machine and survive a restart.

**Why it matters:** One SQLite file and one process cap every other phase.
Server-authoritative rooms, payouts, and analytics all need many writers and
many servers. Do this first.

**Depends on:** Nothing. This is the first phase.

**Progress today:** Implemented as infrastructure in-repo, about 75%. PostgreSQL
and Redis adapters, migration tooling, native Linux release packaging and
systemd installation, signed asset links, backup/restore scripts, readiness,
metrics, and load-test tooling exist. Actual scale evidence and production
cutover remain environment-dependent. SSE remains the runtime fallback;
WebSocket support and UDP transport are not implemented. The repository does
not ship a load balancer or database/Redis/object-storage services.

### Work items
- Move storage from SQLite to a database server that handles many writers
  (for example PostgreSQL). Write migrations with a rollback path.
  **Status: implemented (85%)** - libpq pool, PostgreSQL migration set, SQLite
  export/import, row-count verification, and rollback instructions are present.
- Split the backend into services with clear owners: accounts, games, assets,
  chat, real-time, economy, admin. Keep one public API gateway in front.
  **Status: in progress (60%)** - domain modules and the existing gateway are
  separated by route ownership in the backend, with the one-process package kept
  for compatibility until independent process deployment is exercised.
- Replace Server-Sent Events for live room updates with a two-way transport:
  WebSocket over TCP first, then UDP for position on noisy networks.
  **Status: in progress (30%)** - SSE compatibility is retained, transport
  discovery and feature flags are exposed, but cpp-httplib 0.18.7 has no server
  WebSocket API and UDP remains disabled.
- Move uploaded assets to object storage behind a CDN (a content delivery
  network). The backend issues signed upload and download links.
  **Status: implemented (75%)** - local/S3 provider paths, signed links, CDN
  configuration, migration tooling, and migration documentation are present;
  production bucket/CDN wiring requires credentials.
- Run more than one backend instance behind a load balancer. Store sessions in
  shared storage, not in process memory.
  **Status: in progress (65%)** - shared PostgreSQL state, Redis room state,
  instance IDs, readiness, and metrics are implemented; the repository does
  not include a load balancer, and shared-service behavior still needs staging
  validation.
- Use a shared queue (for example Redis or a message queue) for room events so
  any instance can serve any room.
  **Status: implemented (75%)** - Redis room versions and publish operations
  are integrated with a local fallback.
- Add staging and production environments, automated deploys, database
  backups with restore tests, and log and metric collection.
  **Status: in progress (70%)** - native release packaging, systemd install and
  rollback, dry-run validation, PostgreSQL backup/restore scripts, metrics, and
  readiness checks exist; staging deployment and centralized log collection
  remain external work.
- Write the first load test: many rooms, many players per room, messages per
  second.
  **Status: implemented (60%)** - the runner targets 100 rooms, 50 players,
  and 1,000 requests/second per node. A local 1,000-RPS run reached 354 RPS
  with zero HTTP failures in 15 seconds, below the acceptance threshold.
  Production staging evidence remains required.

### Done when
- A second backend instance can start and serve traffic with no lost state.
- A restore from backup is tested and timed.
- The load test shows the target number of players per room and rooms per node.
- No request path needs the local disk.

### Risks
- Data migration bugs. Mitigate with a dual-write period and row counts.
- Hidden single-process assumptions in the C++ backend. Find them with a code
  audit before the split.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- Automatic database failover with a second copy in another zone.
- A cache for hot reads (profiles, catalogs) with clear expiry rules.
- Read-only copies of the database for reports and analytics queries.
- A traffic replay tool to test a release on recorded requests.
- A cost dashboard per service and per customer.
- Zero-downtime schema changes with an online migration tool.
- A chaos test that kills one instance at random in staging every week.
- Encryption at rest and in transit, with key rotation.
- Rate limits per account and per IP, shared across instances.
- Session tokens that an admin can revoke from the admin console.
- Database connection pooling to survive traffic spikes.
- A health page that shows each service and its dependencies.
- Automated scanning of dependencies and release artifacts.
- A dry-run check of configuration before a release starts.

---

## Phase 2: Server-authoritative game servers

**Goal:** The server runs the game. Clients send input. Cheating becomes hard.

**Why it matters:** Roblox games are fair because the server owns physics and
health. Today the client reports its own position. A modified client can fly
or walk through walls unless the server checks every move. This phase makes
cheating need a server bug, not a client edit.

**Depends on:** Phase 1 (two-way transport, shared sessions, more than one
server).

**Progress today:** Partly, about 10%. Rooms, a sync endpoint, some move
checks, ray casts, and proximity chat exist. There is no server tick loop.

### Work items
- Build a game server loop that steps simulation at a fixed tick rate (start
  at 60 ticks per second). Keep the step independent of the render rate.
- Move player movement, collisions, gravity, and jump checks onto the server.
  Reuse the existing solid-part check code and extend it.
- Add a physics layer: character capsule, box and mesh colliders, ray casts,
  forces, and moving parts. Use a proven physics library; do not write one.
- Add client prediction for the local player: the client moves at once, then
  corrects when a server snapshot disagrees. Add interpolation for remote
  players.
- One game server process per room. Add a scheduler that starts servers on
  demand, moves rooms toward players by region, and stops idle servers.
- Add room capacity, reserved-server support, and a matchmaking queue.
- Send state snapshots at a fixed rate. Send only what changed. Compress
  positions.
- Change anti-cheat to trust server state. Keep client reports as hints only.
- Add a per-room replay log of inputs for debugging and reports.

### Done when
- One full experience (a Studio place) runs with server-owned movement.
- A modified client that flies or walks through walls is corrected on the
  server without a report.
- A room server crash restores the room from the last snapshot.
- Round-trip input latency and correction rate are measured in the load test.

### Risks
- Physics feel. Plan time for prediction tuning and input buffering.
- Scheduler complexity. Keep the first version manual (one server per room)
  before adding autoscaling.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- Lag compensation for fast actions (hit checks use server time).
- Server-side replays of a full room session for reports and highlight clips.
- Move a live room to another server without a disconnect.
- Region hints in the room list.
- Physics level of detail (simplify far-away parts) for big rooms.
- Rollback netcode for fighting or racing games as an optional mode.
- A server-side profiler per place so creators see slow scripts.
- Interest management: send only nearby players and parts.
- Anti-speed and anti-teleport checks with review logs.
- Server-owned random numbers and loot rolls.
- A trust score for clients that flags repeat corrections.
- Portals that move a player from one room to another.
- Tick rate presets by game genre, 60 by default.
- Per-place metrics: tick time, player count, and bandwidth.

---

## Phase 3: A real scripting language

**Goal:** Creators can write real games, not just small command lists.

**Why it matters:** A platform lives on what creators build. KlyroScript is
safe and small, but it cannot run a real game loop or save progress. A full
Lua-like language with server and client scripts turns places into games.

**Depends on:** Phase 2 (the game server loop runs server scripts).

**Progress today:** Partly, about 10%. KlyroScript has a bounded command set
and unit tests. There is no full language, sandbox, or data store.

### Work items
- Choose a full Lua-like language (Luau or Lua 5.4) and embed it in the client
  and the game server. Keep the existing KlyroScript limits as a guide.
- Add a sandbox: memory cap, instruction budget per tick, output cap, no file
  or network access.
- Support server scripts and client scripts in one project. Define a safe
  message channel between them.
- Build a script API: parts, models, sounds, lights, camera, UI, services,
  events, timers, teams, and HTTP requests to allowlisted hosts.
- Add data stores for saved player progress and game-wide data. Add limits,
  versioning, and conflict rules.
- Add a debugger: breakpoints, step, watch, call stack, and error traces.
- Add a script editor in Studio with syntax highlighting and autocomplete.
- Keep KlyroScript projects loading by translating old commands.

### Done when
- A place can run a server script that scores points in a data store and a
  client script that shows the score on screen.
- A runaway script is stopped by the budget with a clear error, and the room
  keeps running.
- The script API reference is published in `docs/`.

### Risks
- Sandbox escapes. Get an external security review before public creator use.
- Language choice lock-in. Keep the API layer separate from the interpreter.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- Type checking and a linter for creator scripts.
- Hot reload of scripts in a running test session.
- A script unit test runner for creators.
- A package manager for shared script libraries.
- Task scheduling helpers for timers and repeating work.
- A visual block-based script mode for young creators that builds the same code.
- A script library in Studio with ratings and a safety review.
- A logging API for creators with a search view.
- A "safe mode" that turns off all scripts in a place with one click.
- Script error reports grouped in Studio and on the creator page.
- A time limit per script call to protect the frame rate.
- A profiler per function.
- Script sharing with permissions inside groups.
- Export and import of a script project as one package.

---

## Phase 4: Studio depth

**Goal:** A creator can build a real 3D game in Studio without outside tools.

**Why it matters:** A good editor is the product. Creators stay when building
is fast and fun. Today Studio builds blocky places with parts, textures, and
prefabs. Terrain, meshes, animation, GUI tools, and team editing come next.

**Depends on:** Phase 3 (the script API, for the GUI editor and play test).

**Progress now:** About 75%. Studio now includes the terrain, geometry,
animation, GUI, collaboration, versioning, plugins, asset-library, local
play-test, and profiling workflows below. Important limits remain: FBX import
supports ASCII FBX only; animation targets named parts rather than a rig
standard; GUI images use built-in patterns; collaboration updates are polled
and dirty local scenes need an explicit reload; version history retains the
latest 50 revisions; fake players share one runtime; and performance totals
are estimates that exclude imported-mesh totals.

### Work items
- Terrain: sculpt, paint, water, and PGM height maps on a bounded terrain grid.
- Mesh import: bounded, compressed embedded-buffer glTF/GLB and ASCII FBX;
  external glTF buffers and binary FBX are not supported.
- Solid modeling: union, subtract, and intersect simple shapes on a bounded
  voxel grid; rotated operands are not supported.
- Animation editor: keyframes and looping for named scene parts. A skeletal
  rig or interoperable animation standard is not implemented.
- GUI editor: frames, text, buttons, built-in-pattern images, normalized
  layout, and script callbacks; arbitrary image imports are not supported.
- Team Create: collaborators, part locks, presence/cursors, optimistic saves,
  conflict handling, and polling-based updates; unsaved scenes require reload.
- Version history: cloud restore is supported; retention is capped at the
  latest 50 revisions rather than unlimited history.
- Plugins and shared asset library: capability approvals and project assets
  are supported; one-click Studio transfer does not use the S3 signed-URL
  provider.
- Local play test: up to four fake players; they share the preview runtime and
  do not have isolated script/gameplay state.
- Performance tools: script timing and scene statistics are shown; counts are
  estimates and imported mesh totals are not included.

### Done when
- A creator builds and publishes a two-player game with terrain, a mesh, an
  animated object, a GUI, and a script, without leaving Studio.
- Two people edit the same place at the same time and see each other's edits.
- Any past version can be restored in under a minute.

**Acceptance status:** The authoring and restore workflows are implemented, but
the strict completion checks are not yet fully met or verified: the rig,
independent fake-player runtimes, unrestricted version retention, and live
collaboration update delivery remain limited as described above.

### Risks
- Real-time collaborative editing is hard. Start with part-level locking.
- File formats. Publish and version the project format early.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- A prefab and asset marketplace with free and paid items.
- Comments and notes on parts for team review.
- Measuring and alignment tools, plus a shortcut editor.
- Dark and light editor themes.
- Version history and restore for each asset.
- Terrain brushes for roads, rivers, and biomes.
- Live preview on a phone by QR code.
- Voice or text notes inside a place for collaborators.
- Undo history that survives a crash.
- Selection tools: box, lasso, and by type or material.
- Bulk edit of part properties.
- Tooltips and a beginner tutorial mode.
- A place check that finds common mistakes before publish.
- Snap to surface and snap to grid with a toggle.
- Change log with compare and merge for team projects.

---

## Phase 5: Web, mobile, and other platforms

**Goal:** Players can join from any common device with one account.

**Why it matters:** Most players are on phones, and many are on the web.
A Windows-only client caps the audience. One shared core lets every platform
join the same rooms with the same account and progress.

**Depends on:** Phase 2 (stable network protocol), Phase 4 (stable asset
format).

**Progress today:** Partly, about 5%. A Windows OpenGL client exists with a
third-person camera that zoom-scrolls into first person, a branded splash
during startup, and deterministic, genre-aware vector artwork for Discover
game cards. There is no web, macOS, Linux, or phone build.

### Work items
- A web player on WebGL 2, then WebGPU where available. Share the asset format
  and game protocol with the desktop client.
- macOS and Linux desktop builds.
- iOS and Android apps with touch controls, a gamepad mode, and a mobile UI.
- A shared core library for game logic, assets, and networking across clients.
- Cloud saves and one session across devices.
- Input remapping and controller support on every platform.
- Voice chat with spatial audio (sound placed in 3D) and push-to-talk, with
  age rules and a mute list.

### Done when
- A player starts a game on desktop, leaves, and continues on a phone.
- A web build joins the same room as a desktop player and sees the same state.
- Each platform passes a smoke test in CI (continuous integration).

### Risks
- Mobile performance and memory. Set a device target list early.
- App store review rules for user content. Read them before building.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- Split-screen local play on console and PC.
- Offline editing of local Studio projects.
- Phone performance tiers with automatic quality.
- Handoff: start on phone, continue on PC with one tap.
- Home screen shortcuts and phone widgets.
- Screen reader and controller-only navigation on every build.
- A TV app that streams games through a phone or stick.
- A download manager with pause and resume in the client.
- A touch layout editor shared by Android and iOS builds.
- Quick join links that open the web player from any browser.
- Account linking across devices without a password.
- A small smart TV app to browse and launch the web player.
- Push notifications for invites and friend requests on phones.
- A phone web page to report a player or a game.
- Sign-in with passkeys.

---

## Phase 6: Economy and real money

**Goal:** Players can buy things with real money, and creators can earn.

**Why it matters:** Money turns creators into a business. Coins, passes, and
a catalog exist, but no one can earn real money yet. A paid currency, real
checkout, payouts, and fraud tools make the creator economy work.

**Depends on:** Phase 1 (ledger-ready storage), Phase 8 (identity checks).

**Progress today:** Partly, about 10%. Coins, play rewards, a catalog, and
game passes exist. There is no ledger, checkout, or payout.

### Work items
- A paid currency with a ledger. Every balance change is a ledger entry.
- Purchases for items, game passes, and in-experience items.
- Web checkout and mobile in-app purchase, with server-side receipt checks.
- Creator payouts with identity checks (KYC), tax forms, payout schedules,
  and a minimum threshold.
- A UGC marketplace: upload, review, list, price, and take down items.
- Fraud tools: velocity limits, duplicate purchase protection, refund flow,
  and chargeback handling.
- Price limits and trading rules to stop scams and money laundering.
- A test-mode currency for staging.

### Done when
- A purchase in a test store grants the item once and only once, even when
  the callback is repeated.
- A creator sees earnings, pending payouts, and fees in a dashboard.
- A refund removes the item and records a ledger reversal.

### Risks
- Payment compliance and tax. Get legal and finance review before launch.
- Abuse through payouts. Add review and limits from day one.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- Gift cards and redeem codes.
- Gifting items to friends.
- Limited items with a fixed supply and serial numbers.
- Item trading with trade holds and scam checks.
- A cart and bundles across the catalog.
- Creator teams with automatic revenue split between group members.
- Local payment methods per country.
- A self-service refund page for players.
- A ledger audit view for the finance team.
- Monthly creator earnings statements as a PDF.
- Tax forms for creators in each country.
- A game pass subscription that renews each month.
- Time-limited sales run by creators.
- A marketplace preview for items before upload.
- Price floors and caps per region to stop abuse.
- Fraud alerts when a payout looks unusual.

---

## Phase 7: Discovery and creator growth

**Goal:** Players find good games. Creators see how their games do.

**Why it matters:** A platform with no discovery is a folder of links. Players
need a home page, search, and recommendations. Creators need numbers to
improve their games. This phase builds both sides.

**Depends on:** Phase 1 (analytics pipeline), Phase 12 (analytics data).

**Progress today:** Not started, about 0%. No recommendation, search, or
creator dashboard exists.

### Work items
- A recommendation system for the home page and search. Start with simple
  ranking (visits, rating, retention), then test learning-to-rank.
- Search with filters, tags, genres, and language.
- Creator analytics: visits, unique players, play time, retention, revenue,
  crash rate, and script errors, with charts and exports.
- A creator dashboard page in the client and on the website.
- Creator rewards for engagement, with an anti-abuse review.
- Ads inside experiences, with age rules and clear labels.
- Localization for interface text and game text, with community translation
  tools.
- Featured and curated collections, with a moderation path.

### Done when
- A new game with good retention gets recommended traffic without manual
  featuring.
- A creator can see where players leave a game (a funnel view).
- The interface supports at least five languages.

### Risks
- Recommendation bias and manipulation. Add audit logs and review tools.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- "Because you played" and "friends are playing" rows.
- A "new and rising" list for new games.
- Personalized tags and genre filters by age and region.
- Collections by creators and players, with moderation.
- A calendar of creator-run events and promotions.
- A/B tested home page layouts.
- A creator onboarding checklist with tips based on game stats.
- Search by game code or creator name.
- A "continue playing" row based on recent visits.
- Age-appropriate content filters that parents can set.
- A hidden games list in settings.
- Tags suggested by creators or AI, with a review step.
- A discovery page for new creators.
- Email and push digests of new games in followed genres.
- A "most played this week" board.
- Creator update posts shown on game pages.

---

## Phase 8: Trust, safety, and compliance

**Goal:** The platform can host public user content and pass a launch review.

**Why it matters:** User content brings legal duties. Child safety, privacy,
and fast takedown are not optional. Klyro already has strong first-party
protections. This phase adds the rules, age checks, appeals, and audits a
public launch needs.

**Depends on:** Phase 1 (retention-safe logs) for the [launch] items.

**Progress today:** Partly, about 30%. Captcha, moderation, sanctions, bans,
WAF, bot detection, and the admin console exist. Age checks, appeals, and
two-factor sign-in do not.

### Work items
- Moderation at scale: automatic text and image checks, plus human review
  queues, with fast takedown for reported content.
- Age checks and child-safety rules (COPPA and similar laws). Strong chat
  filtering for young players and a strict default for unknown ages.
- Privacy rules (GDPR and similar): data export, deletion, retention limits,
  and a written privacy notice that lists every collected field, including
  the bot and edge data Klyro already stores.
- Account security: two-factor sign-in, session list and revoke, recovery
  codes, and alert emails for new devices.
- An appeal flow for bans and takedowns, with clear reasons and a review
  time limit.
- An abuse-report flow for players and creators, with status updates.
- Keep and extend the existing first-party protections: Klyro Captcha, bot
  detection, edge sensor, verified agents, decoys, WAF, and response actions.
- An independent security audit and a public bug bounty or contact path.
- Legal review of terms, creator agreement, and payout terms.

### Done when
- A reported item is hidden within the target time, with an audit record.
- A user can export and delete their data without support help.
- A ban appeal is answered within the promised time.
- The security audit findings are fixed or accepted in writing.

### Risks
- Safety incidents. Have an on-call moderation rota before public signups.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- Scam link scanning in profiles, group descriptions, and messages.
- Safety lessons shown to new players.
- Parent alerts for reports and spending.
- A safety center page with clear rules and reporting steps.
- Age estimation tools that do not need ID where the law allows.
- A regional trust and safety advisory board.
- A fast escalation path for viral or livestreamed bad content.
- A yearly transparency report with numbers.
- Real-time chat scanning with a warning to the player.
- A report button on every screen and every chat line.
- Bulk takedown tools for moderators for a list of items.
- A moderation log with reasons that the player can see.
- Content rating labels on every game.
- A pre-publish check that helps creators meet the rules.
- A safety bug bounty for reporting child-safety flaws.
- Regular process reviews with child-safety experts.

---

## Phase 9: Reliability, testing, and release

**Goal:** Changes ship safely and the service stays up.

This phase runs from M1 and must be complete before public launch.

**Why it matters:** A platform that loses a room or a payment loses trust.
Tests, alerts, rollbacks, and staged rollouts let the team ship every day
without fear.

**Depends on:** Phase 1 (staging, monitoring). Runs beside all phases.

**Progress today:** Partly, about 10%. 7 client unit tests, smoke tests,
crash log, and release workflow exist. No launch-scale load tests or rollback
drill.

### Work items
- A test pyramid: unit tests for game logic and script runtime, integration
  tests for API routes, and end-to-end tests for one play session.
- Room server tests with simulated clients and fake time.
- Client tests for physics, prediction, and UI state, plus a screenshot test
  for key screens (including the welcome intro).
- Load tests that match launch goals: concurrent players, rooms, chat rate.
- Service targets: uptime, tick time, join time, and API response time.
- Crash reporting for client and server, with symbols for readable traces.
- Staged rollouts, feature flags, and fast rollback for client and server.
- Runbooks, alerts, and an on-call process.
- Support tools in the admin console: account lookup, sanction history, and
  room inspection.

### Done when
- Every release runs the full test suite and a load smoke test.
- A rollback is tested for the client, the backend, and a room server.
- Alerts fire before players report a problem.

### Risks
- Flaky tests slow the team. Fix or remove a flaky test within a day.
- Alert noise. Tune alerts so each one needs a person to act.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- Canary releases with automatic rollback on a high error rate.
- Game-day drills each quarter for room server failures.
- Synthetic players that join rooms in production every minute.
- Per-place error budgets shown in the creator dashboard.
- A beta channel for creators and volunteers.
- One command to start backend, client, and a test room for local work.
- A test data factory for accounts, places, and payments.
- Rollback of a single setting without a full deploy.
- A dependency and version list reviewed at each release.
- A release checklist in the pull request template.
- Test environments with anonymized copies of production data.
- A build farm with cached files for faster builds.
- Error budgets per service that pause releases when used up.
- A public status page that matches the internal health page.

---

## Phase 10: Rendering, avatars, audio, and performance

**Goal:** The look and feel match a modern platform, on weak hardware too.

This phase runs in parallel from M2.

**Why it matters:** Players pick games by how they look, and creators want
modern tools. Better lighting, rigged avatars, clothing, 3D sound, and
animation raise the quality of every game. Performance tiers keep old
devices in the room.

**Depends on:** Phase 5 (shared rendering core). Runs beside Phases 2-5.

**Progress today:** Partly, about 15%. Shaders, textures, materials, sky,
meshes, HUD, and the UI kit exist. Low/Medium/High/Ultra settings select 1024,
2048, 4096, or 8192 pixel shadow maps, with fallback to the highest available
tier if allocation fails. Avatars use procedural posing for idle, walk, run,
jump, fall, and landing. PBR, post effects, skeletal rigs, and 3D sound remain
open.

### Work items
- Physically based rendering (materials that react to light in a realistic
  way), better shadows, and post effects with quality presets.
  **Implemented slice:** saved Low/Medium/High/Ultra settings select 1024,
  2048, 4096, or 8192 pixel shadow maps, with allocation fallback. PBR, post
  effects, and platform-specific tuning remain open.
- An avatar system: rigged characters, body parts, clothing layers, and
  accessories from the UGC marketplace.
- Lighting tools for creators: point, spot, and surface lights, fog, and sky
  presets.
- Sound system: 3D sound, groups, effects, and streaming music.
- An animation system: blending, inverse kinematics (bones follow targets),
  and networked emotes.
- Performance budgets per platform, with automated checks in CI.
- Scalable rendering tiers so old laptops and phones can join.

### Done when
- A target low-end device holds the target frame rate in a crowded room.
- A creator can light a scene and hear 3D sound without writing code.
- UGC clothing fits every standard body type.

### Risks
- Weak devices. Test on low-end phones and old laptops each milestone.
- Shader cost. Keep a simple material path that every device can run.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- Ray tracing or screen-space reflections for high-end devices.
- Automatic level-of-detail generation for imported meshes.
- Avatar facial expressions and eye tracking in VR.
- Layered clothing physics (cloth that moves).
- Weather and time-of-day presets.
- Resolution scaling that adapts to frame time.
- A material editor with live preview for creators.
- Rendering options for accessibility: color-blind modes, motion blur off,
  and a field-of-view slider.
- Texture streaming so only what the camera sees is loaded.
- Occlusion culling so hidden parts do not draw.
- Instancing for many copies of the same part or mesh.
- A performance preview per part for creators.
- Avatar shadow and reflection controls.
- Screenshot mode that hides the interface.
- A benchmark scene that runs on first launch.
- Support for ultrawide screens and multiple monitors.

---

## Phase 11: Remaining product areas

**Goal:** Fill the Roblox-style features that are not part of the core path.
This phase starts at M3. Items marked **[launch]** must be done before public
launch.

**Why it matters:** Many small features are expected on a big platform:
accessibility, memberships, multi-place games, leaderboards, live events,
notifications, parental controls, copyright takedown, and support. Each is
small next to a core phase. Together they make the product feel complete.

**Depends on:** Phase 6 (payments), Phase 8 (legal and safety rules).

**Progress today:** Partly, about 5%. API keys with scopes, admin roles, and
client settings exist. None of the [launch] items exist yet.

### Work items

**Accessibility [launch]**
- Screen reader support for menus and core screens.
- Text size setting, high-contrast theme, and color-blind safe status colors.
- Captions for voice chat and sound cues.
- Full input remapping on every platform, and hold-to-toggle options.
- An accessibility statement page and a feedback path.

**Subscriptions and memberships**
- A paid membership with a monthly or yearly plan, a currency stipend, and
  perks (for example more places and more data store space).
- A member page that shows the plan, renewal date, and cancel button.
- Cancellation and refund rules that match the payment provider.

**Multi-place games**
- One game can hold many places. A script can teleport a player from one
  place to another and carry state.
- Place-level access rules (public, friends, private, paid).
- A game page that lists all places.

**Global data and challenges**
- Global leaderboards, badges, and achievements that show on a player profile.
- Cross-game player stats (coins, play time, wins) with privacy controls.
- Time-limited creator challenges with a clear rule and a reward path.

**Creator platform APIs**
- An outside API so tools and creators can manage places, data stores,
  uploads, and moderation status without opening Studio.
- Scoped keys like the existing Klyro API keys, with limits and audit logs.

**Discover page, events, and live operations**
- A live events feed and seasonal events with start and end dates.
- Featured and curated pages controlled from the admin console.
- Tools to turn a feature or event on and off for all players at once.

**Notifications and social feed**
- Push notifications and email for invites, friend requests, gifts, and events,
  with a per-type opt-out.
- A friend activity feed and a party feature to join friends in a group.
- Invite links and a join-on-phone code.

**Parental controls [launch]**
- Parent and guardian view linked to a child account.
- Spending limits, time limits, and chat-level choice per account.
- Age-appropriate defaults when age is unknown.

**Copyright and takedown [launch]**
- A DMCA-style takedown process with a form, a counter-notice path, and a log.
- Duplicate detection on uploads and a repeat-infringer policy.
- Clear ownership terms in the creator agreement.

**Support system [launch]**
- A help center, a ticket system, and a status page.
- A refunds flow that matches the payment ledger.
- Support tools in the admin console: account lookup, order lookup, and
  ticket history in one view.

**Cost and capacity plan**
- Measure cost per player-hour and per room-hour in staging and production.
- Set a cost budget per milestone and per region.
- Turn cost into pricing: currency packs, membership price, and creator
  payout rate.
- A capacity plan that maps target player counts to room server count and
  cost.

### Done when
- Every **[launch]** item is done and signed off.
- A release can turn an event on and off without a client update.
- Cost per player-hour is measured and matches the budget.
- A parent can set a spending limit and see that it is enforced.

### Risks
- Subscriptions add billing and legal work. Reuse the Phase 6 payment stack.
- Notifications can annoy players and can be abused for spam. Add rate limits
  and opt-outs from the start.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- Wish lists and a follow-a-game button.
- Game codes and deep links in the client.
- Parent approval for purchases by young players.
- A changelog feed inside the client.
- QR code join from phone to PC.
- A regional pricing preview for creators.
- Creator-run discounts and limited-time sales.
- A public bug tracker and feature request board.
- A friend activity feed, with privacy controls.
- Extra approval for big purchases.
- Age-restricted content with a clear label and filter.
- Gift memberships for friends.
- A free membership trial for new players.
- A referral bonus for both players.
- In-client polls and surveys.
- A report a bug button that attaches logs.

---

## Support phases (12-18)

These phases cover areas that the core phases above do not own. They run
beside the core phases. Items marked **[launch]** must be done before public
launch.

## Phase 12: Data, analytics, and experimentation

**Goal:** Decisions use trusted numbers, and changes can be tested on a small
group first.

**Why it matters:** Without one shared event pipeline, every team counts
players its own way. A/B tests let the team change pricing, discovery, and
onboarding with proof. Privacy rules keep this data lawful.

**Depends on:** Phase 1 (event and log work). Phase 7 analytics uses its
warehouse.

**Progress today:** Not started, about 0%. No pipeline, warehouse, or
experiment system exists.

### Work items
- An event pipeline that collects client and server events with one shared
event schema.
- A data warehouse (a separate store for analysis, not for live traffic) with
  daily loads and retention rules.
- Dashboards for players, economy, rooms, safety, and cost.
- Privacy rules for analytics: no raw personal data, short retention, and an
  opt-out. Link to account deletion.
- An A/B test (experiment) system: split players by group, measure, and end
  the test on a date.
- Data quality checks, and one clear definition for each metric.
- Internal metrics for planning, and the creator analytics feed for Phase 7.

### Done when
- One metric can be traced from an event in the client to a dashboard.
- An experiment runs and ends without a code deploy.
- Account deletion removes or anonymizes that player's analytics data.

### Risks
- Teams argue about numbers. Fix metric definitions in one shared file.
- Privacy. Keep personal data out of the pipeline from the first event.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- A self-service query builder for the team (no query language needed).
- Anomaly alerts on key metrics (drops in joins, revenue, uptime).
- Built-in cohort retention charts.
- Guardrail metrics that stop a test early when harm rises.
- A data catalog with an owner for each event and metric.
- Experiments that creators run on their own game changes.
- A cost and energy dashboard tied to player-hours.
- Dashboards for creator payments and refund status.
- Funnel charts for signup, join, and purchase.
- Retention and churn tracking per group of players.
- Daily and weekly report emails to the team.
- A metrics layer that forbids ad-hoc metric math.
- Real-time room load dashboards.
- Privacy review for each new tracked event.
- An export API for the team with access logs.

---

## Phase 13: Community, docs, and developer education

**Goal:** A new creator can learn Klyro and publish a game without staff help.

**Why it matters:** Every creator who needs a staff answer costs time and
limits growth. Good docs, templates, and a community answer most questions.
They also make each release easier to learn.

**Depends on:** Tracks API changes from Phases 3, 4, and 11.

**Progress today:** Partly, about 10%. The README, `docs/` pages, and
contributing guides exist. There is no docs site, templates, or community
hub.

### Work items
- A docs site: script API reference, Studio guides, hosting guide, and release
  notes for creators.
- Starter templates and example places that work on day one.
- A creator community hub: forum, showcase, feedback boards, and bug reports.
- A creator academy: short lessons, video guides, and a certificate path.
- A public changelog and release notes for creators and players.
- A status page and incident history (shared with Phase 11 support).
- Translation of the docs into the main supported languages.

### Done when
- A new creator publishes a working game using only the docs and templates.
- Docs update in the same pull request as each API change.
- Every bug report from the community reaches a tracked issue.

### Risks
- Docs go stale. Add a docs check to CI for changed API routes.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- Interactive in-client tutorials and guided tours.
- Video courses with progress tracking and a certificate.
- A mentor program that pairs new creators with experienced ones.
- A public creator blog and case studies.
- Templates from featured creators with a revenue share.
- Localized docs with a community translation review flow.
- A "what's new" panel inside Studio after updates.
- Search across docs, community posts, and API reference.
- Run buttons in docs that open a test place in Studio.
- A template gallery with copy buttons and previews.
- Docs for every error code and how to fix it.
- A beginner path and an expert path through the docs.
- Docs in the main creator languages.
- Community moderation by trusted creators.
- A short video and glossary for every core concept.

---

## Phase 14: AI tools with guardrails

**Goal:** AI helps creators and moderators, with clear labels, limits, and
human control.

**Why it matters:** AI lowers the skill bar for new creators and speeds up
moderation. It also brings cost, bias, and privacy risk. Clear labels,
audit logs, a human check before bans, and a kill switch keep it safe.

**Depends on:** Phase 3 (script runtime), Phase 8 (moderation stack).

**Progress today:** Not started, about 0%. Bot and scraper detection in
Phase 8 is not a creator AI tool.

### Work items
- A creator assistant in Studio: explain code, find errors, suggest fixes,
  and write small scripts that the creator reviews before they run.
- Generative asset tools: textures, sky, and sound. Label each AI-made
  asset.
- AI moderation triage: sort reports, flag likely breaks, and send the hard
  cases to a human.
- An AI chat filter that changes with player age, with a human review path.
- Guardrails: no training on user content without consent, a cost cap per
  player, audit logs for every AI call, a vendor review, and a data
  processing agreement with each AI vendor.
- Disclosure labels on AI-made content and a way to report bad AI output.
- A kill switch per AI tool and per region.

### Done when
- Each AI tool can be turned off for one account, one region, or all users.
- Every AI moderation action has an audit trail and a human appeal path.
- AI cost per player-hour is measured and within budget.

### Risks
- Wrong moderation calls. Never ban on AI output alone.
- Vendor lock-in and data leaks. Keep one interface with more than one
  possible provider.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- A chat assistant for players that explains rules (not a moderation tool).
- AI drafts for quests and story that creators edit.
- A translation assistant for game text.
- A support triage assistant for tickets.
- Automated test generation for scripts.
- An AI cost and usage dashboard per creator and per place.
- A red-team program that tests AI safeguards each quarter.
- AI suggestions that never run on their own in creator projects.
- Prompt history and undo for AI actions.
- AI help in the support chat for staff.
- A safe prompt library for common tasks.
- Translated game descriptions with a human check.
- A style filter so generated assets look consistent.
- A quality check for AI code before it runs.
- A public note on which features use AI and why.

---

## Phase 15: Security operations and compliance certifications [launch core]

**Goal:** The company can detect, answer, and recover from security events,
and can prove its controls to outside auditors.

**Why it matters:** A public platform is a target. Players, creators, and
schools trust a platform that can answer an incident fast and show an audit
report. This phase turns existing protections into a security program.

**Depends on:** Phase 1 (logging, staging), Phase 8 (controls to audit).

**Progress today:** Partly, about 20%. Captcha, WAF, response actions, bot
detection, and `SECURITY.md` exist. No incident plan, SIEM, or audit exists.

### Work items
- A security incident response plan: roles, contact list, timelines, and a
  yearly drill.
- DDoS protection, rate limits, and bot management at the edge. Extend the
  existing edge sensor, WAF, and response actions.
- Regular penetration tests of client, server, and payment paths.
- A public bug bounty program or a clear security contact with a response
  time (extend `SECURITY.md`).
- Account takeover response: forced sign-out, recovery path, and alert.
- Central logging with alerts (SIEM): security events, admin actions, and
  payment events, with retention limits.
- Compliance records: SOC 2 Type I then Type II, GDPR and CCPA records of
  processing, and ISO 27001 if needed for larger partners.
- Vendor security review, secrets management, key rotation, and least
  privilege access reviews for staff and contractors.

### Done when
- An incident drill runs and the report lists fixes with owners.
- Penetration test findings are fixed or accepted in writing.
- The SOC 2 report is issued or the audit is booked with a date.

### Risks
- Audit cost and time. Start Type I after Phase 1 is stable.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- Continuous penetration testing through the year.
- A public trust center with audit reports and uptime.
- A bug bounty with private invites for top researchers.
- Red team and blue team exercises.
- Tabletop incident exercises with key vendors.
- Compliance automation that collects evidence.
- A security champion inside each team.
- Threat intelligence sharing with other platforms.
- A 24/7 security contact for serious problems.
- A password breach check at sign-in.
- Sign-in alerts that show device and location.
- Backup codes kept in a secure store.
- A monthly access review for admin roles.
- A trap for attackers, separate from the decoy links.
- Penetration tests on the installer and updater.
- A public vulnerability policy page.

---

## Phase 16: Regions, currency, and local compliance [launch core]

**Goal:** Players get low latency and local rules, money, and law in each
country.

**Why it matters:** A player in Brazil or Germany needs a near server, a
local price, and local legal rules. One region in one country limits latency,
payments, and lawful operation.

**Depends on:** Phase 5 (platform builds), Phase 6 (payment stack).

**Progress today:** Not started, about 0%. One region, English only, and one
in-game currency exist.

### Work items
- Room servers in more than one region, with join to the nearest region.
- Data residency choices (store data in a chosen region) where the law needs
  it.
- Local currency prices and local payment methods.
- Per-country legal review: age checks, child safety, consumer rules, and
  digital services rules.
- Localization work: translation pipeline, string freeze, cultural review,
  and right-to-left text support.
- Local content rules and local takedown requirements, added to Phase 8.
- Latency targets per region and a test that checks them.

### Done when
- A player in each target region joins the nearest server and meets the
  latency target.
- Price, tax, and currency are correct for each region in a test purchase.
- Legal sign-off exists for each launch country.

### Risks
- Region cost. Open a region only when the player count pays for it.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- More languages with right-to-left text and font checks.
- Local creator funds and event grants per country.
- Local moderation teams for each language.
- Regional tax handling for creator payouts.
- Data residency for school and business customers.
- Localized support hours per region.
- Local payment methods and wallets.
- Regional community managers.
- A map of game server regions, shown in settings.
- A ping display for the chosen region.
- Planned maintenance windows for each region.
- Currency shown in the player's language and format.
- Pricing tests by region with fairness rules.
- Localized privacy notices per country.
- A local compliance checklist for every new country.
- Regional backup copies with a tested restore time.

---

## Phase 17: Marketing, distribution, and partnerships

**Goal:** New players and creators can find Klyro, install it, and join.

**Why it matters:** A great platform with no front door stays empty. Store
listings, referrals, creator outreach, press, and clear licenses bring
players in and keep the brand safe.

**Depends on:** Phase 7 (store pages), Phase 12 (attribution).

**Progress today:** Partly, about 10%. A landing page and the GitHub repo
exist. There are no store listings, referrals, or license records.

### Work items
- A public website: game pages, creator pages, download, and help.
- App store listings with screenshots, age ratings, and store rules met.
- An onboarding flow that gets a new player into a game fast, and a referral
  program.
- Creator outreach: featured creator program, launch funds, and game jams.
- Brand and press: press kit, media contact, and social channels.
- Licenses: a music and sound library, IP partnerships, and a record for
  every asset's license, expiry, and takedown terms.
- Attribution links and campaign dashboards (needs Phase 12).

### Done when
- A new player can find, install, and join a game from the website or a
  store.
- Every sound, music, and licensed asset has a license record.
- A referral is tracked to the first play.

### Risks
- Store review delays. Start listings two phases before a launch date.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- A referral rewards program with anti-abuse limits.
- Store editorial features and seasonal campaigns.
- Creator ambassador and partner programs.
- A press and brand kit with ready-made assets.
- Affiliate links tracked to the first purchase.
- App store optimization tests each quarter.
- A "play on web" link on every game page.
- Email digests that bring players back.
- An application form to be featured on the home page.
- Partnerships with schools, libraries, and coding clubs.
- A share card for every game with a QR code.
- Store pages with creator-written descriptions and trailers.
- A press checklist for big releases.
- Social media contests for creators.
- A creator spotlight series on the blog.
- Email sign-up on the website for launch updates.

---

## Phase 18: Live operations and launch readiness [launch core]

**Goal:** Launch, events, and player spikes run from a plan, not panic.

**Why it matters:** Launch day puts three times the normal load on every
system. A checklist, a capacity plan, a calendar, and an on-call rota turn a
spike into a normal Tuesday. This phase must be done before public launch.

**Depends on:** Phases 9, 11, 15, and 16 near done.

**Progress today:** Not started, about 0%. There is no launch plan or event
calendar.

### Work items
- A launch checklist and a go/no-go review with named owners.
- A release calendar and a seasonal content plan.
- A capacity plan per region for launch and event spikes (uses the Phase 11
  cost plan).
- A community management rota and an escalation path.
- Status updates and incident communication templates.
- A player feedback loop: surveys, ratings, reviews, and feedback board
  triage.
- A quarterly post-launch review that refreshes this roadmap.

### Done when
- The launch checklist is signed by each owner.
- A spike test at 3 times the expected players passes.
- A seasonal event turns on and off on schedule without a client update.

### Risks
- Launch spikes. Keep capacity for 3 times the forecast, then scale down.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- Automated spike tests before every seasonal event.
- A live operations dashboard for events and player counts.
- Community events run by creators with platform support.
- Local meetups and virtual player conventions.
- A yearly Klyro Awards for creators.
- Outage response templates in each language.
- A virtual waiting room when capacity is full, with clear messages.
- Post-event reports shared with the community.
- A customer support script for launch week.
- A communication lead assigned to every large event.
- A known issues page updated during events.
- A global incident commander role defined in advance.
- Stress tests with real teams playing for an hour.
- A launch retrospective in the first two weeks.
- On-call coverage planned for launch month.
- A rollback decision tree for events that go wrong.

---

## Extended support phases (19-28)

These phases cover identity, content, new platforms, company needs, and the
creator and business ecosystem. Most run in parallel with the core phases.

## Phase 19: Identity, profiles, and social graph

**Goal:** Players have a trusted identity and safe social ties.

**Why it matters:** Friends, groups, and messages already exist. Growth
needs profiles, badges, privacy controls, and a block on every surface.
Safety comes first: social features can also spread spam and harassment.

**Depends on:** Phase 8 (privacy and safety rules), Phase 6 (group payouts).

**Progress today:** Partly, about 25%. Accounts, sign-in, profiles, friends,
groups, and messages exist. No player block, mute, or privacy controls exist.

### Work items
- Account growth: display names, username rules, verified badges for notable
  creators, and profile pages with badges, groups, and showcase games.
- Profile privacy: who can see friends, groups, play history, and online
  status.
- Block, mute, and report on every social surface: friends, groups, messages,
  and voice.
- Friend suggestions from games, groups, and contacts, with an opt-out.
- Group upgrades: roles, permissions, group payouts (links Phase 6), and
  group games.
- Messaging safety: age-aware limits, and spam and scam checks on friend
  requests and links.
- A social graph API for creators, only with consent, plus data export.
- Linked accounts and a device list (links Phase 8 two-factor sign-in).

### Done when
- A player can control who contacts them and who sees their profile.
- A blocked player cannot reach them on any social surface.
- A creator can see which friends are in a game, only when both players
  agree.

### Risks
- Harassment and spam through social features. Add limits and reporting
  before growth features.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- Status messages (short text or emoji) on profiles.
- Privacy-safe pronoun or display options.
- Creator pages with follower counts and update posts.
- Follow a creator to see new games.
- QR or link-based friend invites.
- Family accounts with a linked parent view.
- Group pages with events and shared goals.
- Reputation badges for helpful players.
- Profile themes or borders earned by creators.
- A showcase of a player's favorite games.
- Safety settings per friend list (friends of friends, or no one).
- Account switching in the client for families that share a PC.
- Username change history to reduce impersonation.
- A verified parent and child link with spending limits.
- Group voice channels with moderation settings.

---

## Phase 20: First-party content and editorial

**Goal:** Klyro seeds the platform with quality games and events.

**Why it matters:** An empty home page gives a new player nothing to do.
A few polished Klyro-made games, showcase worlds, and seasonal events show
what Studio can do and give players a reason to return.

**Depends on:** Phase 4 (Studio pipeline), Phase 7 (home page).

**Progress today:** Not started, about 0%. There are no Klyro-made games or
an editorial calendar.

### Work items
- An internal game studio: 2-3 Klyro-made flagship experiences.
- Showcase worlds and templates that show what Studio can do.
- A seasonal event calendar with in-house art, music, and scripts.
- Editorial curation: featured collections, staff picks, and a review checklist.
- A content pipeline: Studio projects kept in the repo, reviewed, and
  published.
- Partner-made launch games with revenue terms (with Phase 6).
- Measure how first-party content affects retention and discovery.

### Done when
- A new player finds a Klyro-made game on the home page.
- An event runs with Klyro-made assets.
- Every editorial pick has a log entry and a reason.

### Risks
- Competing with creators. Keep first-party content clearly labeled.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- A Klyro-made flagship game updated each season.
- Showcase worlds made by selected community creators.
- Cross-game story events with shared rewards.
- Virtual concerts and live watch parties.
- Game jam winners published on the home page.
- Behind-the-scenes studio streams and dev logs.
- A world museum that shows Klyro's history.
- Seasonal art contests for players.
- A public roadmap of Klyro-made events.
- Monthly themes that community games can join.
- A spotlight system for community builders.
- A Klyro Classics list of evergreen games.
- Holiday events with limited rewards.
- A story hub that links games with optional lore.
- Creator collaboration events with shared prizes.
- Live streams of flagship games on launch nights.

---

## Phase 21: Console and VR platforms

**Goal:** Klyro runs on living-room consoles and VR headsets.

**Why it matters:** Consoles reach players who do not game on a PC, and VR
is a natural fit for social worlds. Both need platform holder approval and
careful certification, so start after the shared core is stable.

**Depends on:** Phase 5 (shared core), platform holder approval.

**Progress today:** Not started, about 0%. The client runs on Windows only.

### Work items
- Port the shared core (Phase 5) to Xbox, PlayStation, and Nintendo Switch,
  subject to platform holder approval.
- A VR client for Quest and PC VR headsets: comfort options, seated mode, and
  hand controls.
- Console certification: age ratings (ESRB and PEGI), store rules,
  achievements, and a controller-first UI.
- Platform holder agreements and revenue share terms.
- Cross-play and cross-progression with desktop, web, and phones, with opt-out
  for fairness.
- Test hardware and a certification test suite.

### Done when
- A build passes each platform's certification test.
- A console player joins the same room as a desktop player.
- The VR comfort checklist passes.

### Risks
- Long approval cycles and dev-kit cost. Start after M4.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- Trophy and achievement sync with console platforms.
- Console streaming to Twitch and similar services.
- Motion controls and VR hand tracking.
- Comfort ratings on every game in VR mode.
- Cross-play filters by input type (controller vs mouse).
- Boxed retail editions through a partner.
- A VR home space for players.
- Creator preview tools on console development hardware.
- Console keyboard and mouse support where the platform allows.
- Quick resume so players return to a room in seconds.
- A VR safety bubble that keeps strangers at a set distance.
- Console game pages with platform-specific screenshots.
- Voice chat through the console system where allowed.
- Platform age rules enforced by account settings.
- A console creator mode to browse and join friends' games.
- Performance mode and quality mode on each console.

---

## Phase 22: Cloud streaming

**Goal:** Heavy games run on cheap devices through remote servers.

**Why it matters:** A web player on a weak laptop cannot draw a complex
world. Cloud streaming renders the game on a server and sends video. It
costs more per player-hour, so keep it as a fallback, not the default.

**Depends on:** Phase 5 (web player), Phase 11 (cost plan).

**Progress today:** Not started, about 0%. There is no remote rendering.

### Work items
- Remote game servers with GPU rendering and low-latency video to the client
  (WebRTC or a proven streaming protocol).
- Session scheduling: queue, region pick, time limit, and cost meter.
- Input and video budgets tuned for playable latency.
- A streamed mode of the web player that falls back to native rendering on
  good devices.
- Cost per streamed hour measured against the Phase 11 cost plan.
- Creator opt-in, and fair queue rules for subscription members (link
  Phase 11).

### Done when
- A weak device plays a heavy place with input latency good enough for a test
  game.
- Cost per streamed hour is measured.
- A stream ends cleanly when the network drops.

### Risks
- High cost and bandwidth. Keep it a fallback, not the default.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- A smart TV app for streamed play.
- Cloud saves that move a stream between devices.
- Creator-set "stream friendly" labels on places.
- Pre-warmed GPU servers for fast joins.
- Dynamic resolution and frame rate to fit network speed.
- A cost estimator for creators for streamed sessions.
- Queue priority by membership, with a fair free tier.
- GPU servers that spin down when idle.
- A stream preview thumbnail and a join latency timer.
- An estimate of data use per hour shown to players.
- A fair use rule for long streams.
- A free trial for streamed play.
- A streamed test mode so creators can try a low-end device.
- GPU capacity by region that shifts with demand.
- A feedback button inside the streamed player.
- Automatic switch to native play if latency stays high.

---

## Phase 23: Company operations and finance

**Goal:** Legal, finance, and people processes exist for a real company.

**Why it matters:** A platform that takes real money, pays creators, and
employs people needs contracts, books, insurance, and trademark protection.
These are not product features, but the product cannot launch without them.

**Depends on:** Nothing. Start at the beginning and review each phase.

**Progress today:** Not tracked in the repo, about 0%.

### Work items
- Legal entity, terms of service, creator agreement, privacy notice, and
  cookie policy (with Phases 8 and 16).
- Finance: bookkeeping, payroll, tax, bank accounts, and a budget per
  milestone.
- A fundraising or revenue plan, and investor reporting if used.
- A hiring plan, roles, onboarding, HR policies, and workplace rules.
- Insurance: liability, cyber, and workers' compensation.
- Trademark and copyright filings for the Klyro name and logo.
- Vendor contracts: hosting, payment, AI vendors, and data processing
  agreements.

### Done when
- Legal documents are published.
- A budget exists for each milestone.
- The vendor list has a current contract for each vendor.

### Risks
- Legal mistakes cost more later. Take legal review early.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- Security training for staff and contractors each year.
- A privacy officer role and a full data map.
- A grant or partnership program for schools and nonprofits.
- Safety training for staff and contractors.
- An advisory board for creator community and child safety.
- Standard contract templates for vendors and partners.
- Insurance reviews each year.
- An annual legal review that refreshes this roadmap's risk list.
- A yearly company plan with goals per department.
- A legal review for every feature that handles money or child data.
- A records retention policy for company documents.
- A data processing register for all vendors.
- Health and safety rules for remote staff.
- A training budget for each team.
- A conflict-of-interest policy for partners and creators.
- An internal channel to report wrongdoing safely.

---

## Phase 24: User research and product discovery

**Goal:** Build what players and creators need, based on evidence.

**Why it matters:** Teams easily build what they think players want. Regular
playtests, creator interviews, and usability tests catch wrong guesses
before the team spends months on them.

**Depends on:** Phase 12 (experiments). Runs beside every phase.

**Progress today:** Not started, about 0%. There is no formal research
program.

### Work items
- Regular playtests with new and experienced players, and creator interviews.
- Surveys in the client and by email, with consent and opt-out.
- Usability tests for Studio, onboarding, and publishing, with task success
  measures.
- A research repository with findings, clips, and decisions.
- A quarterly review of roadmap order using research and Phase 12 metrics.
- An experiment review group for A/B tests (link Phase 12).
- A competitor review: playtest Roblox and other platforms each quarter.

### Done when
- Every major phase starts with a research note.
- Usability tests pass the task success target.
- Roadmap changes cite evidence.

### Risks
- Research bias. Mix quiet players with vocal ones, and read data with it.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- A panel of players and creators for regular feedback.
- Review sentiment analysis from public posts, with privacy rules.
- Retention studies that follow players over months.
- Usability scores compared to Roblox and other tools.
- Co-design sessions with creators for big Studio changes.
- A public research blog that shares findings.
- Quick surveys after key milestones in the client.
- A player council with regular calls with the team.
- Monthly metrics reviews with all leads.
- Player journeys across sign-in, join, and purchase.
- A diary study with creators new to Klyro.
- Rapid testing on prototypes before coding.
- A feedback inbox that every team reads each week.
- Creator advisory sessions with the Studio team.
- An idea scorecard for new feature requests.
- Public changelog notes that explain why a change was made.

---

## Phase 25: Education and schools program

**Goal:** Schools and teachers can use Studio safely in class.

**Why it matters:** Schools want creative coding tools, and students who
learn Klyro in class become creators and players. Children need strict
privacy, no spending, and safe chat. Open this only after Phase 8 rules are
proven.

**Depends on:** Phase 8 (child-safety rules), Phase 19 (accounts).

**Progress today:** Not started, about 0%. There is no school mode or
teacher tool.

### Work items
- A school-safe account mode with strict chat, no spending, and
  age-appropriate content.
- A teacher dashboard: class list, student projects, and activity view, with
  school consent.
- Curriculum resources: lesson plans for building, scripting, and safety.
- Classroom tools: join codes, group projects, and time limits.
- A parent and school consent flow that meets child privacy law (with
  Phase 8).
- District procurement: pricing, data agreements, and a school status page.
- An educator community and ambassador program.

### Done when
- A teacher runs a class session with a join code.
- A school data agreement is published.
- A student cannot spend money or chat outside the class.

### Risks
- Child privacy and school sales cycles. Do not open until Phase 8 rules are
  proven.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- An offline classroom mode with no internet.
- District dashboards that cover many schools.
- Standalone lesson kits with slides, quizzes, and certificates.
- A student showcase for schools.
- Teacher training and a certified educator program.
- Integration with common school learning systems.
- Curriculum partners and education standards alignment.
- A research study on learning outcomes.
- A school bell timer that ends class sessions cleanly.
- A teacher-approved template library for lessons.
- Class progress reports for teachers.
- Student privacy controls that block public profiles.
- A printable class rules poster.
- School mode translated into the top languages.
- A parent letter template for teachers.
- A school status page during class hours.

---

## Phase 26: Original audio, art, and asset studio

**Goal:** Klyro has quality, licensed audio and art that creators use freely.

**Why it matters:** Creators should not search for random assets with unclear
rights. A licensed library of music, sound, art, and models makes games
better and protects Klyro from copyright claims.

**Depends on:** Phase 6 (payouts), Phase 17 (license records).

**Progress today:** Not started, about 0%. `client/assets/` holds shaders, a
font, and legal texts only.

### Work items
- A commissioned sound effect and music library, with rights for creator
  use.
- An official art and model library: props, textures, rigs, and animations.
- Contributor programs and payouts for outside artists and musicians (link
  Phase 6).
- A content pipeline for asset quality, metadata, versions, and expiry.
- Brand and UI art: interface kit, store art, and event art.
- One license record per asset (link Phase 17).

### Done when
- Every core audio and art category has at least a starter set.
- Every asset has a written license for creators.
- Contributors are paid on a schedule.

### Risks
- Licensing mistakes. Keep one rights database only.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- A public sound and music library with search and preview.
- Creator-submitted sound packs with a revenue share.
- An official character and prop collection from the Klyro brand.
- Seasonal music and art packs.
- Behind-the-scenes artist features.
- A sound design contest for the community.
- Music that changes with game events.
- Localized voice-over packs for tutorials.
- A plain-words license page for creators.
- Search for sounds by mood and length.
- Regular art drops with a reveal post.
- Collaborations with musicians and artists.
- In-game credits that list asset authors.
- A way for creators to suggest assets to make.
- Contributor spotlights on the website and in the client.
- A quality score and review for each asset.

---

## Phase 27: Hardware, merchandise, and brand products

**Goal:** Klyro brand products exist when the community asks for them.

**Why it matters:** Some fans want shirts, figures, or controllers. Do this
late and small: print on demand first, with no stock. Keep brand rules clear
so partners and creators use the logo correctly.

**Depends on:** Phase 17 (brand and store work).

**Progress today:** Not started, about 0%. There is no store or brand kit.

### Work items
- A brand store plan: print-on-demand first, then stock.
- Product design and licensing: logo use rules and partner approvals.
- Fulfillment, shipping, returns, and tax through a partner.
- A licensing program for third-party products and controller accessories.
- Brand guidelines and an asset kit for creators and partners.
- Sales and cost tracking by product.

### Done when
- A small print-on-demand test line ships.
- Brand rules are published.
- The returns flow works through the partner.

### Risks
- Inventory cost. Start on demand only, with no stock.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- Creator-made merchandise with a revenue share.
- Gift cards for the in-game currency.
- A branded Klyro controller accessory.
- A model kit line through a partner.
- Fan art contests and official art books.
- A tabletop game through a publisher partner.
- Limited-edition pins or figures for events.
- Digital clothing tie-ins that match real merch.
- Print-at-home patterns and cards.
- A store preview page where players vote on designs.
- Regional shipping partners to cut costs.
- A fan art licensing request form with clear answers.
- A yearly anniversary product line.
- Party kits for events and birthdays.
- Recycled packaging and a low-waste policy.
- A shop link inside the client.

---

## Phase 28: Developer ecosystem, SDKs, and open tools

**Goal:** Outside developers build on Klyro as easily as on a big platform.

**Why it matters:** Studios and tool makers want to publish, manage data, and
run tests from their own tools. SDKs, a command-line tool, and CI actions make
that work. Developer relations brings those teams in.

**Depends on:** Phase 11 (creator APIs), Phase 3 (script API).

**Progress today:** Partly, about 5%. A REST API, scoped API keys, and API
docs exist. There are no SDKs, command-line tool, or plugin marketplace.

### Work items
- Open cloud SDKs in common languages (for example JavaScript and Python)
  and a CLI (command-line tool).
- CI integration and GitHub Actions for publishing places and managing data.
- Editor integrations and a plugin marketplace for Studio (link Phase 4).
- Open-source client libraries and example projects with a license.
- Sandbox developer keys and test data sets for outside apps.
- Developer relations: docs, talks, hackathons, and early access.
- A public roadmap and feedback board.

### Done when
- An outside developer publishes a place and updates a data store from a
  script in under 10 minutes with the SDK.
- The CLI tests pass in CI.
- Plugin authors can list and update plugins.

### Risks
- API stability. Version APIs and give deprecation notices.

### Stretch ideas and future work

Optional ideas. They are not part of the done checks.

- SDKs in more languages (for example C#, Go, and Java).
- A web-based editor for small projects.
- A GitHub app that publishes a place on merge.
- A package registry for Klyro packages.
- A developer conference and hackathons.
- A community plugin registry with a safety review.
- Early access builds of new APIs.
- A bug bounty for the SDKs and command-line tool.
- A public API schema page with a changelog.
- Test fixtures and a mock server for outside developers.
- A sample game project published as a template.
- Community-maintained SDKs listed in the docs.
- A developer newsletter with release notes.
- A "built with Klyro" showcase page.
- Safe publishing tools for teachers and school clubs.
- Contracts and support for studios that build on Klyro.

---

## Planning and tracking

Use these tables to turn the roadmap into tracked work. Keep this section
up to date as phases start.

### Owners and tracking

Each work item becomes one tracked issue in the repository. Use the labels
`roadmap`, `phase-N`, and the area label (`backend`, `client`, `studio`,
`security`, or `docs`). Link each issue to the code paths it changes.

| Phase | Accountable owner (role) | Main code area |
|---|---|---|
| 1 | Backend lead | `server/src/`, `server/migrations/`, deploy files |
| 2 | Game engine lead | `server/src/GameLogic.*`, `client/src/Scene/`, `client/src/Net/` |
| 3 | Tools lead | `client/src/Studio/KlyroScript.*`, new script runtime |
| 4 | Tools lead | `client/src/Studio/`, `client/src/Rendering/` |
| 5 | Platform lead | `client/src/`, new web and mobile builds |
| 6 | Product lead with finance | `server/src/Database.*`, new payments service |
| 7 | Product lead | `server/web/`, `server/src/ApiServer.*` |
| 8 | Trust and safety lead | `server/src/Captcha*`, `EdgeSensor.*`, `Decoys.*`, admin console |
| 9 | Operations lead | CI workflows, test folders, deploy files |
| 10 | Client graphics lead | `client/src/Rendering/`, `client/assets/Shaders/` |
| 11 | Product lead | Mixed; one sub-owner per area above |
| 12 | Data lead | Event pipeline, warehouse, dashboards |
| 13 | Developer relations lead | Docs site, templates, community hub |
| 14 | Product lead with trust and safety | AI tools, guardrails, audit logs |
| 15 | Security lead | Incident plan, SIEM, audits, pen tests |
| 16 | Operations lead with legal | Region servers, pricing, local rules |
| 17 | Marketing lead | Website, store listings, licenses |
| 18 | Operations lead | Launch plan, events, spike capacity |
| 19 | Product lead with trust and safety | Accounts, profiles, social routes, messages |
| 20 | Content lead | Internal studio projects, curation tools |
| 21 | Platform lead | Console and VR ports, certification tests |
| 22 | Streaming lead | Remote render servers, streaming client |
| 23 | Founders with finance | Legal, budgets, contracts, HR |
| 24 | Product researcher | Playtests, surveys, research repository |
| 25 | Education lead | School mode, teacher dashboard, consent flow |
| 26 | Art and audio lead | Asset library, rights database, contributor payouts |
| 27 | Marketing lead with operations | Brand store, licensing rules, partner fulfillment |
| 28 | Developer relations lead | SDKs, CLI, CI actions, plugin marketplace |

### Keep current features working

Every phase adds a rule to its "done when" check:
- The existing API routes in `README.md` still answer with no breaking change,
  or the change has a versioned route.
- Accounts, sign-in, captcha, and admin roles keep working on every platform.
- Existing Studio projects still load (use the Phase 3 translation path).
- The welcome intro and client UI keep working; client tests cover them.

### Success numbers per milestone

Pick real targets at the start of each milestone. These are starting points.

| Milestone | Number to hit |
|---|---|
| M0 | 2 backend instances serve traffic; backup restore under 30 minutes |
| M1 | 30 players in one room; server tick at 60 Hz with under 10% missed ticks; correction under 1 per second per player |
| M2 | Script error budget stops runaway scripts within 1 tick; 99% of script runs under budget |
| M3 | A new creator publishes a working two-player game within 1 hour of first opening Studio |
| M4 | Join time under 10 seconds on phone, web, and desktop |
| M5 | Zero double-grants in payment tests; payout report within 24 hours |
| M6 | 50% of new visits come from recommendation or search, not direct links |
| M7 | Reports reviewed within 24 hours; appeals answered within 72 hours |
| M8 | 99.9% monthly uptime for the API; rollback under 10 minutes |
| M9 | Target low-end device holds 30 frames per second in a 20-player room |
| M10 | All [launch] items signed off; cost per player-hour within budget |
| M11 | A metric traces from event to dashboard; an experiment ends without deploy |
| M12 | A new creator publishes using docs only; docs change with each API change |
| M13 | Each AI tool has a kill switch; AI moderation always has human appeal |
| M14 | Incident drill report closed; audit report issued or booked |
| M15 | Nearest-region join meets latency; price and tax correct per region |
| M16 | New player finds and joins from web or store; every asset has a license record |
| M17 | Launch checklist signed; 3x spike test passes; event on/off works |
| M18 | A blocked player cannot reach another player on any social surface |
| M19 | A new player finds a Klyro-made game on the home page |
| M20 | A build passes console certification; console and desktop share a room |
| M21 | A weak device plays a heavy place; streamed cost per hour is measured |
| M22 | Legal documents published; a budget exists per milestone |
| M23 | Each major phase starts with a research note |
| M24 | A class session runs with a join code and spending is blocked |
| M25 | Every core asset has a creator license and a rights record |
| M26 | A print-on-demand test line ships with a returns flow |
| M27 | An outside developer publishes a place from the SDK in under 10 minutes |

### Cost and budget (rough shape)

Exact numbers come from the Phase 11 cost plan. Plan for these cost groups:
- Room servers: the largest cost. It grows with player-hours, not signups.
- Database, queue, and object storage: grows with uploads and saved data.
- CDN and bandwidth: grows with asset downloads and web players.
- Safety: automatic moderation calls and human review time.
- Payments and payouts: provider fees on each purchase and payout.
- People: the team table below is the main cost until launch.

Track cost per player-hour every month. If it rises faster than players, fix
the room scheduler before adding features.

### Dependencies

- Phase 2 needs the Phase 1 transport and shared session storage.
- Phase 3 needs the Phase 2 game server loop to run server scripts.
- Phase 4 needs the Phase 3 script API for the GUI editor and play test.
- Phase 5 needs stable asset formats and the Phase 2 protocol.
- Phase 6 needs the Phase 1 ledger-ready storage and the Phase 8 identity checks.
- Phase 7 needs the Phase 1 analytics pipeline and enough player data.
- Phase 8 launch items need the Phase 1 privacy-safe log retention.
- Phase 10 runs beside Phases 2-5 and shares the client rendering work.
- Phase 11 [launch] items need Phase 6 payments and Phase 8 legal review.
- Phase 12 starts after the Phase 1 event and log work; Phase 7 analytics
  uses its warehouse.
- Phase 13 tracks API changes from Phases 3, 4, and 11.
- Phase 14 needs the Phase 8 moderation stack and the Phase 3 script runtime.
- Phase 15 runs beside Phase 8 and needs Phase 1 logging and staging.
- Phase 16 needs Phase 5 builds and the Phase 6 payment stack.
- Phase 17 needs Phase 12 attribution and the Phase 7 store pages.
- Phase 18 needs Phases 9, 11, 15, and 16 to be near done.
- Phase 19 builds on Phase 8 privacy and safety rules; group payouts need
  Phase 6.
- Phase 20 needs the Phase 4 Studio pipeline and the Phase 7 home page.
- Phase 21 needs the Phase 5 shared core and platform holder approval.
- Phase 22 needs the Phase 5 web player and the Phase 11 cost plan.
- Phase 23 supports every phase and needs legal review from Phase 8.
- Phase 24 feeds Phase 12 experiments and every phase review.
- Phase 25 needs Phase 8 child-safety rules and Phase 19 accounts.
- Phase 26 needs Phase 6 payouts and Phase 17 license records.
- Phase 27 needs Phase 17 brand and store work.
- Phase 28 needs Phase 11 creator APIs and the Phase 3 script API.

### What to cut for a smaller scope

If the team is smaller or the date is fixed, cut in this order:
1. Phase 10 extras: post effects, advanced lighting, and inverse kinematics.
2. Phase 11 without [launch]: subscriptions, live events, badges, creator
   platform APIs.
3. Phase 7 ads and creator rewards.
4. Phase 6 mobile in-app purchase (keep web checkout only).
5. Phase 5: web player first, phone apps later.
6. Phase 14 AI tools and the non-license parts of Phase 17.
7. Phases 12 and 13 to a smaller setup: one dashboard and a docs page.
8. Phases 21, 22, 25, and 27 (consoles and VR, streaming, schools, and
   merchandise).

Do not cut Phase 2 (server authority), the Phase 8 [launch] items, the
[launch core] phases 15, 16, and 18, or basic items from Phases 23 and 24
(legal documents, budgets, and some playtesting).

---

## Suggested first 90 days

1. Write design notes for the Phase 1 storage move and the Phase 2 real-time
   transport. Agree on the database and the transport.
2. Start the database move with a dual-write path and a rollback plan.
3. Build a minimal authoritative room server for one simple game: server
   tick, client input, snapshot, prediction and correction.
4. Put the new transport behind a feature flag. Keep the current push path as
   a fallback until the new path passes the load test.
5. Add a staging environment and the first load test so later phases have a
   baseline.

Do one vertical slice (one game playable with server-owned movement) before
widening Studio, the economy, or the platforms. That slice proves the hardest
part and sets the shape for the rest.

## Team shape (minimum)

| Role | Focus |
|---|---|
| Backend engineers (2-3) | Services, storage, real-time, room scheduler |
| Game engine engineers (1-2) | Physics, tick loop, prediction, client core |
| Client and platform engineers (2-3) | OpenGL client, web, mobile |
| Studio and tools engineers (2-3) | Editor, scripting, debugger, formats |
| Security and trust engineers (1-2) | Sandbox, anti-cheat, safety, compliance |
| Product and design (1-2) | Roadmap order, creator tools, community |
| Operations (1) | Deploy, monitoring, backups, on-call |

Smaller teams can follow the same order, but each milestone will take longer.

## Success measures for the whole roadmap

- Players: a creator can build, publish, and share a game, and friends can
  join it on any platform in under a minute.
- Trust: the server owns game state, and cheating needs server bugs, not
  client edits.
- Safety: reported content is removed fast, and appeals are answered.
- Business: creators can earn real money and see how their games perform.
- Operations: releases roll out and roll back without downtime.

## Open decisions

These choices need an owner and a written decision note before the related
phase starts:

1. Database and queue products for Phase 1.
2. Real-time transport: WebSocket first, or UDP first for position.
3. Scripting language: Luau, Lua 5.4, or a custom language.
4. Physics library and whether clients and servers share one engine.
5. Web player approach: native WebGL/WebGPU port, or a streaming fallback.
6. Payment providers for web and mobile, and payout countries.
7. Minimum age policy and age-check method per region.
8. Membership price and what perks it includes.
9. Support model: in-house tickets, outside tool, or both.

## Glossary

- **Account:** one player or creator identity. It owns sessions, profile data,
  and purchases.
- **A/B test:** a test that gives two groups different versions of a change
  and compares the results. Also called an experiment.
- **API:** the set of routes and rules a program uses to talk to another
  program.
- **Authoritative:** the server decides what is true. Clients ask for a change
  and cannot declare their own state.
- **Backend:** the Klyro server and its services.
- **CDN (content delivery network):** servers in many places that deliver
  files such as textures and models from a near location.
- **Client:** the Klyro desktop, web, or phone app that a player uses.
- **Data store:** saved game data that stays between visits.
- **Feature flag:** a switch that turns a feature on or off for a group of
  players without a new release.
- **Ledger:** a list of every money or currency change. Each entry is never
  edited, only added.
- **Load test:** a test with many fake players to measure limits.
- **Localization:** translating the interface and game text for a language
  and culture.
- **Moderation:** checking content and reports and removing what breaks the
  rules.
- **Place:** a game or world that a creator builds. **Experience** means a
  place that players can visit.
- **Rate limit:** a cap on how many requests or actions one account or address
  can make in a time window.
- **Rollback:** returning to a previous working version after a bad release.
- **Sandbox:** a safe box that limits what a script can read, write, and
  spend.
- **SIEM:** a system that gathers security logs from many sources and raises
  alerts.
- **SOC 2:** an audit report that shows a company protects customer data.
- **Studio:** the Klyro Studio editor.
- **Tick:** one step of the game simulation on the server. At 60 ticks per
  second, the server advances the game 60 times each second.
- **UGC (user-generated content):** items that players and creators make.
- **WAF (web application firewall):** a filter that blocks bad web requests
  before they reach the backend.
- **WebSocket:** a two-way connection that stays open, so the server can push
  updates without a new request each time.
