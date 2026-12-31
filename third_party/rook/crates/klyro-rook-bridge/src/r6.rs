//! Rook's R6 character rig, used to draw Klyro avatars with Rook's renderer.
//!
//! Part sizes and offsets are Rook's own R6 measurements from
//! `crates/rook-lua/src/api/methods/characters/rigs.rs` (`R6_PARTS`), in R6
//! studs with the torso center at the origin.

use glam::{Mat3, Vec3};
use rook_render::{DrawShape, PartInstance};
use rook_types::{Material, PartShape};

/// One part of Rook's R6 rig.
#[derive(Debug, Clone, Copy)]
pub struct R6Part {
    pub name: &'static str,
    pub size: [f32; 3],
    pub offset: [f32; 3],
}

/// Rook's `R6_PARTS`: Head, Torso, Left Arm, Right Arm, Left Leg, Right Leg.
pub const R6_PARTS: [R6Part; 6] = [
    R6Part { name: "Head", size: [2.0, 1.0, 1.0], offset: [0.0, 1.5, 0.0] },
    R6Part { name: "Torso", size: [2.0, 2.0, 1.0], offset: [0.0, 0.0, 0.0] },
    R6Part { name: "Left Arm", size: [1.0, 2.0, 1.0], offset: [-1.5, 0.0, 0.0] },
    R6Part { name: "Right Arm", size: [1.0, 2.0, 1.0], offset: [1.5, 0.0, 0.0] },
    R6Part { name: "Left Leg", size: [1.0, 2.0, 1.0], offset: [-0.5, -2.0, 0.0] },
    R6Part { name: "Right Leg", size: [1.0, 2.0, 1.0], offset: [0.5, -2.0, 0.0] },
];

/// Rook's R6 shoulder and hip joint frames (`R6_JOINTS`), torso-relative.
const SHOULDER_LEFT: Vec3 = Vec3::new(-1.0, 0.5, 0.0);
const SHOULDER_RIGHT: Vec3 = Vec3::new(1.0, 0.5, 0.0);
const HIP_LEFT: Vec3 = Vec3::new(-1.0, -1.0, 0.0);
const HIP_RIGHT: Vec3 = Vec3::new(1.0, -1.0, 0.0);

/// R6 height head top to foot bottom: 5 studs.
pub const R6_HEIGHT: f32 = 5.0;

/// Klyro player height in Klyro world units, so R6 avatars match the player.
pub const KLYRO_AVATAR_HEIGHT: f32 = 1.8;

/// Scale from R6 studs to Klyro world units.
pub const AVATAR_SCALE: f32 = KLYRO_AVATAR_HEIGHT / R6_HEIGHT;

/// What one avatar looks like this frame.
#[derive(Debug, Clone, Copy)]
pub struct Avatar {
    pub feet: Vec3,
    pub yaw: f32,
    pub shirt: [f32; 3],
    pub pants: [f32; 3],
    pub skin: [f32; 3],
    pub walk_phase: f32,
    pub walk_amount: f32,
    pub air_amount: f32,
    pub head_alpha: f32,
}

impl Default for Avatar {
    fn default() -> Self {
        Self {
            feet: Vec3::ZERO,
            yaw: 0.0,
            shirt: [0.12, 0.38, 0.88],
            pants: [0.22, 0.45, 0.24],
            skin: [0.96, 0.78, 0.16],
            walk_phase: 0.0,
            walk_amount: 0.0,
            air_amount: 0.0,
            head_alpha: 1.0,
        }
    }
}

