#include "DeathDeferred/DebuffService.h"

#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <random>
#include <stop_token>
#include <thread>
#include <unordered_set>

namespace
{
    constexpr std::array kAttributes{ RE::ActorValue::kHealth, RE::ActorValue::kStamina, RE::ActorValue::kMagicka };
    constexpr std::array<RE::FormID, kAttributes.size()> kEffectLocalFormIDs{ 0x800, 0x802, 0x801 };
    constexpr auto kAbilityLocalFormID = RE::FormID{ 0x803 };
    constexpr auto kSupportPluginName = "DeathDeferred.esp";
    constexpr auto kMinimumMeaningfulPenalty = 0.001F;
    constexpr auto kCombatProbeIntervalSeconds = 1.0F;

    std::array<float, kAttributes.size()> ownedPenalties{};
    std::optional<std::mt19937> randomGenerator;
    std::atomic_bool installed{ false };
    RE::SpellItem* debuffAbility = nullptr;
    std::array<RE::Effect*, kAttributes.size()> abilityEffects{};

    std::jthread clearWorker;
    std::atomic_uint64_t clearGeneration{ 0 };
    std::mutex clearWaitMutex;
    std::condition_variable_any clearWaitCondition;
    std::unordered_set<RE::FormID> playerCombatants;

    enum class DeferredAction : std::uint8_t
    {
        kProbeCombat,
        kClearDebuff
    };

    [[nodiscard]] std::size_t AttributeIndex(RE::ActorValue a_actorValue) noexcept
    {
        const auto iterator = std::find(kAttributes.begin(), kAttributes.end(), a_actorValue);
        return iterator == kAttributes.end() ? kAttributes.size()
                                             : static_cast<std::size_t>(iterator - kAttributes.begin());
    }

    [[nodiscard]] bool HasActivePenalty() noexcept
    {
        return std::ranges::any_of(ownedPenalties, [](float a_amount) { return a_amount > kMinimumMeaningfulPenalty; });
    }

    [[nodiscard]] bool HasActivePenalty(const std::array<float, kAttributes.size()>& a_penalties) noexcept
    {
        return std::ranges::any_of(a_penalties, [](float a_amount) {
            return std::isfinite(a_amount) && a_amount > kMinimumMeaningfulPenalty;
        });
    }

    [[nodiscard]] bool IsValidEffectSetting(const RE::EffectSetting* a_effect, RE::ActorValue a_actorValue) noexcept
    {
        if (!a_effect || a_effect->data.primaryAV != a_actorValue ||
            a_effect->data.archetype != RE::EffectArchetype::kValueModifier ||
            a_effect->data.castingType != RE::MagicSystem::CastingType::kConstantEffect ||
            a_effect->data.delivery != RE::MagicSystem::Delivery::kSelf) {
            return false;
        }

        using Flag = RE::EffectSetting::EffectSettingData::Flag;
        return a_effect->data.flags.all(Flag::kRecover) && a_effect->data.flags.all(Flag::kDetrimental) &&
               a_effect->data.flags.all(Flag::kHideInUI) && a_effect->data.flags.all(Flag::kNoHitEvent) &&
               a_effect->data.flags.all(Flag::kNoHitEffect) && !a_effect->data.flags.all(Flag::kHostile) &&
               !a_effect->data.flags.all(Flag::kNoMagnitude);
    }

