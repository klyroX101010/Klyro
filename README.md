# Klyro

A C++20 Roblox-style platform with a REST backend and an OpenGL desktop client.

## Features

- User registration and secure token-based login
- User profiles and admin roles
- Game creation, discovery, visits, and server assignment
- Shared server-backed game rooms with live multiplayer avatar presence
- Asset moderation, inventory, purchasing, and balances
- Friend requests and friendships
- Groups and membership
- Direct/group chat messages
- Moderation reports and admin resolution
- Admin-reviewed anti-cheat event reports with auditable warnings, chat/game restrictions, and bans
- Worker-compatible local C++ and Cloudflare Worker REST APIs
- SQLite persistence
- OpenGL 3D desktop client with first-person controls
- Integrated Studio editor for scene parts, transforms, local/cloud projects, and play-testing
- KlyroScript, a bounded Lua-inspired language for building and changing scene parts
- Roblox-style Klyro homepage with navigation, sidebar, recommended game cards, and click-to-launch games
- Interactive desktop pages for messaging, friends, avatar colors, inventory and groups
- Account system with login, signup, logout, profile, inventory, friends, groups, messages, economy, and game discovery API support
- Windows sign-in sessions are encrypted with DPAPI and restored on the next launch
- Calibri-compatible Carlito UI font bundled with the desktop client
- Windows builds launch directly into the GUI without a command prompt window
- Windows artifacts include a portable folder and a native, self-contained `Klyro-Setup.exe` installer
- Installed Windows clients check GitHub Releases at startup and show a branded progress window while downloading updates
- Every push to `main` or `master` builds and publishes a versioned Windows release; matching `vX.Y.Z` tags can also publish releases
- CMake builds for the backend and Windows client

## Build

### Backend

Requires CMake, a C++20 compiler, SQLite3, OpenSSL, cpp-httplib, and nlohmann-json.

```bash
cmake -S server -B build/server -DCMAKE_BUILD_TYPE=Release
cmake --build build/server -j
./build/server/klyro-backend --host 0.0.0.0 --port 8080 \
  --database data/klyro.sqlite --asset-directory data/assets
```

For device-ID reports, configure `DEVICE_ID_HMAC_SECRET` with a private random
value of 32-4096 characters. The client sends identifiers only over HTTPS, so
local testing of this feature requires running the backend with TLS.

### Windows client

The client uses the deployed API at `https://klyro.lineddots.workers.dev` by default. To use a local backend during development, set `KLYRO_API_URL` before launching:

```powershell
$env:KLYRO_API_URL="http://127.0.0.1:8080"
.\build\client\klyro-client.exe
```

64-bit MSVC builds include the bundled UltimateAntiCheat library. Other
client toolchains omit it. Windows build output includes the UAC source, license,
and bundled detection lists alongside the executable.

Install CMake, Visual C++, and vcpkg. With vcpkg as an environment-wide toolchain:

```powershell
vcpkg install glfw3:x64-windows-static glm:x64-windows-static cgltf:x64-windows-static stb:x64-windows-static 'cpp-httplib[openssl,brotli]:x64-windows-static' nlohmann-json:x64-windows-static openssl:x64-windows-static
cmake -S client -B build/client `
  -G "NMake Makefiles" `
  -DCMAKE_BUILD_TYPE=Release `
  -DVCPKG_TARGET_TRIPLET=x64-windows-static `
  -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded `
  -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake
