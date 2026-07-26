#include "DeathDeferred/ResourceService.h"

#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace
{
    constexpr auto kGoldFormID = RE::FormID{ 0x0000000F };
    constexpr auto kBlackStarFormID = RE::FormID{ 0x00063B29 };

    struct SoulGemCandidate
    {
        RE::TESBoundObject* object{ nullptr };
        RE::ExtraDataList* extraList{ nullptr };
    };

    [[nodiscard]] bool IsEligibleBlackSoulGem(
        const RE::TESSoulGem* a_gem,
        bool a_allowBlackStar) noexcept
    {
        return a_gem && a_gem->CanHoldNPCSoul() &&
               (a_allowBlackStar || a_gem->GetFormID() != kBlackStarFormID);
    }

    [[nodiscard]] RE::SOUL_LEVEL GetContainedSoul(
        const RE::TESSoulGem* a_gem,
        const RE::ExtraDataList* a_extraList) noexcept
    {
        if (a_extraList) {
            if (const auto extraSoul = a_extraList->GetByType<RE::ExtraSoul>()) {
                return extraSoul->GetContainedSoul();
            }
        }
        return a_gem ? a_gem->GetContainedSoul() : RE::SOUL_LEVEL::kNone;
    }

    [[nodiscard]] std::uint32_t CountFilledBlackSoulGems(
        RE::PlayerCharacter* a_player,
        bool a_allowBlackStar)
    {
        std::uint32_t count = 0;
        const auto inventory = a_player->GetInventory([](RE::TESBoundObject& a_object) {
            const auto gem = a_object.As<RE::TESSoulGem>();
            return gem && gem->CanHoldNPCSoul();
        });

        for (const auto& [object, data] : inventory) {
            const auto gem = object ? object->As<RE::TESSoulGem>() : nullptr;
            if (!IsEligibleBlackSoulGem(gem, a_allowBlackStar) || data.first <= 0) {
                continue;
            }

            if (gem->GetContainedSoul() == RE::SOUL_LEVEL::kGrand) {
                count += static_cast<std::uint32_t>(data.first);
                continue;
            }

            const auto entry = data.second.get();
            if (!entry || !entry->extraLists) {
                continue;
            }
            for (const auto extraList : *entry->extraLists) {
                if (extraList &&
                    GetContainedSoul(gem, extraList) == RE::SOUL_LEVEL::kGrand) {
                    ++count;
                }
            }
        }
        return count;
    }

    [[nodiscard]] SoulGemCandidate FindFilledBlackSoulGem(
        RE::PlayerCharacter* a_player,
        bool a_allowBlackStar)
    {
        const auto inventory = a_player->GetInventory([](RE::TESBoundObject& a_object) {
            const auto gem = a_object.As<RE::TESSoulGem>();
            return gem && gem->CanHoldNPCSoul();
        });

        for (const auto& [object, data] : inventory) {
            const auto gem = object ? object->As<RE::TESSoulGem>() : nullptr;
            if (!IsEligibleBlackSoulGem(gem, a_allowBlackStar) || data.first <= 0) {
                continue;
            }

            if (gem->GetContainedSoul() == RE::SOUL_LEVEL::kGrand) {
                return { object, nullptr };
            }

            const auto entry = data.second.get();
            if (!entry || !entry->extraLists) {
                continue;
            }
            for (const auto extraList : *entry->extraLists) {
                if (extraList &&
                    GetContainedSoul(gem, extraList) == RE::SOUL_LEVEL::kGrand) {
                    return { object, extraList };
                }
            }
        }
        return {};
    }

    [[nodiscard]] bool ConsumeFilledBlackSoulGems(
        RE::PlayerCharacter* a_player,
        std::uint32_t a_amount,
        bool a_allowBlackStar)
    {
        if (CountFilledBlackSoulGems(a_player, a_allowBlackStar) < a_amount) {
            return false;
        }

        for (std::uint32_t index = 0; index < a_amount; ++index) {
            const auto candidate = FindFilledBlackSoulGem(a_player, a_allowBlackStar);
            if (!candidate.object) {
                return false;
            }
            a_player->RemoveItem(
                candidate.object,
                1,
                RE::ITEM_REMOVE_REASON::kRemove,
                candidate.extraList,
                nullptr);
        }
        return true;
    }

    [[nodiscard]] bool ConsumeDragonSouls(
        RE::PlayerCharacter* a_player,
        std::uint32_t a_amount)
    {
        const auto owner = a_player ? a_player->AsActorValueOwner() : nullptr;
        if (!owner) {
            return false;
        }
        const auto current = owner->GetActorValue(RE::ActorValue::kDragonSouls);
        const auto required = static_cast<float>(a_amount);
        SKSE::log::info(
            "Dragon Soul cost check: playerSouls={:.3f}, required={:.3f}",
            current,
            required);
        if (!std::isfinite(current) || current < required) {
            return false;
        }

        const auto expected = current - required;
        // Mirrors the console/Papyrus ModActorValue operation on the player
        // instance. DragonSouls is not stored on the player's TESNPC base.
        owner->ModActorValue(RE::ActorValue::kDragonSouls, -required);
        const auto actual = owner->GetActorValue(RE::ActorValue::kDragonSouls);
        if (!std::isfinite(actual) || std::abs(actual - expected) > 0.01F) {
            if (std::isfinite(actual)) {
                owner->ModActorValue(RE::ActorValue::kDragonSouls, current - actual);
            }
            SKSE::log::error(
                "Dragon Soul consumption verification failed: before={:.3f}, expected={:.3f}, actual={:.3f}",
                current,
                expected,
                actual);
            return false;
        }
        SKSE::log::info(
            "Dragon Soul cost consumed: before={:.3f}, after={:.3f}",
            current,
            actual);
        return true;
    }

    [[nodiscard]] bool ConsumeGold(
        RE::PlayerCharacter* a_player,
        std::uint32_t a_amount)
    {
        const auto gold = RE::TESForm::LookupByID<RE::TESBoundObject>(kGoldFormID);
        if (!a_player || !gold ||
            a_amount > static_cast<std::uint32_t>((std::numeric_limits<std::int32_t>::max)())) {
            return false;
        }

        const auto required = static_cast<std::int32_t>(a_amount);
        const auto before = a_player->GetItemCount(gold);
        if (before < required) {
            return false;
        }
        a_player->RemoveItem(
            gold,
            required,
            RE::ITEM_REMOVE_REASON::kRemove,
            nullptr,
            nullptr);
        return a_player->GetItemCount(gold) <= before - required;
    }

    [[nodiscard]] DeathDeferred::ResourceService::ConsumptionResult TryConsumeMode(
        RE::PlayerCharacter* a_player,
        const DeathDeferred::ConfigService::Config& a_config,
        DeathDeferred::ConfigService::CostMode a_mode)
    {
        using DeathDeferred::ConfigService::CostMode;
        using DeathDeferred::ResourceService::ConsumptionResult;

        ConsumptionResult result;
        result.mode = a_mode;

        if (!a_player) {
            return result;
        }

        switch (a_mode) {
        case CostMode::kFilledBlackSoulGem:
            result.amount = a_config.blackSoulGemCount;
            result.consumed = ConsumeFilledBlackSoulGems(
                a_player,
                result.amount,
                a_config.allowBlackStar);
            break;
        case CostMode::kDragonSoul:
            result.amount = a_config.dragonSoulCount;
            result.consumed = ConsumeDragonSouls(a_player, result.amount);
            break;
        case CostMode::kGold:
            result.amount = a_config.goldCost;
            result.consumed = ConsumeGold(a_player, result.amount);
            break;
        case CostMode::kFallback:
        default:
            break;
        }
        return result;
    }
}

namespace DeathDeferred::ResourceService
{
    ConsumptionResult TryConsume(
        RE::PlayerCharacter* a_player,
        const ConfigService::Config& a_config)
    {
        if (a_config.costMode != ConfigService::CostMode::kFallback) {
            return TryConsumeMode(a_player, a_config, a_config.costMode);
        }

        for (const auto mode : a_config.fallbackOrder) {
            auto result = TryConsumeMode(a_player, a_config, mode);
            if (result.consumed) {
                SKSE::log::info("Fallback cost consumed with mode={}, amount={}",
                                ConfigService::CostModeName(result.mode),
                                result.amount);
                return result;
            }
        }

        ConsumptionResult result;
        result.mode = ConfigService::CostMode::kFallback;
        return result;
    }
}