    [[nodiscard]] bool ResolveSupportForms() noexcept
    {
        const auto dataHandler = RE::TESDataHandler::GetSingleton();
        if (!dataHandler) {
            return false;
        }

        debuffAbility = dataHandler->LookupForm<RE::SpellItem>(kAbilityLocalFormID, kSupportPluginName);
        if (!debuffAbility || debuffAbility->GetSpellType() != RE::MagicSystem::SpellType::kAbility ||
            debuffAbility->GetCastingType() != RE::MagicSystem::CastingType::kConstantEffect ||
            debuffAbility->GetDelivery() != RE::MagicSystem::Delivery::kSelf ||
            !debuffAbility->data.flags.all(RE::SpellItem::SpellFlag::kIgnoreResistance) ||
            !debuffAbility->data.flags.all(RE::SpellItem::SpellFlag::kNoAbsorb)) {
            debuffAbility = nullptr;
            return false;
        }

        std::array<RE::EffectSetting*, kAttributes.size()> settings{};
        for (std::size_t index = 0; index < settings.size(); ++index) {
            settings[index] = dataHandler->LookupForm<RE::EffectSetting>(
                kEffectLocalFormIDs[index],
                kSupportPluginName);
            if (!IsValidEffectSetting(settings[index], kAttributes[index])) {
                debuffAbility = nullptr;
                abilityEffects.fill(nullptr);
                return false;
            }
        }

        abilityEffects.fill(nullptr);
        for (auto* effect : debuffAbility->effects) {
            if (!effect || !effect->baseEffect) {
                continue;
            }
            for (std::size_t index = 0; index < settings.size(); ++index) {
                if (effect->baseEffect == settings[index] && !abilityEffects[index]) {
                    abilityEffects[index] = effect;
                    break;
                }
            }
        }

        return std::ranges::all_of(abilityEffects, [](const RE::Effect* a_effect) { return a_effect != nullptr; });
    }

    void SetAbilityMagnitudes(const std::array<float, kAttributes.size()>& a_penalties) noexcept
    {
        for (std::size_t index = 0; index < abilityEffects.size(); ++index) {
            if (abilityEffects[index]) {
                abilityEffects[index]->effectItem.magnitude =
                    std::isfinite(a_penalties[index]) ? std::max(0.0F, a_penalties[index]) : 0.0F;
            }
        }
    }

    [[nodiscard]] bool UpdateAbility(
        RE::PlayerCharacter* a_player,
        const std::array<float, kAttributes.size()>& a_penalties) noexcept
    {
        if (!a_player || !debuffAbility ||
            std::ranges::any_of(abilityEffects, [](const RE::Effect* a_effect) { return a_effect == nullptr; })) {
            return false;
        }

        try {
            const auto hadAbility = a_player->HasSpell(debuffAbility);
            if (hadAbility && !a_player->RemoveSpell(debuffAbility)) {
                SKSE::log::error("Unable to remove the previous Death Deferred debuff ability");
                return false;
            }

            SetAbilityMagnitudes(a_penalties);
            if (!HasActivePenalty(a_penalties)) {
                return true;
            }
            if (a_player->AddSpell(debuffAbility)) {
                return true;
            }

            SKSE::log::error("Unable to add the Death Deferred debuff ability; restoring the previous layer");
            SetAbilityMagnitudes(ownedPenalties);
            if (hadAbility && HasActivePenalty() && !a_player->AddSpell(debuffAbility)) {
                SKSE::log::critical("Unable to restore the previous Death Deferred debuff ability");
            }
        } catch (...) {
            try {
                SKSE::log::error("Death Deferred ability update failed with an unknown exception");
            } catch (...) {
            }
        }
        return false;
    }

    void StopClearWorker() noexcept
    {
        try {
            if (clearWorker.joinable()) {
                clearWorker.request_stop();
                clearWaitCondition.notify_all();
                clearWorker.join();
            }
        } catch (...) {
        }
    }

    void CancelPendingClear() noexcept
    {
        clearGeneration.fetch_add(1, std::memory_order_acq_rel);
        StopClearWorker();
    }