impl Avatar {
    /// Append the six R6 parts of this avatar to `parts`.
    pub fn append_parts(&self, parts: &mut Vec<PartInstance>) {
        let transform = Mat3::from_rotation_y(self.yaw);
        let torso = self.feet + Vec3::new(0.0, 3.0 * AVATAR_SCALE, 0.0);
        let air = self.air_amount.clamp(0.0, 1.0);
        let walk = self.walk_amount.clamp(0.0, 1.0);
        let swing = self.walk_phase.sin() * walk;

        for part in R6_PARTS {
            let (pivot, angle) = match part.name {
                "Left Arm" => (
                    SHOULDER_LEFT,
                    mix(swing * 0.8, 2.4, air),
                ),
                "Right Arm" => (
                    SHOULDER_RIGHT,
                    mix(-swing * 0.8, 2.4, air),
                ),
                "Left Leg" => (HIP_LEFT, mix(-swing * 0.7, 0.25, air)),
                "Right Leg" => (HIP_RIGHT, mix(swing * 0.7, -0.25, air)),
                _ => (Vec3::ZERO, 0.0),
            };

            let offset = Vec3::from_array(part.offset);
            let local = if angle == 0.0 {
                offset
            } else {
                pivot + Mat3::from_rotation_x(angle) * (offset - pivot)
            };
            let position = torso + transform * (local * AVATAR_SCALE);
            let rotation = transform * Mat3::from_rotation_x(angle);
            let size = Vec3::from_array(part.size) * AVATAR_SCALE;

            let (color, transparency, material) = match part.name {
                "Head" => (self.skin, 1.0 - self.head_alpha.clamp(0.0, 1.0), Material::SmoothPlastic),
                "Torso" => (self.shirt, 0.0, Material::SmoothPlastic),
                "Left Arm" | "Right Arm" => (self.shirt, 0.0, Material::SmoothPlastic),
                _ => (self.pants, 0.0, Material::SmoothPlastic),
            };

            let mut instance = PartInstance::plain(
                DrawShape::Part(PartShape::Block),
                position,
                rotation,
                size,
            );
            instance.color = color;
            instance.transparency = transparency;
            instance.material = material;
            parts.push(instance);
        }
    }
}

fn mix(a: f32, b: f32, t: f32) -> f32 {
    a + (b - a) * t
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn r6_rig_matches_rook_measurements() {
        assert_eq!(R6_PARTS.len(), 6);
        assert_eq!(R6_PARTS[0].name, "Head");
        assert_eq!(R6_PARTS[0].size, [2.0, 1.0, 1.0]);
        assert_eq!(R6_PARTS[0].offset, [0.0, 1.5, 0.0]);
        assert_eq!(R6_PARTS[1].name, "Torso");
        assert_eq!(R6_PARTS[2].offset, [-1.5, 0.0, 0.0]);
        assert_eq!(R6_PARTS[5].offset, [0.5, -2.0, 0.0]);
        // Head top 2.0, feet bottom -3.0: 5 studs tall.
        assert_eq!(R6_HEIGHT, 5.0);
    }

    #[test]
    fn avatar_has_six_parts_and_feet_on_the_ground() {
        let mut parts = Vec::new();
        Avatar::default().append_parts(&mut parts);
        assert_eq!(parts.len(), 6);
        let lowest = parts
            .iter()
            .map(|p| p.position.y - p.size.y * 0.5)
            .fold(f32::INFINITY, f32::min);
        assert!(lowest.abs() < 1e-4, "lowest point was {lowest}");
        let highest = parts
            .iter()
            .map(|p| p.position.y + p.size.y * 0.5)
            .fold(f32::NEG_INFINITY, f32::max);
        assert!((highest - KLYRO_AVATAR_HEIGHT).abs() < 1e-4);
    }

    #[test]
    fn head_alpha_hides_the_head() {
        let mut parts = Vec::new();
        let avatar = Avatar { head_alpha: 0.0, ..Avatar::default() };
        avatar.append_parts(&mut parts);
        let head = parts
            .iter()
            .find(|p| (p.position.y - (3.0 + 1.5) * AVATAR_SCALE).abs() < 1e-4)
            .expect("head part");
        assert_eq!(head.transparency, 1.0);
    }
}
