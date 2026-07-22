#include "DeathDeferred/TriggerController.h"

#include "DeathDeferred/ConfigService.h"
#include "DeathDeferred/DebuffService.h"
#include "DeathDeferred/FeedbackService.h"
#include "DeathDeferred/ResourceService.h"

#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>

namespace
{
    using Clock = std::chrono::steady_clock;

    constexpr auto kMinimumRestoredHealth = 1.0F;

    std::atomic_int64_t protectionUntil{ 0 };
    std::atomic_int64_t cooldownUntil{ 0 };
    std::atomic<float> protectedHealth{ 0.0F };
    std::atomic_bool gameplayReady{ false };

    // ActorValue changes are committed on the game thread. These values are
    // deliberately non-atomic so the state transition remains one transaction.
    std::uint32_t triggersUsed = 0;
    double windowStartGameDays = 0.0;
    bool windowActive = false;

    [[nodiscard]] std::int64_t NowTicks() noexcept
    {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
    }

    [[nodiscard]] std::int64_t SecondsToTicks(float a_seconds) noexcept
    {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::duration<float>{ a_seconds }).count();
    }

    [[nodiscard]] double CurrentGameDays() noexcept
    {
        const auto calendar = RE::Calendar::GetSingleton();
        return calendar ? static_cast<double>(calendar->GetDaysPassed()) : 0.0;
    }

    void RefreshWindow(double a_currentGameDays, float a_resetWindowGameHours) noexcept
    {
        if (!windowActive) {
            return;
        }

        const auto elapsedHours = (a_currentGameDays - windowStartGameDays) * 24.0;
        if (!std::isfinite(elapsedHours) || elapsedHours < 0.0 || elapsedHours >= a_resetWindowGameHours) {
            SKSE::log::info("Trigger window reset: previousUses={}, elapsedGameHours={:.3f}", triggersUsed,
                            elapsedHours);
            triggersUsed = 0;
            windowStartGameDays = 0.0;
            windowActive = false;
        }
    }

    void RestoreToAtLeast(RE::ActorValueOwner* a_owner, float a_currentHealth, float a_targetHealth)
    {
        if (!a_owner || !std::isfinite(a_currentHealth) || !std::isfinite(a_targetHealth) ||
            a_targetHealth <= a_currentHealth) {
            return;
        }

        a_owner->RestoreActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, RE::ActorValue::kHealth,
                                   a_targetHealth - a_currentHealth);
    }
} // namespace

namespace DeathDeferred::TriggerController
{
    bool HandleNegativeHealthChange(RE::PlayerCharacter* a_player, float a_healthDelta)
    {
        if (!a_player) {
            return false;
        }

        // Skyrim mutates player ActorValues while a save is being loaded.
        // Those transitions are not gameplay damage and must never consume a
        // resource or increment the persistent rescue window.
        if (!gameplayReady.load(std::memory_order_acquire)) {
            return false;
        }

        const auto& config = ConfigService::Get();
        if (!config.enabled) {
            return false;
        }

        auto* const owner = a_player->AsActorValueOwner();
        if (!owner) {
            return false;
        }

        const auto currentHealth = owner->GetActorValue(RE::ActorValue::kHealth);
        if (!std::isfinite(currentHealth)) {
            return false;
        }

        const auto now = NowTicks();
        if (now < protectionUntil.load(std::memory_order_acquire)) {
            RestoreToAtLeast(owner, currentHealth, protectedHealth.load(std::memory_order_relaxed));
            return true;
        }

        if (currentHealth > 0.0F || (config.requireCombat && !a_player->IsInCombat()) ||
            now < cooldownUntil.load(std::memory_order_acquire)) {
            return false;
        }

        const auto gameDays = CurrentGameDays();
        RefreshWindow(gameDays, config.resetWindowGameHours);
        if (triggersUsed >= config.maxTriggersPerWindow) {
            SKSE::log::info("Lethal damage allowed: trigger limit reached ({}/{})", triggersUsed,
                            config.maxTriggersPerWindow);
            return false;
        }

        const auto maximumHealth = DebuffService::GetEffectiveMaximum(a_player, RE::ActorValue::kHealth);
        if (!std::isfinite(maximumHealth) || maximumHealth <= 0.0F) {
            return false;
        }

        const auto cost = ResourceService::TryConsume(a_player, config);
        if (!cost.consumed) {
            SKSE::log::info("Lethal damage allowed: insufficient or unconsumable resource mode={}, amount={}",
                            ConfigService::CostModeName(cost.mode), cost.amount);
            return false;
        }

        const auto targetHealth =
            std::clamp(maximumHealth * (config.restoreHealthPercent / 100.0F), kMinimumRestoredHealth, maximumHealth);

        protectedHealth.store(targetHealth, std::memory_order_relaxed);
        protectionUntil.store(now + SecondsToTicks(config.invulnerabilitySeconds), std::memory_order_release);
        cooldownUntil.store(now + SecondsToTicks(config.cooldownSeconds), std::memory_order_release);

        FeedbackService::Trigger(a_player, config, cost.mode);
        RestoreToAtLeast(owner, currentHealth, targetHealth);

        if (!DebuffService::Apply(a_player, config)) {
            SKSE::log::warn("Death deferred rescue completed without a debuff because debuff application failed");
        }
        const auto maximumHealthAfterDebuff = DebuffService::GetEffectiveMaximum(a_player, RE::ActorValue::kHealth);
        const auto protectedHealthTarget =
            std::isfinite(maximumHealthAfterDebuff) && maximumHealthAfterDebuff > 0.0F
                ? std::min(targetHealth, maximumHealthAfterDebuff)
                : targetHealth;
        protectedHealth.store(protectedHealthTarget, std::memory_order_relaxed);

        if (!windowActive) {
            windowStartGameDays = gameDays;
            windowActive = true;
        }
        ++triggersUsed;

        SKSE::log::info("Death deferred: health={:.3f}, delta={:.3f}, maximum={:.3f}, restored={:.3f}, costMode={}, "
                        "costAmount={}, uses={}/{}, protection={:.3f}s, cooldown={:.3f}s",
                        currentHealth, a_healthDelta, maximumHealth, targetHealth,
                        ConfigService::CostModeName(cost.mode), cost.amount, triggersUsed, config.maxTriggersPerWindow,
                        config.invulnerabilitySeconds, config.cooldownSeconds);
        return true;
    }

    PersistentState GetPersistentState() noexcept
    {
        return { triggersUsed, windowStartGameDays, windowActive };
    }

    void RestorePersistentState(const PersistentState& a_state) noexcept
    {
        triggersUsed = a_state.triggersUsed;
        windowStartGameDays = a_state.windowStartGameDays;
        windowActive = a_state.windowActive;
    }

    void SetGameplayReady(bool a_ready) noexcept
    {
        gameplayReady.store(a_ready, std::memory_order_release);
    }

    void ResetTransient() noexcept
    {
        protectionUntil.store(0, std::memory_order_release);
        cooldownUntil.store(0, std::memory_order_release);
        protectedHealth.store(0.0F, std::memory_order_relaxed);
    }

    void Reset() noexcept
    {
        ResetTransient();
        triggersUsed = 0;
        windowStartGameDays = 0.0;
        windowActive = false;
    }
} // namespace DeathDeferred::TriggerController
