//! C ABI bridge: Klyro's C++ client renders its world and characters with
//! Rook's wgpu renderer (`rook-render`) and Rook's R6 rig (`r6`).

use std::cell::RefCell;
use std::ffi::{CString, c_char, c_int};
use std::sync::Mutex;

use glam::{Mat3, Vec3};
use rook_render::{Camera, DrawShape, Lighting, PartInstance, Renderer, Scene};
use rook_types::{Material, MaterialSet, PartShape};

pub mod r6;

use r6::{AVATAR_SCALE, Avatar, R6_HEIGHT, R6_PARTS};

/// Klyro's sun direction (towards the sun), matching the old OpenGL client.
const SUN_DIRECTION: Vec3 = Vec3::new(-0.45, 0.36, -0.82);
/// Ground half-size in Klyro world units.
const GROUND_HALF_SIZE: f32 = 300.0;

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct KlyroRookVec3 {
    pub x: f32,
    pub y: f32,
    pub z: f32,
}

impl From<KlyroRookVec3> for Vec3 {
    fn from(v: KlyroRookVec3) -> Self {
        Self::new(v.x, v.y, v.z)
    }
}

#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct KlyroRookBlock {
    pub position: KlyroRookVec3,
    pub size: KlyroRookVec3,
    pub rotation_degrees: KlyroRookVec3,
    pub color: KlyroRookVec3,
    pub alpha: f32,
    pub material: c_int,
    pub shape: c_int,
}

#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct KlyroRookAvatar {
    pub feet: KlyroRookVec3,
    pub yaw: f32,
    pub shirt: KlyroRookVec3,
    pub pants: KlyroRookVec3,
    pub skin: KlyroRookVec3,
    pub walk_phase: f32,
    pub walk_amount: f32,
    pub air_amount: f32,
    pub head_alpha: f32,
}

#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct KlyroRookR6Part {
    pub name: *const c_char,
    pub size: KlyroRookVec3,
    pub offset: KlyroRookVec3,
}

/// Last error message from the bridge, as a C string.
static LAST_ERROR: Mutex<Option<CString>> = Mutex::new(None);

fn set_error(message: impl Into<String>) {
    let text = message.into().replace('\0', " ");
    if let Ok(mut slot) = LAST_ERROR.lock() {
        *slot = CString::new(text).ok();
    }
}

