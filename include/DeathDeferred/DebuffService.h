#pragma once

#include "DeathDeferred/ConfigService.h"

namespace RE
{
    class PlayerCharacter;
    enum class ActorValue;
} // namespace RE

namespace DeathDeferred::DebuffService
{
    // Registers the player combat-state event sink and initializes the random
    // generator. Must be called after DataLoaded.
    bool Install();

    // Applies one random, stackable layer through the recoverable support
    // ability defined in DeathDeferred.esp.
    // Failures are logged and rolled back without undoing the rescue itself.
    bool Apply(RE::PlayerCharacter* a_player, const ConfigService::Config& a_config) noexcept;

    [[nodiscard]] float GetEffectiveMaximum(RE::PlayerCharacter* a_player, RE::ActorValue a_actorValue) noexcept;

    // Cancels pending clear work and removes every modifier owned by this
    // service from the currently loaded player.
    void Reset() noexcept;
} // namespace DeathDeferred::DebuffService
