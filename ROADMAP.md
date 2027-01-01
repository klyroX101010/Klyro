# Klyro roadmap: from current client to a full Roblox-style platform

This roadmap lists the work between today's Klyro and a full Roblox-style
platform. A full clone is a multi-year effort for a team. The phases are in
order: each phase makes the next one possible.

Read the milestones table first. Then read the phase that matches your next
task. Each phase has a goal, the work items, and a "done when" list.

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

## Current state (baseline)

Klyro has these parts today:

| Area | What exists | Main gap |
|---|---|---|
| Backend | C++20 REST API, SQLite, Docker image, self-update, Railway site | One process, one SQLite file, no horizontal scale |
| Desktop client | Windows OpenGL client, first-person controls, UI pages, Studio, play test | Windows only, no physics engine, no animation system |
| Multiplayer | Shared rooms over Server-Sent Events (the server pushes updates), sync endpoint, proximity chat | Clients send their own positions; the server only rejects some moves |
| Scripting | KlyroScript: small, bounded, non-Turing-complete command set | No functions with return values, no client scripts, no data stores |
| Studio | Parts, spawns, hazards, multi-select, grid snap, materials, textures, prefabs, undo/redo, local and cloud projects | No terrain, meshes, animation, GUI editor, team editing |
| Social | Accounts, friends, groups, messages, avatars (color) | No avatars with rigs and items, no voice, no trading |
| Economy | Coins, play rewards, marketplace catalog, game passes (speed, jump) | No real money, no payouts, no UGC marketplace |
| Safety | Reports, moderation, sanctions, bans, Klyro Captcha, bot detection, edge sensor, WAF | No age checks, no chat filter, no appeal flow at scale |
| Admin | Web console at `/admin`, roles and permissions | No creator analytics, no support tools |
| Quality | A few smoke tests and C++ unit tests | No load tests, no client tests, no staging environment |

## Progress

Last updated: 2027-01-01, branch `freebuff/2aa8b75e4f8723e2982ba828`.

Percent numbers are rough estimates of the work items in this file. Update this
section when a milestone or phase item is done.

Status key: **Done** = works today in the repo. **Partly** = some code or
feature exists, but a phase item is still open. **Not started** = no code.

### Milestones reached

None yet. M0 is the current target.

### Phase progress

| Phase | Status | Rough % | What is done now | What is next |
|---|---|---|---|---|
| 1. Core solid | Partly | ~15% | C++ REST backend (`server/src/ApiServer.*`), SQLite storage (`Database.*`), Docker image, in-container self-update, Railway site, API docs in `README.md` | Move off SQLite, split services, two-way transport, more than one instance, staging, load test |
| 2. Server-authoritative game servers | Partly | ~10% | Room join and leave, position sync endpoint, server checks on some moves (`GameLogic.*`), ray cast (`Raycast.h`), proximity chat, UltimateAntiCheat integration, crash log | Server tick loop, server-owned movement and physics, prediction and correction, room scheduler |
| 3. Real scripting language | Partly | ~10% | KlyroScript command set with limits (`KlyroScript.*`), unit tests (`client/tests/klyro_script_test.cpp`), script docs in `README.md` | Full Lua-style language, sandbox, server and client scripts, data stores, debugger |
| 4. Studio depth | Partly | ~25% | Parts, spawns, hazards, multi-select, grid snap, materials, textures, prefabs, undo/redo (`StudioEditor.h`, `StudioHistory.*`), local and cloud projects (`StudioProject.*`), play test, Studio docs in `README.md` | Terrain, mesh import, solid modeling, animation editor, GUI editor, Team Create, version history, plugins |
| 5. Platforms | Partly | ~5% | Windows desktop client with OpenGL, first-person controls, UI pages, welcome intro (`WelcomeAnimation.h`), settings, auth session store | Web player, macOS, Linux, phone apps, controller and touch input, voice chat |
| 6. Economy and real money | Partly | ~10% | Coins, play rewards, marketplace catalog and UI (`MarketPlace.h`), game passes (speed, jump), avatar color | Ledger, paid currency, real checkout, payouts, UGC marketplace, fraud tools |
| 7. Discovery and growth | Not started | ~0% | No recommendation, search, or creator analytics. The admin console exists but is not a creator dashboard | Recommendation, search, creator analytics, dashboard, ads, localization |
| 8. Trust, safety, compliance | Partly | ~30% | Reports, moderation, sanctions, bans, Klyro Captcha (`Captcha*`), bot detection (`AgentIdentity.*`), AI detections (`AiDetections.*`), edge sensor (`EdgeSensor.*`), decoys (`Decoys.*`), response actions and WAF (`ResponseActions.*`), admin console, docs in `docs/` | Age checks, chat filter for young players, appeals, two-factor sign-in, data export and delete, independent audit, legal review |
| 9. Reliability and release | Partly | ~10% | 4 client unit tests (`client/tests/`), Studio and combat tests, smoke test scripts, crash log, self-update, release workflow | Staging, load tests, client and server integration tests, service targets, staged rollouts, rollback |
| 10. Rendering, avatars, audio | Partly | ~15% | Shaders (`Shader.*`), textures (`Texture.*`), materials (`Material.*`), shadow map (`ShadowMap.*`), sky (`Sky.*`), models and meshes (`Model.*`, `Mesh.*`), HUD and UI kit (`Hud.h`, `UiKit.h`) | Physically based rendering, rigged avatars, clothing, 3D sound, animation, quality presets |
| 11. Remaining product areas | Partly | ~5% | API keys with scopes (`docs/api-keys.md`), roles and permissions (`Roles.*`), admin console, client settings (`ClientSettings.*`), crash log | Accessibility, membership, multi-place games, global data, creator APIs, events, notifications, parental controls, copyright, support, cost plan |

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
| Client UI and intro | `client/src/UI/` | 5, 11 |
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

