#include "Scene/Character.h"

#include "Rendering/Material.h"
#include "Rendering/Mesh.h"
#include "Rendering/Shader.h"

#include <glad/glad.h>
#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

namespace
{
    constexpr float Pi = 3.14159265358979323846f;

    // ---- Tunables ---------------------------------------------------------
    constexpr float WalkSpeedRef       = 2.5f;   // below this: walk
    constexpr float RunSpeedRef        = 6.0f;   // above this: full run
    constexpr float MinAirTimeToLand   = 0.12f;  // ignore tiny hops / stair steps
    constexpr float LandDuration       = 0.34f;  // seconds
    constexpr float LandImpactSpeedRef = 12.0f;  // downward speed that gives a full crouch

    // ---- Small math helpers ----------------------------------------------
    float Lerp(float a, float b, float t) { return a + (b - a) * t; }

    float Smooth01(float x)
    {
        x = std::clamp(x, 0.0f, 1.0f);
        return x * x * (3.0f - 2.0f * x);
    }

    // Frame-rate independent smoothing factor.
    float Blend(float rate, float dt) { return 1.0f - std::exp(-rate * dt); }

    glm::mat4 RotX(float a) { return glm::rotate(glm::mat4(1.0f), a, glm::vec3(1, 0, 0)); }
    glm::mat4 RotY(float a) { return glm::rotate(glm::mat4(1.0f), a, glm::vec3(0, 1, 0)); }
    glm::mat4 RotZ(float a) { return glm::rotate(glm::mat4(1.0f), a, glm::vec3(0, 0, 1)); }
    glm::mat4 Move(const glm::vec3& v) { return glm::translate(glm::mat4(1.0f), v); }

    glm::mat4 MakeBox(const glm::mat4& frame, const glm::vec3& center, const glm::vec3& size)
    {
        return glm::scale(frame * Move(center), size);
    }

    // A joint at `pivot` (relative to parent) that swings forward/back (pitch)
    // and sideways (roll). Roll is applied first so a splayed limb swings in an arc.
    glm::mat4 JointFrame(const glm::mat4& parent, const glm::vec3& pivot, float pitch, float roll)
    {
        return parent * Move(pivot) * RotX(pitch) * RotZ(roll);
    }

    CharacterPose Mix(const CharacterPose& a, const CharacterPose& b, float t)
    {
        CharacterPose r;
        for (int i = 0; i < 2; ++i)
        {
            r.legPitch[i] = Lerp(a.legPitch[i], b.legPitch[i], t);
            r.legRoll[i]  = Lerp(a.legRoll[i],  b.legRoll[i],  t);
            r.armPitch[i] = Lerp(a.armPitch[i], b.armPitch[i], t);
            r.armRoll[i]  = Lerp(a.armRoll[i],  b.armRoll[i],  t);
        }
        r.torsoLean   = Lerp(a.torsoLean,   b.torsoLean,   t);
        r.torsoTwist  = Lerp(a.torsoTwist,  b.torsoTwist,  t);
        r.torsoRoll   = Lerp(a.torsoRoll,   b.torsoRoll,   t);
        r.hipTwist    = Lerp(a.hipTwist,    b.hipTwist,    t);
        r.headNod     = Lerp(a.headNod,     b.headNod,     t);
        r.headYaw     = Lerp(a.headYaw,     b.headYaw,     t);
        r.headRoll    = Lerp(a.headRoll,    b.headRoll,    t);
        r.bodyStretch = Lerp(a.bodyStretch, b.bodyStretch, t);
        r.footPlant   = Lerp(a.footPlant,   b.footPlant,   t);
        r.breath      = Lerp(a.breath,      b.breath,      t);
        r.mouthOpen   = Lerp(a.mouthOpen,   b.mouthOpen,   t);
        return r;
    }

    // ---- Poses ------------------------------------------------------------

