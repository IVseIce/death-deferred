#pragma once

namespace DeathDeferred::LethalDamageHook
{
    // Intercepts the verified negative-Health dispatch call after Skyrim has
    // committed the ActorValue change.
    bool Install();
    void ResetTransient() noexcept;
    void Reset() noexcept;
}
