#pragma once

#include <cstdint>

namespace RE
{
    class PlayerCharacter;
}

namespace DeathDeferred::TriggerController
{
    struct PersistentState
    {
        std::uint32_t triggersUsed{ 0 };
        double windowStartGameDays{ 0.0 };
        bool windowActive{ false };
    };

    // Returns true when the hook must suppress Skyrim's original negative
    // Health handler. Throws are contained by the hook boundary.
    [[nodiscard]] bool HandleNegativeHealthChange(
        RE::PlayerCharacter* a_player,
        float a_healthDelta);

    [[nodiscard]] PersistentState GetPersistentState() noexcept;
    void RestorePersistentState(const PersistentState& a_state) noexcept;
    void SetGameplayReady(bool a_ready) noexcept;
    void ResetTransient() noexcept;
    void Reset() noexcept;
}