    // Relaxed standing: breathing, tiny arm sway, weight shift, looking around.
    CharacterPose MakeIdlePose(float t)
    {
        CharacterPose p;
        const float breath = std::sin(t * 1.9f);
        const float sway   = std::sin(t * 0.8f);

        p.breath    = breath;
        p.footPlant = 1.0f;

        for (int i = 0; i < 2; ++i)
        {
            p.armRoll[i]  = 0.07f + 0.015f * breath;
            p.armPitch[i] = 0.03f + 0.025f * std::sin(t * 0.9f + static_cast<float>(i) * 1.7f);
            p.legRoll[i]  = 0.04f;
        }

        p.torsoLean  = 0.02f + 0.012f * breath;
        p.torsoRoll  = 0.02f * sway;
        p.torsoTwist = 0.03f * std::sin(t * 0.55f);

        p.headYaw  = 0.12f * std::sin(t * 0.45f) + 0.05f * std::sin(t * 1.3f + 2.0f);
        p.headNod  = -p.torsoLean * 0.8f + 0.04f * std::sin(t * 0.7f + 0.5f);
        p.headRoll = 0.02f * sway;
        return p;
    }

    // Walk -> run cycle. runT: 0 = walk, 1 = full sprint.
    CharacterPose MakeLocomotionPose(float phase, float runT, float turnRoll)
    {
        CharacterPose p;
        const float s = std::sin(phase);
        const float c = std::cos(phase);

        const float legAmp = Lerp(0.52f, 0.98f, runT);
        const float armAmp = Lerp(0.45f, 1.00f, runT);

        // Legs: opposite phase, with a bigger kick-back than reach-forward when running.
        const float legBias = -0.12f * runT;
        p.legPitch[0] =  s * legAmp + legBias;
        p.legPitch[1] = -s * legAmp + legBias;
        p.legRoll[0] = p.legRoll[1] = 0.03f;

        // Arms: opposite to the legs, pumped slightly forward when running.
        const float armBias = 0.25f * runT;
        p.armPitch[0] = -s * armAmp + armBias;
        p.armPitch[1] =  s * armAmp + armBias;
        p.armRoll[0] = p.armRoll[1] = 0.07f + 0.04f * runT;

        // Torso: forward lean, counter-twist against the hips, and lean into turns.
        const float lean  = Lerp(0.03f, 0.20f, runT);
        const float twist = s * Lerp(0.14f, 0.30f, runT);
        p.torsoLean  = lean;
        p.torsoTwist = twist;
        p.hipTwist   = -0.4f * twist;
        p.torsoRoll  = turnRoll + 0.03f * c;

        // Head stays level and looks where we are going.
        p.headNod  = -lean * 0.8f;
        p.headYaw  = -(p.torsoTwist + p.hipTwist) * 0.8f;
        p.headRoll = -p.torsoRoll * 0.7f;

        // Straight legs can't plant fully while striding, so only a little hip bob.
        p.footPlant = 0.25f;
        return p;
    }

    // Rising: arms thrown up, one leg leading, stretched body, looking up.
    CharacterPose MakeJumpPose(float legSign)
    {
        CharacterPose p;
        p.armPitch[0] = 2.55f;
        p.armPitch[1] = 2.45f;
        p.armRoll[0] = p.armRoll[1] = 0.28f;

        p.legPitch[0] =  0.30f * legSign;
        p.legPitch[1] = -0.42f * legSign;
        p.legRoll[0] = p.legRoll[1] = 0.14f;

        p.torsoLean   = -0.06f;
        p.headNod     = -0.14f;
        p.bodyStretch = 1.07f;
        p.footPlant   = 0.0f;
        p.mouthOpen   = 0.4f;
        return p;
    }

    // Falling: arms out and flailing, legs spread, mouth open.
    CharacterPose MakeFallPose(float legSign, float time, float intensity)
    {
        CharacterPose p;
        const float flail = 0.05f + 0.12f * intensity;
        const float f = time * 16.0f;

        p.armPitch[0] = 0.55f + flail * std::sin(f);
        p.armPitch[1] = 0.55f + flail * std::sin(f + Pi);
        p.armRoll[0]  = 1.15f + flail * 0.8f * std::sin(f + 1.1f);
        p.armRoll[1]  = 1.15f + flail * 0.8f * std::sin(f + 1.1f + Pi);

        p.legPitch[0] =  0.22f * legSign + 0.06f * intensity * std::sin(f * 0.8f);
        p.legPitch[1] = -0.22f * legSign - 0.06f * intensity * std::sin(f * 0.8f);
        p.legRoll[0] = p.legRoll[1] = 0.32f;

        p.torsoLean   = 0.04f;
        p.torsoRoll   = 0.03f * std::sin(f * 0.5f);
        p.headNod     = -0.12f;
        p.bodyStretch = 1.03f;
        p.footPlant   = 0.0f;
        p.mouthOpen   = 1.0f;
        return p;
    }