    [[nodiscard]] bool ClearOwnedPenalties(RE::PlayerCharacter* a_player, const char* a_reason) noexcept
    {
        if (!a_player || !debuffAbility) {
            try {
                SKSE::log::warn("Unable to clear Death Deferred debuff: player or support ability is unavailable");
            } catch (...) {
            }
            return !HasActivePenalty();
        }

        const auto removed = ownedPenalties;
        bool hadAbility = false;
        try {
            hadAbility = a_player->HasSpell(debuffAbility);
            if (hadAbility && !a_player->RemoveSpell(debuffAbility)) {
                SKSE::log::error("Unable to clear the Death Deferred debuff ability");
                return false;
            }
        } catch (...) {
            return false;
        }

        ownedPenalties.fill(0.0F);
        SetAbilityMagnitudes(ownedPenalties);
        if (!hadAbility && !HasActivePenalty(removed)) {
            return true;
        }

        try {
            SKSE::log::info("Death Deferred debuff cleared: reason={}, health={:.3f}, stamina={:.3f}, magicka={:.3f}",
                            a_reason, removed[0], removed[1], removed[2]);
        } catch (...) {
        }
        return true;
    }

    void ClearNow(const char* a_reason) noexcept
    {
        CancelPendingClear();
        static_cast<void>(ClearOwnedPenalties(RE::PlayerCharacter::GetSingleton(), a_reason));
    }

    void ScheduleClear(float a_delaySeconds) noexcept;
    void ScheduleCombatProbe() noexcept;

    [[nodiscard]] bool ScheduleDeferredAction(float a_delaySeconds, DeferredAction a_action) noexcept
    {
        CancelPendingClear();
        if (!HasActivePenalty()) {
            return false;
        }

        const auto generation = clearGeneration.load(std::memory_order_acquire);
        try {
            clearWorker = std::jthread([generation, a_delaySeconds, a_action](std::stop_token a_stopToken) {
                std::unique_lock lock(clearWaitMutex);
                clearWaitCondition.wait_for(lock, a_stopToken, std::chrono::duration<float>{ a_delaySeconds },
                                            [] { return false; });
                lock.unlock();

                if (a_stopToken.stop_requested() || generation != clearGeneration.load(std::memory_order_acquire)) {
                    return;
                }

                const auto tasks = SKSE::GetTaskInterface();
                if (!tasks) {
                    try {
                        SKSE::log::error(
                            "Unable to queue Death Deferred deferred action: SKSE task interface is unavailable");
                    } catch (...) {
                    }
                    return;
                }

                tasks->AddTask([generation, a_action] {
                    if (generation != clearGeneration.load(std::memory_order_acquire)) {
                        return;
                    }

                    const auto player = RE::PlayerCharacter::GetSingleton();
                    if (!player || !HasActivePenalty()) {
                        return;
                    }

                    if (a_action == DeferredAction::kProbeCombat) {
                        if (player->IsInCombat()) {
                            ScheduleCombatProbe();
                        } else {
                            ScheduleClear(DeathDeferred::ConfigService::Get().debuffClearDelaySeconds);
                        }
                    } else if (player->IsInCombat()) {
                        ScheduleCombatProbe();
                    } else {
                        ClearNow("combat-ended");
                    }
                });
            });
            return true;
        } catch (...) {
            StopClearWorker();
            try {
                SKSE::log::error("Unable to start Death Deferred deferred action {}",
                                 static_cast<std::uint32_t>(a_action));
            } catch (...) {
            }
        }
        return false;
    }

    void ScheduleClear(float a_delaySeconds) noexcept
    {
        if (!std::isfinite(a_delaySeconds) || a_delaySeconds <= 0.0F) {
            const auto player = RE::PlayerCharacter::GetSingleton();
            if (player && !player->IsInCombat()) {
                ClearNow("combat-ended");
            } else {
                ScheduleCombatProbe();
            }
            return;
        }

        if (ScheduleDeferredAction(a_delaySeconds, DeferredAction::kClearDebuff)) {
            try {
                SKSE::log::info("Death Deferred debuff clear scheduled in {:.3f}s", a_delaySeconds);
            } catch (...) {
            }
        }
    }

    void ScheduleCombatProbe() noexcept
    {
        static_cast<void>(ScheduleDeferredAction(kCombatProbeIntervalSeconds, DeferredAction::kProbeCombat));
    }

