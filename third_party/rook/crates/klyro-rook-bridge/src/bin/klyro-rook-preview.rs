//! Test tool: render a Klyro sample scene with Rook's renderer to a PNG.
//!
//! Usage: `klyro-rook-preview [output.png] [width] [height]`
//!
//! The sample scene has Rook's ground, two Klyro blocks and two Rook R6
//! avatars (one running, one jumping). Needs a GPU adapter.

use std::process::ExitCode;

use klyro_rook_bridge as bridge;

fn main() -> ExitCode {
    let mut args = std::env::args().skip(1);
    let output = args.next().unwrap_or_else(|| "klyro-rook-preview.png".to_owned());
    let width: u32 = args.next().and_then(|a| a.parse().ok()).unwrap_or(960);
    let height: u32 = args.next().and_then(|a| a.parse().ok()).unwrap_or(540);

    let renderer = bridge::klyro_rook_renderer_create();
    if renderer.is_null() {
        eprintln!("No Rook renderer: no GPU adapter is available.");
        return ExitCode::from(2);
    }

    let (blocks, avatars) = {
        let c = |x, y, z| bridge::KlyroRookVec3 { x, y, z };
        (
            vec![
                bridge::KlyroRookBlock {
                    position: c(0.0, 0.5, 0.0),
                    size: c(8.0, 1.0, 8.0),
                    rotation_degrees: c(0.0, 0.0, 0.0),
                    color: c(0.2, 0.7, 0.4),
                    alpha: 1.0,
                    material: 2,
                    shape: 0,
                },
                bridge::KlyroRookBlock {
                    position: c(5.0, 1.0, -2.0),
                    size: c(1.0, 1.0, 1.0),
                    rotation_degrees: c(0.0, 0.0, 0.0),
                    color: c(0.95, 0.3, 0.25),
                    alpha: 1.0,
                    material: 0,
                    shape: 1,
                },
            ],
            vec![
                bridge::KlyroRookAvatar {
                    feet: c(-1.5, 1.0, 0.0),
                    yaw: 0.4,
                    shirt: c(0.12, 0.38, 0.88),
                    pants: c(0.22, 0.45, 0.24),
                    skin: c(0.96, 0.78, 0.16),
                    walk_phase: 0.8,
                    walk_amount: 0.8,
                    air_amount: 0.0,
                    head_alpha: 1.0,
                },
                bridge::KlyroRookAvatar {
                    feet: c(2.5, 1.0, 1.0),
                    yaw: -0.5,
                    shirt: c(0.58, 0.30, 0.82),
                    pants: c(0.22, 0.45, 0.24),
                    skin: c(0.96, 0.78, 0.16),
                    walk_phase: 0.0,
                    walk_amount: 0.0,
                    air_amount: 1.0,
                    head_alpha: 1.0,
                },
            ],
        )
    };

    let c = |x, y, z| bridge::KlyroRookVec3 { x, y, z };
    let ok = bridge::klyro_rook_renderer_render(
        renderer,
        width as i32,
        height as i32,
        c(0.0, 2.6, 9.0),
        c(0.0, 1.8, 0.0),
        70.0,
        1.0,
        blocks.as_ptr(),
        blocks.len() as i32,
        avatars.as_ptr(),
        avatars.len() as i32,
    );
    if ok == 0 {
        let message = bridge::klyro_rook_last_error();
        let text = if message.is_null() {
            "unknown error".to_owned()
        } else {
            unsafe { std::ffi::CStr::from_ptr(message) }.to_string_lossy().into_owned()
        };
        eprintln!("Rook render failed: {text}");
        bridge::klyro_rook_renderer_destroy(renderer);
        return ExitCode::from(1);
    }

    let (mut w, mut h) = (0, 0);
    let pixels = bridge::klyro_rook_renderer_pixels(renderer, &raw mut w, &raw mut h);
    if pixels.is_null() {
        eprintln!("Rook render produced no pixels.");
        bridge::klyro_rook_renderer_destroy(renderer);
        return ExitCode::from(1);
    }
    let len = (w as usize) * (h as usize) * 4;
    let rgba = unsafe { std::slice::from_raw_parts(pixels, len) }.to_vec();
    bridge::klyro_rook_renderer_destroy(renderer);

    match image::save_buffer(&output, &rgba, w.cast_unsigned(), h.cast_unsigned(), image::ExtendedColorType::Rgba8) {
        Ok(()) => {
            println!("Wrote {output} ({w}x{h}) with Rook's renderer.");
            ExitCode::SUCCESS
        }
        Err(error) => {
            eprintln!("Could not write {output}: {error}");
            ExitCode::from(1)
        }
    }
}