    // Landing crouch: wide squat, arms thrown forward for balance, squashed body.
    CharacterPose MakeLandPose(float legSign)
    {
        CharacterPose p;
        p.legPitch[0] =  0.26f * legSign;
        p.legPitch[1] = -0.20f * legSign;
        p.legRoll[0] = p.legRoll[1] = 0.62f;

        p.armPitch[0] = p.armPitch[1] = 0.90f;
        p.armRoll[0]  = p.armRoll[1]  = 0.50f;

        p.torsoLean   = 0.32f;
        p.headNod     = -0.28f;
        p.bodyStretch = 0.90f;
        p.footPlant   = 1.0f;
        p.mouthOpen   = 0.25f;
        return p;
    }

    float LandEnvelope(float t)
    {
        // Quick compress, slower recovery.
        constexpr float Attack = 0.22f;
        if (t < Attack)
        {
            return Smooth01(t / Attack);
        }
        return 1.0f - Smooth01((t - Attack) / (1.0f - Attack));
    }

}

void Character::Update(const glm::vec3& velocity, float deltaTime, bool onGround)
{
    const float dt = std::max(0.0f, deltaTime);
    const glm::vec3 planarVelocity(velocity.x, 0.0f, velocity.z);
    const float speed = glm::length(planarVelocity);

    m_Time += dt;
    m_VelY = velocity.y;
    m_Speed += (speed - m_Speed) * Blend(12.0f, dt);

    // ---- Facing + turn rate (used to lean into turns) ----
    float yawStep = 0.0f;
    if (speed > 0.15f)
    {
        // The avatar's front points along local -Z.
        const float targetYaw = std::atan2(-planarVelocity.x, -planarVelocity.z);
        const float angleDifference = std::remainder(targetYaw - m_FacingYaw, 2.0f * Pi);
        const float turnBlend = std::clamp(dt * 12.0f, 0.0f, 1.0f);
        yawStep = angleDifference * turnBlend;
        m_FacingYaw += yawStep;
    }
    if (dt > 1e-5f)
    {
        const float turnRate = std::clamp(yawStep / dt, -12.0f, 12.0f);
        m_TurnVelocity += (turnRate - m_TurnVelocity) * Blend(8.0f, dt);
    }

    // ---- Takeoff / landing detection ----
    if (m_WasOnGround && !onGround)
    {
        m_AirTime = 0.0f;
        m_LandTimer = 0.0f;
        // Whichever leg is forward in the run cycle leads the jump.
        m_AirLegSign = (std::sin(m_RunPhase) >= 0.0f) ? 1.0f : -1.0f;
        m_FallBlend = Smooth01(0.5f - velocity.y / 6.0f);
    }

    if (!onGround)
    {
        m_AirTime += dt;
    }

    if (!m_WasOnGround && onGround && m_AirTime > MinAirTimeToLand)
    {
        const float impactSpeed = std::max(-m_LastAirVelY, -velocity.y);
        m_LandImpact = std::clamp(impactSpeed / LandImpactSpeedRef, 0.25f, 1.0f);
        m_LandTimer = LandDuration;
    }

    if (!onGround)
    {
        m_LastAirVelY = velocity.y;
    }
    m_WasOnGround = onGround;
    m_LandTimer = std::max(0.0f, m_LandTimer - dt);

    // ---- Blends ----
    const float airTarget = (!onGround && m_AirTime > 0.07f) ? 1.0f : 0.0f;
    m_AirBlend += (airTarget - m_AirBlend) * Blend(16.0f, dt);

    if (!onGround)
    {
        const float fallTarget = Smooth01(0.5f - velocity.y / 6.0f);
        m_FallBlend += (fallTarget - m_FallBlend) * Blend(10.0f, dt);
    }

    const float targetWalkBlend = (onGround && speed > 0.15f)
        ? std::clamp(speed / 1.2f, 0.0f, 1.0f)
        : 0.0f;
    m_WalkBlend += (targetWalkBlend - m_WalkBlend) * Blend(10.0f, dt);

    // ---- Run cycle: advance by distance travelled so feet don't slide too much ----
    if (m_WalkBlend > 0.001f)
    {
        const float runT = Smooth01((m_Speed - WalkSpeedRef) / (RunSpeedRef - WalkSpeedRef));
        const float radiansPerMeter = Lerp(3.4f, 2.0f, runT);
        m_RunPhase += dt * std::max(m_Speed, 1.2f) * radiansPerMeter;
        if (m_RunPhase > 2.0f * Pi)
        {
            m_RunPhase = std::fmod(m_RunPhase, 2.0f * Pi);
        }
    }
}

