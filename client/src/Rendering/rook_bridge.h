/*
 * Klyro Rook bridge: C ABI around Rook's wgpu renderer and R6 characters.
 *
 * Rook is copyright the Rook Contributors and licensed under Apache-2.0.
 * See third_party/rook/LICENSE and third_party/rook/NOTICE.
 */
#ifndef KLYRO_ROOK_BRIDGE_H
#define KLYRO_ROOK_BRIDGE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define KLYRO_ROOK_ABI_VERSION 1

/* Material codes (KlyroRookBlock.material). */
enum KlyroRookMaterial {
    KLYRO_ROOK_MATERIAL_PLASTIC = 0,
    KLYRO_ROOK_MATERIAL_METAL = 1,
    KLYRO_ROOK_MATERIAL_NEON = 2,
    KLYRO_ROOK_MATERIAL_RUBBER = 3,
    KLYRO_ROOK_MATERIAL_WOOD = 4,
    KLYRO_ROOK_MATERIAL_STONE = 5,
    KLYRO_ROOK_MATERIAL_GLASS = 6
};

/* Shape codes (KlyroRookBlock.shape). */
enum KlyroRookShape {
    KLYRO_ROOK_SHAPE_BLOCK = 0,
    KLYRO_ROOK_SHAPE_BALL = 1,
    KLYRO_ROOK_SHAPE_CYLINDER = 2,
    KLYRO_ROOK_SHAPE_WEDGE = 3
};

typedef struct KlyroRookVec3 {
    float x;
    float y;
    float z;
} KlyroRookVec3;

typedef struct KlyroRookBlock {
    /* Center of the part, in Klyro world units. */
    KlyroRookVec3 position;
    KlyroRookVec3 size;
    /* XYZ Euler angles in degrees, as Klyro Studio stores them. */
    KlyroRookVec3 rotation_degrees;
    /* sRGB color, 0..1. */
    KlyroRookVec3 color;
    /* 1 = opaque, 0 = invisible. */
    float alpha;
    int material;
    int shape;
} KlyroRookBlock;

typedef struct KlyroRookAvatar {
    /* Feet position, in Klyro world units. */
    KlyroRookVec3 feet;
    /* Facing yaw in radians around +Y; 0 faces -Z, as Rook's R6 rig does. */
    float yaw;
    KlyroRookVec3 shirt;
    KlyroRookVec3 pants;
    KlyroRookVec3 skin;
    /* Run cycle phase in radians. */
    float walk_phase;
    /* 0 = idle pose, 1 = full run pose. */
    float walk_amount;
    /* 0 = grounded, 1 = airborne. */
    float air_amount;
    /* Head transparency: 1 = opaque, 0 = hidden (first-person fade). */
    float head_alpha;
} KlyroRookAvatar;

/* One part of Rook's R6 rig, in unscaled R6 studs, torso center at the origin. */
typedef struct KlyroRookR6Part {
    const char* name;
    KlyroRookVec3 size;
    KlyroRookVec3 offset;
} KlyroRookR6Part;

typedef struct KlyroRookRenderer KlyroRookRenderer;

int klyro_rook_abi_version(void);

/* Rook's R6 character rig (Rook's own measurements, from rook-lua). */
int klyro_rook_r6_part_count(void);
const char* klyro_rook_r6_part_name(int index);
int klyro_rook_r6_part_info(int index, KlyroRookVec3* size, KlyroRookVec3* offset);
/* R6 height in studs (head top to foot bottom). */
float klyro_rook_r6_height(void);

/* Offscreen wgpu renderer. Returns NULL when no GPU adapter is available. */
KlyroRookRenderer* klyro_rook_renderer_create(void);
void klyro_rook_renderer_destroy(KlyroRookRenderer* renderer);

/* Render a frame with Rook and read it back as RGBA8 (sRGB), top row first. */
int klyro_rook_renderer_render(
    KlyroRookRenderer* renderer,
    int width,
    int height,
    KlyroRookVec3 camera_position,
    KlyroRookVec3 camera_target,
    float fov_y_degrees,
    float time_seconds,
    const KlyroRookBlock* blocks,
    int block_count,
    const KlyroRookAvatar* avatars,
    int avatar_count);

/* Last frame's pixels. Valid until the next render or destroy. */
const unsigned char* klyro_rook_renderer_pixels(
    KlyroRookRenderer* renderer, int* width, int* height);

/* Last error message, or NULL when the last call succeeded. */
const char* klyro_rook_last_error(void);

#ifdef __cplusplus
}
#endif

#endif
