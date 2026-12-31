# Rook in Klyro (test branch)

This folder is a vendored copy of [AsyncFinn/rook](https://github.com/AsyncFinn/rook)
(Apache-2.0, see `LICENSE` and `NOTICE`). On the `test/rook-engine` branch it
replaces the Klyro client's OpenGL 3D renderer and box character.

## What Rook replaces

- **Rendering engine**: `rook-render` (wgpu) draws the ground, Klyro Studio
  parts, and in-game blocks. The C++ client still uses OpenGL for the 2D HUD
  and window only.
- **Characters**: Rook's R6 rig (`crates/rook-lua/src/api/methods/characters/rigs.rs`,
  `R6_PARTS` and `R6_JOINTS`) draws every avatar. The C++ `Character` class now
  only tracks facing yaw, run cycle, and airborne blend.

## The bridge

`crates/klyro-rook-bridge` is a new workspace member. It exposes a C ABI in
`include/rook_bridge.h` (copied to `client/src/Rendering/rook_bridge.h`):

- `klyro_rook_renderer_create` / `_destroy` — offscreen wgpu renderer
  (`Renderer::headless()`). Returns NULL when no GPU adapter exists.
- `klyro_rook_renderer_render` — builds a Rook `Scene` (ground, blocks, R6
  avatars) and renders one frame to RGBA8 with Rook's `render_to_image`.
- `klyro_rook_r6_part_*` — Rook's R6 part names, sizes, and offsets.

The C++ side (`client/src/Rendering/RookRenderer.h/.cpp`) uploads the RGBA
frame to an OpenGL texture and blits it into the window. It is called for the
in-game world, the Studio editor viewport, and the Avatar page preview.

## Build

`client/CMakeLists.txt` runs `cargo build -p klyro-rook-bridge --lib` and links
the static library. This needs Rust 1.97.1 or later and `cargo` on `PATH`.

## Test

```sh
# Unit tests (R6 rig, scene build, ABI errors). The offscreen render test
# runs when a GPU adapter is available and skips otherwise.
cargo test --manifest-path third_party/rook/Cargo.toml -p klyro-rook-bridge

# Render a sample world with two R6 avatars to a PNG.
cargo run --manifest-path third_party/rook/Cargo.toml -p klyro-rook-bridge \
  --bin klyro-rook-preview -- preview.png 960 540
```

On Linux without a GPU, Mesa's software Vulkan driver (lavapipe) works:
install `mesa-vulkan-drivers` and set `VK_ICD_FILENAMES` to `lvp_icd.x86_64.json`
(and `WGPU_BACKEND=vulkan`).