First public creator beta: after M3, M7, and the launch-marked items in M10. Full public launch: after M5, M7, M8, and M10.

---

## Phase 1: Make the core solid

**Goal:** The backend can run on more than one machine and survive a restart.

### Work items
- Move storage from SQLite to a database server that handles many writers
  (for example PostgreSQL). Write migrations with a rollback path.
- Split the backend into services with clear owners: accounts, games, assets,
  chat, real-time, economy, admin. Keep one public API gateway in front.
- Replace Server-Sent Events for live room updates with a two-way transport:
  WebSocket over TCP first, then UDP for position on noisy networks.
- Move uploaded assets to object storage behind a CDN (a content delivery
  network). The backend issues signed upload and download links.
- Run more than one backend instance behind a load balancer. Store sessions in
  shared storage, not in process memory.
- Use a shared queue (for example Redis or a message queue) for room events so
  any instance can serve any room.
- Add staging and production environments, automated deploys, database
  backups with restore tests, and log and metric collection.
- Write the first load test: many rooms, many players per room, messages per
  second.

### Done when
- A second backend instance can start and serve traffic with no lost state.
- A restore from backup is tested and timed.
- The load test shows the target number of players per room and rooms per node.
- No request path needs the local disk.

### Risks
- Data migration bugs. Mitigate with a dual-write period and row counts.
- Hidden single-process assumptions in the C++ backend. Find them with a code
  audit before the split.

---

## Phase 2: Server-authoritative game servers

**Goal:** The server runs the game. Clients send input. Cheating becomes hard.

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

---

## Phase 3: A real scripting language

**Goal:** Creators can write real games, not just small command lists.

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

---

## Phase 4: Studio depth

**Goal:** A creator can build a real 3D game in Studio without outside tools.

### Work items
- Terrain: sculpt, paint, water, and height maps.
- Mesh import (glTF and FBX). Validate files, limit size, and compress them.
- Solid modeling: union, subtract, and intersect simple shapes.
- A rig and animation standard. Add an animation editor with keyframes and
  looping.
- A GUI editor for in-game screens: frames, text, buttons, images, and layout
  rules, connected to scripts.
- Team Create: several editors in one place at the same time, with locking
  on selected parts, presence cursors, and version history.
- Version history with restore for every place.
- Plugins with a permission prompt, and a shared asset library.
- Multi-player local play test: spawn fake players to test scripts.
- Performance tools in Studio: triangle count, draw calls, texture memory,
  and a script profiler.

### Done when
- A creator builds and publishes a two-player game with terrain, a mesh, an
  animated object, a GUI, and a script, without leaving Studio.
- Two people edit the same place at the same time and see each other's edits.
- Any past version can be restored in under a minute.

### Risks
- Real-time collaborative editing is hard. Start with part-level locking.
- File formats. Publish and version the project format early.

---

## Phase 5: Web, mobile, and other platforms

**Goal:** Players can join from any common device with one account.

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

---

## Phase 6: Economy and real money

**Goal:** Players can buy things with real money, and creators can earn.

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

---

## Phase 7: Discovery and creator growth

**Goal:** Players find good games. Creators see how their games do.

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

---

## Phase 8: Trust, safety, and compliance

**Goal:** The platform can host public user content and pass a launch review.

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

---

## Phase 9: Reliability, testing, and release

**Goal:** Changes ship safely and the service stays up.

This phase runs from M1 and must be complete before public launch.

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

---

## Phase 10: Rendering, avatars, audio, and performance

**Goal:** The look and feel match a modern platform, on weak hardware too.

This phase runs in parallel from M2.

### Work items
- Physically based rendering (materials that react to light in a realistic
  way), better shadows, and post effects with quality presets.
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

---

## Phase 11: Remaining product areas

**Goal:** Fill the Roblox-style features that are not part of the core path.
This phase starts at M3. Items marked **[launch]** must be done before public
launch.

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

### What to cut for a smaller scope

If the team is smaller or the date is fixed, cut in this order:
1. Phase 10 extras: post effects, advanced lighting, and inverse kinematics.
2. Phase 11 without [launch]: subscriptions, live events, badges, creator
   platform APIs.
3. Phase 7 ads and creator rewards.
4. Phase 6 mobile in-app purchase (keep web checkout only).
5. Phase 5: web player first, phone apps later.

Do not cut Phase 2 (server authority) or the Phase 8 [launch] items.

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
