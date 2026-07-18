#pragma once

#include "DeathDeferred/ConfigService.h"

#include <cstdint>

namespace RE
{
    class PlayerCharacter;
}

namespace DeathDeferred::ResourceService
{
    struct ConsumptionResult
    {
        bool consumed{ false };
        std::uint32_t amount{ 0 };
        ConfigService::CostMode mode{ ConfigService::CostMode::kFilledBlackSoulGem };
    };

    // Performs availability check and synchronous consumption on the game
    // thread. Called only after a player hit has been confirmed lethal.
    [[nodiscard]] ConsumptionResult TryConsume(
        RE::PlayerCharacter* a_player,
        const ConfigService::Config& a_config);
}