    class CombatEventSink final : public RE::BSTEventSink<RE::TESCombatEvent>
    {
      public:
        RE::BSEventNotifyControl ProcessEvent(const RE::TESCombatEvent* a_event,
                                              RE::BSTEventSource<RE::TESCombatEvent>*) override
        {
            const auto player = RE::PlayerCharacter::GetSingleton();
            if (!a_event || !player) {
                return RE::BSEventNotifyControl::kContinue;
            }

            const auto actor = a_event->actor.get();
            const auto actorFormID = actor ? actor->GetFormID() : RE::FormID{ 0 };
            const auto actorIsPlayer = actor == player;
            const auto targetIsPlayer = a_event->targetActor.get() == player;
            const auto trackedCombatant = actorFormID != 0 && playerCombatants.contains(actorFormID);

            if (targetIsPlayer && actorFormID != 0 &&
                a_event->newState.get() != RE::ACTOR_COMBAT_STATE::kNone) {
                playerCombatants.insert(actorFormID);
            }
            if (a_event->newState.get() == RE::ACTOR_COMBAT_STATE::kNone && actorFormID != 0) {
                playerCombatants.erase(actorFormID);
            }

            if (!HasActivePenalty() || (!actorIsPlayer && !targetIsPlayer && !trackedCombatant)) {
                return RE::BSEventNotifyControl::kContinue;
            }

            switch (a_event->newState.get()) {
            case RE::ACTOR_COMBAT_STATE::kCombat:
            case RE::ACTOR_COMBAT_STATE::kSearching:
                ScheduleCombatProbe();
                break;
            case RE::ACTOR_COMBAT_STATE::kNone:
                if (player->IsInCombat()) {
                    ScheduleCombatProbe();
                } else {
                    ScheduleClear(DeathDeferred::ConfigService::Get().debuffClearDelaySeconds);
                }
                break;
            default:
                break;
            }
            return RE::BSEventNotifyControl::kContinue;
        }
    } combatEventSink;
} // namespace

namespace DeathDeferred::DebuffService
{
    bool Install()
    {
        if (installed.load(std::memory_order_acquire)) {
            return true;
        }

        try {
            if (!ResolveSupportForms()) {
                SKSE::log::critical(
                    "Death Deferred support forms are missing or invalid; expected {} local forms 0x800-0x803",
                    kSupportPluginName);
                return false;
            }

            std::random_device entropy;
            std::seed_seq seed{ entropy(), entropy(),
                                static_cast<std::uint32_t>(
                                    std::chrono::steady_clock::now().time_since_epoch().count()) };
            randomGenerator.emplace(seed);

            const auto eventHolder = RE::ScriptEventSourceHolder::GetSingleton();
            const auto eventSource = eventHolder ? eventHolder->GetEventSource<RE::TESCombatEvent>() : nullptr;
            if (!eventSource) {
                SKSE::log::critical("Unable to register the Death Deferred combat event sink");
                randomGenerator.reset();
                return false;
            }

            eventSource->AddEventSink(&combatEventSink);
            installed.store(true, std::memory_order_release);
            SKSE::log::info(
                "Death Deferred debuff service installed with recoverable ability backend: plugin={}, spell=0x{:08X}",
                kSupportPluginName,
                debuffAbility->GetFormID());
            return true;
        } catch (const std::exception& error) {
            try {
                SKSE::log::critical("Unable to install the Death Deferred debuff service: {}", error.what());
            } catch (...) {
            }
        } catch (...) {
            try {
                SKSE::log::critical("Unable to install the Death Deferred debuff service");
            } catch (...) {
            }
        }
        randomGenerator.reset();
        return false;
    }

