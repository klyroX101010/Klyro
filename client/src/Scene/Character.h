#pragma once

#include <array>
#include <cstddef>
#include <glm/glm.hpp>

class Mesh;
class Shader;

// A full-body pose described with a handful of joint angles.
// Index 0 = character's left, index 1 = character's right.
// Angles are in radians.
struct CharacterPose
{
    float legPitch[2] = { 0.0f, 0.0f };   // + = foot swings forward (-Z)
    float legRoll[2]  = { 0.0f, 0.0f };   // + = foot swings outward (splay)
    float armPitch[2] = { 0.0f, 0.0f };   // + = hand swings forward / up
    float armRoll[2]  = { 0.0f, 0.0f };   // + = hand swings outward

    float torsoLean  = 0.0f;   // + = lean forward
    float torsoTwist = 0.0f;   // + = right shoulder forward
    float torsoRoll  = 0.0f;   // + = lean to the character's left
    float hipTwist   = 0.0f;   // twist of the pelvis (legs follow it)

    float headNod  = 0.0f;     // + = look down
    float headYaw  = 0.0f;     // + = look left
    float headRoll = 0.0f;

    float bodyStretch = 1.0f;  // squash & stretch of the whole body (vertical scale)
    float footPlant   = 1.0f;  // 1 = lower hips so the feet stay on the ground
    float breath      = 0.0f;  // -1..1 chest breathing
    float mouthOpen   = 0.0f;  // 0..1
};

class Character
{
public:
    // velocity   : world-space velocity of the avatar (y is used for jump/fall detection)
    // onGround   : true while the avatar is standing on something
    void Update(const glm::vec3& velocity, float deltaTime, bool onGround);
    void SetFacingYaw(float yaw) { m_FacingYaw = yaw; }
    void SetShirtColor(const glm::vec3& color) { m_ShirtColor = color; }

    void Draw(Shader& shader, Mesh& cube, const glm::vec3& feetPosition,
              float headAlpha = 1.0f) const;
    void DrawDepth(Shader& shader, Mesh& cube, const glm::vec3& feetPosition,
                   float headAlpha = 1.0f) const;

private:
    struct Part
    {
        glm::mat4 transform{1.0f};
        glm::vec3 color{1.0f};
        float alpha = 1.0f;
        float specStrength = 0.04f;
        float shininess = 16.0f;
    };

    static constexpr std::size_t PartCount = 6;

    CharacterPose BuildPose() const;
    std::array<Part, PartCount> BuildParts(const glm::vec3& feetPosition,
                                           float headAlpha) const;

    // Facing / locomotion
    float m_FacingYaw = 0.0f;
    glm::vec3 m_ShirtColor{0.12f, 0.38f, 0.88f};
    float m_RunPhase = 0.0f;       // walk / run cycle phase (radians)
    float m_WalkBlend = 0.0f;      // 0 = idle pose, 1 = locomotion pose
    float m_Speed = 0.0f;          // smoothed planar speed
    float m_TurnVelocity = 0.0f;   // smoothed yaw rate, used to lean into turns

    // Air / landing
    bool  m_WasOnGround = true;
    float m_AirBlend = 0.0f;       // 0 = grounded, 1 = airborne pose
    float m_FallBlend = 0.0f;      // 0 = jump (rising) pose, 1 = fall pose
    float m_AirTime = 0.0f;
    float m_VelY = 0.0f;
    float m_LastAirVelY = 0.0f;
    float m_AirLegSign = 1.0f;     // which leg leads while airborne
    float m_LandTimer = 0.0f;
    float m_LandImpact = 0.0f;

    // Misc
    float m_Time = 0.0f;           // drives idle motion, blinking, flailing
};