fn clear_error() {
    if let Ok(mut slot) = LAST_ERROR.lock() {
        *slot = None;
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn klyro_rook_abi_version() -> c_int {
    1
}

#[unsafe(no_mangle)]
pub extern "C" fn klyro_rook_r6_part_count() -> c_int {
    R6_PARTS.len() as c_int
}

#[unsafe(no_mangle)]
pub extern "C" fn klyro_rook_r6_part_name(index: c_int) -> *const c_char {
    // Static, NUL-terminated names.
    const NAMES: [&[u8]; 6] = [
        b"Head\0",
        b"Torso\0",
        b"Left Arm\0",
        b"Right Arm\0",
        b"Left Leg\0",
        b"Right Leg\0",
    ];
    let Ok(i) = usize::try_from(index) else {
        return std::ptr::null();
    };
    NAMES.get(i).map_or(std::ptr::null(), |n| n.as_ptr().cast())
}

#[unsafe(no_mangle)]
pub extern "C" fn klyro_rook_r6_part_info(
    index: c_int,
    size: *mut KlyroRookVec3,
    offset: *mut KlyroRookVec3,
) -> c_int {
    let Ok(i) = usize::try_from(index) else {
        return 0;
    };
    let Some(part) = R6_PARTS.get(i) else {
        return 0;
    };
    let to_vec = |v: [f32; 3]| KlyroRookVec3 { x: v[0], y: v[1], z: v[2] };
    if !size.is_null() {
        // SAFETY: the caller passed a valid out-pointer.
        unsafe { *size = to_vec(part.size) };
    }
    if !offset.is_null() {
        // SAFETY: the caller passed a valid out-pointer.
        unsafe { *offset = to_vec(part.offset) };
    }
    1
}

#[unsafe(no_mangle)]
pub extern "C" fn klyro_rook_r6_height() -> f32 {
    R6_HEIGHT
}

#[unsafe(no_mangle)]
pub extern "C" fn klyro_rook_last_error() -> *const c_char {
    static NONE: &[u8] = b"\0";
    let Ok(slot) = LAST_ERROR.lock() else {
        return NONE.as_ptr().cast();
    };
    match slot.as_ref() {
        Some(text) => text.as_ptr(),
        None => std::ptr::null(),
    }
}

/// Offscreen Rook renderer and the last frame it read back.
pub struct KlyroRookRenderer {
    renderer: RefCell<Renderer>,
    frame: RefCell<Frame>,
}

struct Frame {
    width: i32,
    height: i32,
    pixels: Vec<u8>,
}

#[must_use]
fn material_of(code: c_int) -> Material {
    match code {
        1 => Material::Metal,
        2 => Material::Neon,
        3 => Material::Rubber,
        4 => Material::Wood,
        5 => Material::Slate,
        6 => Material::Glass,
        _ => Material::SmoothPlastic,
    }
}

#[must_use]
fn shape_of(code: c_int) -> PartShape {
    match code {
        1 => PartShape::Ball,
        2 => PartShape::Cylinder,
        3 => PartShape::Wedge,
        _ => PartShape::Block,
    }
}

/// Build the Rook scene for one frame: ground, Klyro blocks and R6 avatars.
fn build_scene(blocks: &[KlyroRookBlock], avatars: &[Avatar]) -> Scene {
    let mut parts = Vec::with_capacity(blocks.len() + avatars.len() * R6_PARTS.len() + 1);

    // Ground plane, as the old OpenGL client drew it.
    let mut ground = PartInstance::plain(
        DrawShape::Part(PartShape::Block),
        Vec3::new(0.0, -0.5, 0.0),
        Mat3::IDENTITY,
        Vec3::new(GROUND_HALF_SIZE * 2.0, 1.0, GROUND_HALF_SIZE * 2.0),
    );
    ground.color = [0.40, 0.55, 0.30];
    ground.material = Material::Grass;
    parts.push(ground);

    for block in blocks {
        let size = block.size.into();
        let mut part = PartInstance::plain(
            DrawShape::Part(shape_of(block.shape)),
            block.position.into(),
            euler_degrees(block.rotation_degrees),
            size,
        );
        part.color = [block.color.x, block.color.y, block.color.z];
        part.transparency = (1.0 - block.alpha).clamp(0.0, 1.0);
        part.material = material_of(block.material);
        part.material_set = MaterialSet::Legacy;
        parts.push(part);
    }

    for avatar in avatars {
        avatar.append_parts(&mut parts);
    }

    Scene {
        parts,
        lighting: Lighting {
            sun_direction: SUN_DIRECTION.normalize(),
            ambient: [0.54, 0.58, 0.74],
            outdoor_ambient: [0.54, 0.58, 0.74],
            sun_color: [1.0, 0.84, 0.52],
            // Rook's plain sky is one flat color: `sky_horizon`. Keep the
            // fog the same color so distant ground blends into the sky.
            fog_color: [0.45, 0.63, 0.90],
            fog_start: 200.0,
            fog_end: 900.0,
            sky_top: [0.24, 0.45, 0.82],
            sky_horizon: [0.45, 0.63, 0.90],
            sky_bottom: [0.45, 0.63, 0.90],
            global_shadows: true,
            prioritize_quality: true,
            ..Lighting::default()
        },
        ..Scene::default()
    }
}

/// Klyro Studio rotation: degrees around X, then Y, then Z (extrinsic XYZ).
fn euler_degrees(degrees: KlyroRookVec3) -> Mat3 {
    let rx = Mat3::from_rotation_x(degrees.x.to_radians());
    let ry = Mat3::from_rotation_y(degrees.y.to_radians());
    let rz = Mat3::from_rotation_z(degrees.z.to_radians());
    rz * ry * rx
}

#[must_use]
fn avatar_from_c(avatar: &KlyroRookAvatar) -> Avatar {
    Avatar {
        feet: avatar.feet.into(),
        yaw: avatar.yaw,
        shirt: [avatar.shirt.x, avatar.shirt.y, avatar.shirt.z],
        pants: [avatar.pants.x, avatar.pants.y, avatar.pants.z],
        skin: [avatar.skin.x, avatar.skin.y, avatar.skin.z],
        walk_phase: avatar.walk_phase,
        walk_amount: avatar.walk_amount,
        air_amount: avatar.air_amount,
        head_alpha: avatar.head_alpha,
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn klyro_rook_renderer_create() -> *mut KlyroRookRenderer {
    clear_error();
    // Rook's portable crates ask the process's platform for files, threads
    // and workers; install the desktop one once per process.
    let _ = rook_platform::install(rook_platform::Platform::native());
    match Renderer::headless() {
        Ok(renderer) => Box::into_raw(Box::new(KlyroRookRenderer {
            renderer: RefCell::new(renderer),
            frame: RefCell::new(Frame { width: 0, height: 0, pixels: Vec::new() }),
        })),
        Err(error) => {
            set_error(format!("Rook renderer unavailable: {error}"));
            std::ptr::null_mut()
        }
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn klyro_rook_renderer_destroy(renderer: *mut KlyroRookRenderer) {
    if !renderer.is_null() {
        // SAFETY: the pointer came from `klyro_rook_renderer_create`.
        drop(unsafe { Box::from_raw(renderer) });
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn klyro_rook_renderer_render(
    renderer: *mut KlyroRookRenderer,
    width: c_int,
    height: c_int,
    camera_position: KlyroRookVec3,
    camera_target: KlyroRookVec3,
    fov_y_degrees: f32,
    time_seconds: f32,
    blocks: *const KlyroRookBlock,
    block_count: c_int,
    avatars: *const KlyroRookAvatar,
    avatar_count: c_int,
) -> c_int {
    clear_error();
    if renderer.is_null() {
        set_error("null renderer");
        return 0;
    }
    if width <= 0 || height <= 0 || width > 8192 || height > 8192 {
        set_error(format!("invalid frame size {width}x{height}"));
        return 0;
    }
    let (Ok(block_count), Ok(avatar_count)) =
        (usize::try_from(block_count), usize::try_from(avatar_count))
    else {
        set_error("negative block or avatar count");
        return 0;
    };
    if block_count > 0 && blocks.is_null() {
        set_error("null block array");
        return 0;
    }
    if avatar_count > 0 && avatars.is_null() {
        set_error("null avatar array");
        return 0;
    }

    // SAFETY: the caller guarantees the arrays hold the given counts.
    let block_slice = if block_count == 0 {
        &[][..]
    } else {
        unsafe { std::slice::from_raw_parts(blocks, block_count) }
    };
    // SAFETY: same for the avatar array.
    let avatar_slice = if avatar_count == 0 {
        &[][..]
    } else {
        unsafe { std::slice::from_raw_parts(avatars, avatar_count) }
    };
    let avatars: Vec<Avatar> = avatar_slice.iter().map(avatar_from_c).collect();

    let scene = build_scene(block_slice, &avatars);
    let mut camera = Camera::look_at(camera_position.into(), camera_target.into());
    camera.fov_y = fov_y_degrees.clamp(1.0, 179.0);

    // SAFETY: the renderer pointer is valid for the duration of this call.
    let holder = unsafe { &*renderer };
    let Ok(mut gpu) = holder.renderer.try_borrow_mut() else {
        set_error("renderer is already rendering");
        return 0;
    };
    gpu.set_time(time_seconds.max(0.0));
    gpu.set_scene(&scene);
    gpu.finish_uploads();
    let pixels = match gpu.render_to_image(width.cast_unsigned(), height.cast_unsigned(), &camera) {
        Ok(pixels) => pixels,
        Err(error) => {
            set_error(format!("Rook render failed: {error}"));
            return 0;
        }
    };
    drop(gpu);
    let Ok(mut frame) = holder.frame.try_borrow_mut() else {
        set_error("frame is busy");
        return 0;
    };
    frame.width = width;
    frame.height = height;
    frame.pixels = pixels;
    1
}

#[unsafe(no_mangle)]
pub extern "C" fn klyro_rook_renderer_pixels(
    renderer: *mut KlyroRookRenderer,
    width: *mut c_int,
    height: *mut c_int,
) -> *const u8 {
    if renderer.is_null() {
        return std::ptr::null();
    }
    // SAFETY: the pointer came from `klyro_rook_renderer_create`.
    let holder = unsafe { &*renderer };
    let Ok(frame) = holder.frame.try_borrow() else {
        return std::ptr::null();
    };
    if frame.pixels.is_empty() {
        return std::ptr::null();
    }
    if !width.is_null() {
        // SAFETY: the caller passed a valid out-pointer.
        unsafe { *width = frame.width };
    }
    if !height.is_null() {
        // SAFETY: the caller passed a valid out-pointer.
        unsafe { *height = frame.height };
    }
    frame.pixels.as_ptr()
}

/// Name of a part from the C rig table, for tests and the preview tool.
#[must_use]
pub fn r6_part_names() -> [&'static str; 6] {
    [
        R6_PARTS[0].name,
        R6_PARTS[1].name,
        R6_PARTS[2].name,
        R6_PARTS[3].name,
        R6_PARTS[4].name,
        R6_PARTS[5].name,
    ]
}

/// Avatar scale used for the R6 rig, exposed for tests.
#[must_use]
pub fn avatar_scale() -> f32 {
    AVATAR_SCALE
}

/// Sample scene shared by the preview tool's twin in tests.
#[cfg(test)]
fn example_scene() -> (Vec<KlyroRookBlock>, Vec<KlyroRookAvatar>) {
    let c = |x, y, z| KlyroRookVec3 { x, y, z };
    let blocks = vec![
        KlyroRookBlock {
            position: c(0.0, 0.5, 0.0),
            size: c(8.0, 1.0, 8.0),
            rotation_degrees: c(0.0, 0.0, 0.0),
            color: c(0.2, 0.7, 0.4),
            alpha: 1.0,
            material: 2,
            shape: 0,
        },
        KlyroRookBlock {
            position: c(5.0, 1.0, -2.0),
            size: c(1.0, 1.0, 1.0),
            rotation_degrees: c(0.0, 0.0, 0.0),
            color: c(0.95, 0.3, 0.25),
            alpha: 1.0,
            material: 0,
            shape: 1,
        },
    ];
    let avatars = vec![
        KlyroRookAvatar {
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
        KlyroRookAvatar {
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
    ];
    (blocks, avatars)
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::ffi::CStr;
    use rook_render::Layer;

    #[test]
    fn abi_version_and_errors() {
        assert_eq!(klyro_rook_abi_version(), 1);
        clear_error();
        assert!(klyro_rook_last_error().is_null());
        set_error("boom");
        let message = unsafe { CStr::from_ptr(klyro_rook_last_error()) };
        assert_eq!(message.to_str().unwrap(), "boom");
        clear_error();
        assert_eq!(klyro_rook_r6_part_count(), 6);
        assert_eq!(klyro_rook_r6_height(), 5.0);
        assert!(r6_part_names().contains(&"Head"));
    }

    #[test]
    fn null_arguments_are_rejected() {
        assert_eq!(klyro_rook_renderer_render(std::ptr::null_mut(), 64, 64, KlyroRookVec3::default(), KlyroRookVec3::default(), 70.0, 0.0, std::ptr::null(), 0, std::ptr::null(), 0), 0);
        let message = unsafe { CStr::from_ptr(klyro_rook_last_error()) };
        assert_eq!(message.to_str().unwrap(), "null renderer");
        assert!(klyro_rook_renderer_pixels(std::ptr::null_mut(), std::ptr::null_mut(), std::ptr::null_mut()).is_null());
    }

    #[test]
    fn scene_has_ground_blocks_and_r6_avatars() {
        let (blocks, avatars) = example_scene();
        let converted: Vec<Avatar> = avatars.iter().map(avatar_from_c).collect();
        let scene = build_scene(&blocks, &converted);
        assert_eq!(scene.parts.len(), 1 + blocks.len() + avatars.len() * R6_PARTS.len());
        assert!(scene.lighting.global_shadows);
        // The glowing platform uses Rook's Neon material.
        assert_eq!(scene.parts[1].material, Material::Neon);
        // The second block is a Rook Ball.
        assert!(matches!(scene.parts[2].shape, DrawShape::Part(PartShape::Ball)));
        // Every avatar part draws in the workspace.
        assert!(scene.parts.iter().all(|p| p.layer == Layer::Base));
        assert!((avatar_scale() - 0.36).abs() < 1e-6);
    }

    #[test]
    fn offscreen_render_smoke() {
        // Needs a GPU adapter; skip on machines without one.
        let renderer = klyro_rook_renderer_create();
        if renderer.is_null() {
            return;
        }
        let (blocks, avatars) = example_scene();
        let c = |x, y, z| KlyroRookVec3 { x, y, z };
        let ok = klyro_rook_renderer_render(
            renderer, 64, 48, c(0.0, 2.6, 9.0), c(0.0, 1.8, 0.0), 70.0, 1.0,
            blocks.as_ptr(), blocks.len() as c_int,
            avatars.as_ptr(), avatars.len() as c_int,
        );
        assert_eq!(ok, 1);
        let (mut w, mut h) = (0, 0);
        let pixels = klyro_rook_renderer_pixels(renderer, &raw mut w, &raw mut h);
        assert!(!pixels.is_null());
        assert_eq!((w, h), (64, 48));
        let len = (w * h * 4) as usize;
        let image = unsafe { std::slice::from_raw_parts(pixels, len) };
        // Not all one color: something was drawn.
        let first = &image[..4];
        assert!(image.chunks_exact(4).any(|p| p != first));
        klyro_rook_renderer_destroy(renderer);
    }
}
