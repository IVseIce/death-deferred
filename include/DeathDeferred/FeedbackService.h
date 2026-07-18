#pragma once

#include "DeathDeferred/ConfigService.h"

namespace RE
{
    class PlayerCharacter;
}

namespace DeathDeferred::FeedbackService
{
    // Resolves the visual-only shader from Skyrim.esm's canonical Healing
    // spell. Failure disables only FX and never the rescue controller.
    bool Install() noexcept;

    // Plays configured visual and notification feedback. All failures are
    // contained because feedback is non-critical to the rescue transaction.
    void Trigger(
        RE::PlayerCharacter* a_player,
        const ConfigService::Config& a_config,
        ConfigService::CostMode a_consumedResource) noexcept;

    // Cancels deferred visual handoffs and stops any owned preview/trigger
    // sound. Called at game lifecycle boundaries so delayed work never crosses
    // a load transition.
    void Reset() noexcept;
}
