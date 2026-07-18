#pragma once

namespace RE
{
    class PlayerCharacter;
}

namespace DeathDeferred::ActorValueObserver
{
    // Phase 1 diagnostic only. Registers with Actor Value Generator when it
    // is present and observes player Health changes without mutating Skyrim.
    bool Install();
    void SetPlayer(RE::PlayerCharacter* a_player) noexcept;
}
