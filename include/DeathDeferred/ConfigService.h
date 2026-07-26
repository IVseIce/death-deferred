#pragma once

#include <array>
#include <cstdint>

namespace DeathDeferred::ConfigService
{
    enum class CostMode : std::uint8_t
    {
        kFilledBlackSoulGem,
        kDragonSoul,
        kGold,
        kFallback
    };

    enum class BurstFxPreset : std::uint8_t
    {
        kSoulTrapCapture,
        kSoulTrapTarget,
        kAbsorbBlue,
        kEtherealIntro
    };

    enum class TriggerSoundPreset : std::uint8_t
    {
        kWardBreak,
        kSoulTrapCapture,
        kSoulTrapShader,
        kSoulGemOff
    };

    struct Config
    {
        bool enabled{ true };
        bool requireCombat{ true };
        std::uint32_t maxTriggersPerWindow{ 3 };
        float resetWindowGameHours{ 24.0F };
        float cooldownSeconds{ 3.0F };
        float invulnerabilitySeconds{ 1.5F };
        float restoreHealthPercent{ 30.0F };

        CostMode costMode{ CostMode::kFilledBlackSoulGem };
        std::uint32_t blackSoulGemCount{ 1 };
        std::uint32_t dragonSoulCount{ 1 };
        std::uint32_t goldCost{ 1000 };
        std::array<CostMode, 3> fallbackOrder{
            CostMode::kFilledBlackSoulGem,
            CostMode::kDragonSoul,
            CostMode::kGold
        };
        bool allowBlackStar{ false };

        std::uint32_t attributeCountMin{ 1 };
        std::uint32_t attributeCountMax{ 3 };
        float penaltyPercentMin{ 20.0F };
        float penaltyPercentMax{ 60.0F };
        float totalPenaltyCapPercent{ 90.0F };
        float debuffClearDelaySeconds{ 30.0F };
        bool stackWithinCombat{ true };

        bool enableFx{ true };
        bool enableBurstFx{ true };
        BurstFxPreset burstFxPreset{ BurstFxPreset::kAbsorbBlue };
        float burstFxDurationSeconds{ 0.25F };
        bool enableTriggerSound{ true };
        TriggerSoundPreset triggerSoundPreset{ TriggerSoundPreset::kWardBreak };
        float triggerSoundVolume{ 1.30F };
        bool layerTriggerSoundGain{ true };
        bool showNotification{ true };
    };

    // Loads and validates the canonical Data/SKSE/Plugins INI. A failed
    // reload leaves the previous valid snapshot active.
    bool Load();
    [[nodiscard]] const Config& Get() noexcept;
    [[nodiscard]] const char* CostModeName(CostMode a_mode) noexcept;
} // namespace DeathDeferred::ConfigService
