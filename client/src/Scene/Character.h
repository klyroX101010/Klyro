#pragma once

#include <glm/glm.hpp>

// Klyro avatar animation state.
//
// Rook draws every avatar with its R6 rig (see Rendering/RookRenderer.h): the
// six parts (Head, Torso, Left/Right Arm, Left/Right Leg), their sizes and
// joint pivots are Rook's own measurements. This class only tracks the state
// that pose is built from: facing yaw, run cycle, and airborne blend.
class Character
{
public:
    // velocity : world-space velocity of the avatar (y is used for jump/fall)
    // onGround : true while the avatar is standing on something
    void Update(const glm::vec3& velocity, float deltaTime, bool onGround);
    void SetFacingYaw(float yaw) { m_FacingYaw = yaw; }
    void SetShirtColor(const glm::vec3& color) { m_ShirtColor = color; }

    const glm::vec3& ShirtColor() const { return m_ShirtColor; }
    float FacingYaw() const { return m_FacingYaw; }
    float RunPhase() const { return m_RunPhase; }
    float WalkBlend() const { return m_WalkBlend; }
    float AirBlend() const { return m_AirBlend; }

private:
    // Facing / locomotion
    float m_FacingYaw = 0.0f;
    glm::vec3 m_ShirtColor{0.12f, 0.38f, 0.88f};
    float m_RunPhase = 0.0f;     // walk / run cycle phase (radians)
    float m_WalkBlend = 0.0f;    // 0 = idle pose, 1 = locomotion pose
    float m_Speed = 0.0f;        // smoothed planar speed
    float m_AirBlend = 0.0f;     // 0 = grounded, 1 = airborne pose
    float m_AirTime = 0.0f;
};
