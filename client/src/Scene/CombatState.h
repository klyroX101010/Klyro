#pragma once

#include <algorithm>

class CombatState
{
public:
    static constexpr int MaxHealth = 100;
    static constexpr float RespawnDelay = 3.0f;

    void Reset()
    {
        m_Health = MaxHealth;
        m_RespawnTimer = 0.0f;
    }

    void TakeDamage(int amount)
    {
        if (m_Health <= 0 || amount <= 0)
            return;
        m_Health = std::clamp(m_Health - amount, 0, MaxHealth);
        if (m_Health == 0)
            m_RespawnTimer = RespawnDelay;
    }

    void SetHealth(int health)
    {
        m_Health = std::clamp(health, 0, MaxHealth);
        if (m_Health == 0)
        {
            if (m_RespawnTimer <= 0.0f)
                m_RespawnTimer = RespawnDelay;
        }
        else
        {
            m_RespawnTimer = 0.0f;
        }
    }

    void Update(float deltaTime)
    {
        if (m_Health > 0)
            return;
        m_RespawnTimer = std::max(0.0f, m_RespawnTimer - deltaTime);
    }

    bool IsDead() const { return m_Health <= 0; }
    bool IsRespawnReady() const { return IsDead() && m_RespawnTimer <= 0.0f; }
    int Health() const { return m_Health; }
    float RespawnProgress() const
    {
        if (!IsDead())
            return 1.0f;
        return std::clamp(1.0f - (m_RespawnTimer / RespawnDelay), 0.0f, 1.0f);
    }
    float RespawnTimer() const { return m_RespawnTimer; }

private:
    int m_Health = MaxHealth;
    float m_RespawnTimer = 0.0f;
};