CharacterPose Character::BuildPose() const
{
    const float runT = Smooth01((m_Speed - WalkSpeedRef) / (RunSpeedRef - WalkSpeedRef));
    const float turnRoll = std::clamp(m_TurnVelocity * 0.022f, -0.22f, 0.22f) * (0.3f + 0.7f * runT);

    // Ground: idle <-> walk/run
    const CharacterPose ground = Mix(MakeIdlePose(m_Time),
                                     MakeLocomotionPose(m_RunPhase, runT, turnRoll),
                                     m_WalkBlend);

    // Air: jump (rising) <-> fall
    const float fallIntensity = std::clamp(-m_VelY / 14.0f, 0.0f, 1.0f);
    const CharacterPose air = Mix(MakeJumpPose(m_AirLegSign),
                                  MakeFallPose(m_AirLegSign, m_Time, fallIntensity),
                                  m_FallBlend);

    CharacterPose pose = Mix(ground, air, m_AirBlend);

    // Landing squash overlay (weaker while running so you keep momentum).
    if (m_LandTimer > 0.0f)
    {
        const float t = 1.0f - m_LandTimer / LandDuration;
        const float weight = LandEnvelope(t) * m_LandImpact * (1.0f - 0.6f * runT);
        pose = Mix(pose, MakeLandPose(m_AirLegSign), std::clamp(weight, 0.0f, 1.0f));
    }

    return pose;
}

