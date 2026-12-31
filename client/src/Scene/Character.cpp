#include "Scene/Character.h"

#include <algorithm>
#include <cmath>

namespace
{
    constexpr float Pi = 3.14159265358979323846f;

    // ---- Tunables ---------------------------------------------------------
    constexpr float WalkSpeedRef     = 2.5f;   // below this: walk
    constexpr float RunSpeedRef      = 6.0f;   // above this: full run

    // ---- Small math helpers ----------------------------------------------
    float Lerp(float a, float b, float t) { return a + (b - a) * t; }

    float Smooth01(float x)
    {
        x = std::clamp(x, 0.0f, 1.0f);
        return x * x * (3.0f - 2.0f * x);
    }

    // Frame-rate independent smoothing factor.
    float Blend(float rate, float dt) { return 1.0f - std::exp(-rate * dt); }
}

void Character::Update(const glm::vec3& velocity, float deltaTime, bool onGround)
{
    const float dt = std::max(0.0f, deltaTime);
    const glm::vec3 planarVelocity(velocity.x, 0.0f, velocity.z);
    const float speed = glm::length(planarVelocity);

    m_Speed += (speed - m_Speed) * Blend(12.0f, dt);

    // ---- Facing: the avatar's front points along local -Z. ----
    if (speed > 0.15f)
    {
        const float targetYaw = std::atan2(-planarVelocity.x, -planarVelocity.z);
        const float angleDifference = std::remainder(targetYaw - m_FacingYaw, 2.0f * Pi);
        const float turnBlend = std::clamp(dt * 12.0f, 0.0f, 1.0f);
        m_FacingYaw += angleDifference * turnBlend;
    }

    // ---- Airborne blend ----
    if (!onGround)
        m_AirTime += dt;
    else
        m_AirTime = 0.0f;
    const float airTarget = (!onGround && m_AirTime > 0.07f) ? 1.0f : 0.0f;
    m_AirBlend += (airTarget - m_AirBlend) * Blend(16.0f, dt);

    // ---- Walk / run blend ----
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