cmake --build build/client --config Release
.\build\client\klyro-client.exe
```

The Windows CMake build also produces `build/client/Klyro-Setup.exe`, a native Klyro installer that embeds the client and its assets. It offers a selectable install location, optional shortcuts, per-user installation, and an uninstall entry without an external installer framework.

The client loads assets from `client/assets`. Create that directory and add the expected `Shaders`, `Models`, and `Textures` folders when running custom assets.

## API

| Area | Methods |
|---|---|
| Health/docs | `GET /health`, `GET /api/v1` |
| Authentication | `POST /api/v1/auth/signup`, `POST /api/v1/auth/login`, `POST /api/v1/auth/logout`, `POST /api/v1/auth/logout-all`, `POST /api/v1/auth/change-password` |
| Users | `GET /api/v1/users`, `GET/PATCH /api/v1/users/:id`, `GET /api/v1/users/me` |
| Games | `GET/POST /api/v1/games`, `GET/PATCH/DELETE /api/v1/games/:id`, `POST /api/v1/games/:id/visit`, `POST /api/v1/games/:id/join`, `POST /api/v1/games/:id/sync`, `POST /api/v1/games/:id/leave` |
| Studio projects | `GET/PUT /api/v1/games/:id/project` |
| Assets | `GET/POST /api/v1/assets`, `POST /api/v1/assets/:id/upload`, `POST /api/v1/assets/:id/purchase`, `GET /assets/:key` |
| Friends | `GET /api/v1/friends`, `GET /api/v1/friends/requests`, `POST /api/v1/friends/:id`, `POST /api/v1/friends/:id/accept` |
| Groups | `GET/POST /api/v1/groups`, `POST /api/v1/groups/:id/join` |
| Messages | `GET/POST /api/v1/messages` |
| Economy | `GET /api/v1/economy` |
| Moderation | `POST /api/v1/reports`, `GET /api/v1/admin/reports`, `POST /api/v1/admin/reports/resolve` |
| Anti-cheat | `POST /api/v1/anticheat/events`, `POST /api/v1/anticheat/device-id`, `GET /api/v1/admin/anticheat/events`, `GET /api/v1/admin/anticheat/devices`, `POST /api/v1/admin/anticheat/events/:id/review` |
| Sanctions | `GET /api/v1/moderation/me`, `GET/POST /api/v1/admin/moderation/actions`, `POST /api/v1/admin/moderation/actions/:id/revoke` |

Anti-cheat event reports are client-submitted and treated as untrusted evidence; they do not
automatically sanction accounts. Admins can review or dismiss reports, then issue warnings,
chat restrictions, game-visit restrictions, or bans. Sanctions can be permanent or set with
`durationHours` (1-8760). Active bans revoke sessions and prevent login; chat/game restrictions
are enforced by their corresponding API endpoints.

Game listings and shared room membership/player presence are stored on the configured
server. Desktop clients exchange position and avatar updates through the room API; the
client still simulates movement and collision, so this is not an authoritative simulation
and does not provide server-verified movement-cheat detection. The Windows client submits
only generic UAC detection codes;
process names, PIDs, addresses, and evidence strings are not sent. The UAC TCP service,
runtime downloads, kernel driver, and administrator requirement remain disabled.

At protected-game launch, the client asks whether to report an optional device identifier.
UAC's identifier consists of the Windows account name and a system-volume serial number.
Only after explicit opt-in is the value sent to the configured API, and the client requires
HTTPS for this request. The server HMACs it with `DEVICE_ID_HMAC_SECRET` and persists only
the keyed hash; admins can view hashes at `GET /api/v1/admin/anticheat/devices`. Declining
still allows detection reports and does not block the game. The choice is kept only until
the client exits.

UAC's runtime prevention techniques activate on the first protected-game launch and
remain in effect until the client exits because the upstream changes cannot be safely
reversed; detection monitoring also remains active until exit. The upstream TLS
callback's thread-start patch remains disabled because it runs before game launch and
relies on an undocumented Windows stack offset.

From `server/worker`, apply the Cloudflare Worker migration with `npm run d1:migrate`
before deploying the new room endpoints. The local C++ backend creates its room-presence
table automatically.

The local C++ backend and Cloudflare Worker expose the same API routes and JSON contracts.
Their session table and new password hashes are compatible; the local backend migrates its
older session table on startup. Local asset uploads are stored under `data/assets` by
default; configure `--asset-directory` and `--asset-base-url` when deploying elsewhere.

UltimateAntiCheat by AlSch092 is included under AGPL-3.0 at the pinned revision documented
in [its integration notes](client/ThirdParty/UltimateAntiCheat/KLYRO_INTEGRATION.md).
The upstream source and license are retained in the client tree and included in Windows
build output. Preserve its attribution and license when redistributing; Klyro-specific
client source is available in this repository.

Anti-cheat event request:

```json
{
  "eventType": "suspicious_movement",
  "details": "Optional client-provided context",
  "gameId": 12
}
```

Admin sanctions use `POST /api/v1/admin/moderation/actions` with `targetUserId`, `action`
(`warning`, `chat_restriction`, `game_restriction`, or `ban`), and a required `reason`.
`durationHours` is optional; omit it or set it to `null` for a permanent action.
Review an event with `POST /api/v1/admin/anticheat/events/:id/review` and
`{"status":"confirmed"}` or `{"status":"dismissed"}`. Revoke a sanction with
`POST /api/v1/admin/moderation/actions/:id/revoke`.

Authenticated endpoints require:

```text
Authorization: Bearer <token>
```

Profile updates accept `avatarColor` values `blue`, `purple`, `green`, or `red`.

## Klyro Studio

Open **STUDIO** from the client sidebar to edit a project. The top-down X/Z scene
view supports adding and deleting parts, selecting and dragging them, and
adjusting position, size, Y rotation, and color in Properties. Explorer scrolls
through the scene parts. Project files are saved under
`Documents/KlyroStudio` as `.klyro.json` files. **PUBLISH** creates or updates a
server-hosted Studio game; **LOAD CLOUD** reloads its saved scene. Use **CREATE
> MY GAMES > EDIT** to open an owned published Studio project.

**PLAY TEST** runs a local preview until the project is published. For a
published project, it saves the current scene and starts a shared multiplayer
room. All players load the same saved scene and run its deterministic startup
script locally; the room service synchronizes player presence and positions,
not scene edits or authoritative physics.

KlyroScript has a deliberately small, non-Turing-complete command set. Scripts
run locally with statement, part-count, output, and input-size limits; they have
no filesystem, network, or operating-system access:

```text
print("Welcome")
part("Platform", 0, 0, 0, 8, 1, 8)
move("Platform", 2, 0, 0)
resize("Platform", 10, 1, 8)
rotate("Platform", 0, 15, 0)
color("Platform", 0.2, 0.7, 0.4)
```

`print` takes one string. `part` takes a name, position (x/y/z), and size
(x/y/z); `move`, `resize`, `rotate`, and `color` take a part name followed by
three numbers. Lines beginning with `--` are comments.

## Cloudflare Workers deployment

The primary deployment is now Cloudflare Workers with D1 SQLite and R2 object storage.

In Cloudflare, deploy this as a **Worker**, not as a Pages static-site project. For Workers Builds, set the build root directory to `server/worker`, leave the build command empty, and use `npm run deploy` as the deploy command. This ensures Wrangler discovers `wrangler.toml` and the Worker entry point.

If the build runs from the repository root instead, use this deploy command:

```bash
npx wrangler deploy --config server/worker/wrangler.toml
```

1. Install dependencies and authenticate (from `server/worker`):

```bash
cd server/worker
npm install
npx wrangler login
```

2. Create the Cloudflare resources and configure a private HMAC key:

```bash
npx wrangler d1 create klyro-db
npx wrangler r2 bucket create klyro-assets
npx wrangler secret put DEVICE_ID_HMAC_SECRET
```

Set the generated D1 `database_id` in `wrangler.toml` (replace `REPLACE_WITH_D1_DATABASE_ID`). Configure `ASSET_BASE_URL` to the public hostname used for the R2 bucket; `assets.example.com` is only a placeholder.
When prompted, enter a random secret between 32 and 4096 characters. Never put this value in
`wrangler.toml` or source control. Configure the same secret in the local backend's
`DEVICE_ID_HMAC_SECRET` environment variable when testing identifier reports locally.

3. Apply the database migration and deploy:

```bash
npx wrangler d1 migrations apply klyro-db --remote
npm run deploy
```

Apply pending migrations to existing databases before deploying releases that add migrations.
Studio project storage is introduced by migration `0006_game_projects.sql`; apply
it to the remote D1 database before deploying a Worker that serves Studio projects.
The local C++ backend creates its project table automatically on startup.

The desktop client defaults to the deployed Worker. Set `KLYRO_API_URL` before launch to override the API endpoint:

```powershell
$env:KLYRO_API_URL="https://klyro.lineddots.workers.dev"
.\klyro-client.exe
```

## Contributing and Community

- [Contributing guide](CONTRIBUTING.md)
- [Code of Conduct](CODE_OF_CONDUCT.md)
- [Security policy](SECURITY.md)
- [Accessibility statement](ACCESSIBILITY.md)
- [License](LICENSE)