// Rook's R6 rig, in R6 studs. Klyro's avatar is 1.8 units tall, and the R6
// body is 5 studs tall, so one stud is 0.36 world units. The torso center is
// the rig origin; the parts are the same six blocks Rook draws.
std::array<Character::Part, Character::PartCount> Character::BuildParts(
    const glm::vec3& feetPosition, float headAlpha) const
{
    headAlpha = std::clamp(headAlpha, 0.0f, 1.0f);
    const CharacterPose pose = BuildPose();

    constexpr float Stud = 0.36f;          // world units per R6 stud
    constexpr float TorsoCenter = 3.0f * Stud; // feet to torso center (1.8 - 0.72)
    constexpr float LegLength = 2.0f * Stud;   // hip pivot to foot bottom

    // Squash & stretch around the feet, keeping volume roughly constant.
    const float stretchY  = std::max(0.5f, pose.bodyStretch);
    const float stretchXZ = 1.0f / std::sqrt(stretchY);
    const glm::mat4 root = Move(feetPosition) * RotY(m_FacingYaw) *
                           glm::scale(glm::mat4(1.0f), glm::vec3(stretchXZ, stretchY, stretchXZ));

    // Lower the hips so the most vertical leg still touches the ground
    // (this is what makes the landing crouch / idle stance stay planted).
    const float legReach[2] = {
        std::max(0.0f, std::cos(pose.legPitch[0]) * std::cos(pose.legRoll[0])),
        std::max(0.0f, std::cos(pose.legPitch[1]) * std::cos(pose.legRoll[1]))
    };
    const float hipDrop = LegLength * (1.0f - std::max(legReach[0], legReach[1])) * pose.footPlant;

    // Skeleton: root -> torso -> head; torso -> arms and legs.
    const glm::mat4 torso = root * Move(glm::vec3(0.0f, TorsoCenter - hipDrop, 0.0f)) * RotY(pose.hipTwist);
    const glm::mat4 spine = torso * RotY(pose.torsoTwist) * RotZ(pose.torsoRoll) * RotX(-pose.torsoLean);
    const glm::mat4 head  = spine * Move(glm::vec3(0.0f, 1.5f * Stud, 0.0f)) *
                            RotY(pose.headYaw) * RotX(-pose.headNod) * RotZ(pose.headRoll);

    std::array<Part, PartCount> parts{};
    std::size_t index = 0;
    auto add = [&](const glm::mat4& transform, const glm::vec3& color, float alpha = 1.0f)
    {
        parts[index++] = { transform, color, alpha, 0.05f, 24.0f };
    };

    // Rook's R6 colors: skin yellow, pants green, shirt the avatar's color.
    const glm::vec3 skinColor(0.96f, 0.78f, 0.16f);
    const glm::vec3 pantsColor(0.22f, 0.45f, 0.24f);
    const float side[2] = { -1.0f, 1.0f }; // left, right (front is -Z, so +X is the right side)

    // Torso: 2 x 2 x 1 studs, with a little breathing motion.
    const float b = pose.breath;
    add(MakeBox(spine, glm::vec3(0.0f), glm::vec3(2.0f * Stud * (1.0f + 0.010f * b),
                                                  2.0f * Stud * (1.0f + 0.012f * b),
                                                  1.0f * Stud * (1.0f + 0.030f * b))),
        m_ShirtColor);

    // Head: 2 x 1 x 1 studs.
    add(MakeBox(head, glm::vec3(0.0f), glm::vec3(2.0f * Stud, 1.0f * Stud, 1.0f * Stud)),
        skinColor, headAlpha);

    // Arms: 1 x 2 x 1 studs, hung from the shoulders at (+-1, 0.5) studs.
    const glm::vec3 armSize(1.0f * Stud, 2.0f * Stud, 1.0f * Stud);
    for (int i = 0; i < 2; ++i)
    {
        const glm::mat4 shoulder = JointFrame(spine,
            glm::vec3(side[i] * 1.0f * Stud, 0.5f * Stud, 0.0f),
            pose.armPitch[i], side[i] * pose.armRoll[i]);
        add(MakeBox(shoulder, glm::vec3(side[i] * 0.5f * Stud, -0.5f * Stud, 0.0f), armSize),
            m_ShirtColor);
    }

    // Legs: 1 x 2 x 1 studs, hung from the hips at (+-1, -1) studs.
    const glm::vec3 legSize(1.0f * Stud, 2.0f * Stud, 1.0f * Stud);
    for (int i = 0; i < 2; ++i)
    {
        const glm::mat4 hip = JointFrame(spine,
            glm::vec3(side[i] * 1.0f * Stud, -1.0f * Stud, 0.0f),
            pose.legPitch[i], side[i] * pose.legRoll[i]);
        add(MakeBox(hip, glm::vec3(-side[i] * 0.5f * Stud, -1.0f * Stud, 0.0f), legSize),
            pantsColor);
    }

    return parts;
}

void Character::Draw(Shader& shader, Mesh& cube, const glm::vec3& feetPosition,
                     float headAlpha) const
{
    const auto parts = BuildParts(feetPosition, headAlpha);
    auto drawPart = [&](const Part& part)
    {
        Material material;
        material.color = part.color;
        material.alpha = part.alpha;
        material.specStrength = part.specStrength;
        material.shininess = part.shininess;
        material.Apply(shader);

        shader.SetMat4("model", part.transform);
        cube.Draw();
    };

    for (const Part& part : parts)
    {
        if (part.alpha >= 1.0f)
            drawPart(part);
    }

    if (headAlpha > 0.0f && headAlpha < 1.0f)
    {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        for (const Part& part : parts)
        {
            if (part.alpha < 1.0f)
                drawPart(part);
        }
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }
}

void Character::DrawDepth(Shader& shader, Mesh& cube, const glm::vec3& feetPosition,
                          float headAlpha) const
{
    for (const Part& part : BuildParts(feetPosition, headAlpha))
    {
        if (part.alpha < 0.5f)
            continue;
        shader.SetMat4("model", part.transform);
        cube.Draw();
    }
}