    bool Apply(RE::PlayerCharacter* a_player, const ConfigService::Config& a_config) noexcept
    {
        if (!a_player || !randomGenerator) {
            return false;
        }

        CancelPendingClear();
        if (!a_config.stackWithinCombat &&
            !ClearOwnedPenalties(a_player, "replaced-by-new-trigger")) {
            return false;
        }

        struct Adjustment
        {
            std::size_t index{ 0 };
            float amount{ 0.0F };
        };
        std::array<Adjustment, kAttributes.size()> adjustments{};
        std::size_t adjustmentCount = 0;

        try {
            auto selectedAttributes = kAttributes;
            std::ranges::shuffle(selectedAttributes, *randomGenerator);
            std::uniform_int_distribution<std::uint32_t> countDistribution{ a_config.attributeCountMin,
                                                                            a_config.attributeCountMax };
            std::uniform_real_distribution<float> percentDistribution{ a_config.penaltyPercentMin,
                                                                       a_config.penaltyPercentMax };
            const auto selectedCount = countDistribution(*randomGenerator);

            for (std::size_t selection = 0; selection < selectedCount; ++selection) {
                const auto actorValue = selectedAttributes[selection];
                const auto index = AttributeIndex(actorValue);
                if (index >= ownedPenalties.size()) {
                    continue;
                }

                const auto effectiveMaximum = GetEffectiveMaximum(a_player, actorValue);
                const auto baseMaximum = effectiveMaximum + ownedPenalties[index];
                if (!std::isfinite(baseMaximum) || baseMaximum <= 0.0F) {
                    continue;
                }

                const auto cap = baseMaximum * (a_config.totalPenaltyCapPercent / 100.0F);
                const auto remainingCap = std::max(0.0F, cap - ownedPenalties[index]);
                const auto requestedAmount = baseMaximum * (percentDistribution(*randomGenerator) / 100.0F);
                const auto amount = std::min(requestedAmount, remainingCap);
                if (!std::isfinite(amount) || amount <= kMinimumMeaningfulPenalty) {
                    continue;
                }

                adjustments[adjustmentCount++] = { index, amount };
            }

            auto candidatePenalties = ownedPenalties;
            for (std::size_t index = 0; index < adjustmentCount; ++index) {
                candidatePenalties[adjustments[index].index] += adjustments[index].amount;
            }
            if (adjustmentCount > 0 && !UpdateAbility(a_player, candidatePenalties)) {
                return false;
            }
            ownedPenalties = candidatePenalties;

            SKSE::log::info("Death Deferred debuff applied: attributes={}, healthTotal={:.3f}, staminaTotal={:.3f}, "
                            "magickaTotal={:.3f}, stack={}, backend=Ability",
                            adjustmentCount, ownedPenalties[0], ownedPenalties[1], ownedPenalties[2],
                            a_config.stackWithinCombat);

            if (HasActivePenalty()) {
                if (a_player->IsInCombat()) {
                    ScheduleCombatProbe();
                } else {
                    ScheduleClear(a_config.debuffClearDelaySeconds);
                }
            }
            return true;
        } catch (const std::exception& error) {
            try {
                SKSE::log::error("Death Deferred debuff application failed safely: {}", error.what());
            } catch (...) {
            }
        } catch (...) {
            try {
                SKSE::log::error("Death Deferred debuff application failed safely with an unknown exception");
            } catch (...) {
            }
        }
        return false;
    }

    float GetEffectiveMaximum(RE::PlayerCharacter* a_player, RE::ActorValue a_actorValue) noexcept
    {
        if (!a_player) {
            return 0.0F;
        }

        try {
            const auto owner = a_player->AsActorValueOwner();
            if (!owner) {
                return 0.0F;
            }

            const auto permanent = owner->GetPermanentActorValue(a_actorValue);
            const auto temporary = a_player->GetActorValueModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, a_actorValue);
            const auto maximum = permanent + temporary;
            return std::isfinite(maximum) ? std::max(0.0F, maximum) : 0.0F;
        } catch (...) {
            return 0.0F;
        }
    }

    void Reset() noexcept
    {
        ClearNow("lifecycle-reset");
        playerCombatants.clear();
    }
} // namespace DeathDeferred::DebuffService
