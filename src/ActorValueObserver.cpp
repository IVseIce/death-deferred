#include "DeathDeferred/ActorValueObserver.h"

#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>

#include <Windows.h>

#include <atomic>
#include <cstdint>
#include <utility>

namespace
{
    namespace AVGCompat
    {
        enum class Version : std::uint32_t
        {
            kVersion1 = 0,
            kVersion2 = 1,
            kVersion3 = 2
        };

        using ActorValueChange = void (*)(
            RE::Actor*,
            RE::Actor*,
            RE::ActorValue,
            RE::ACTOR_VALUE_MODIFIER,
            float,
            float);

        struct InterfaceVersion1
        {
            virtual ~InterfaceVersion1() = default;
            [[nodiscard]] virtual Version GetVersion() = 0;
            [[nodiscard]] virtual RE::ActorValue ResolveExtraValue(RE::ActorValue) = 0;
        };

        struct InterfaceVersion2 : InterfaceVersion1
        {
            virtual void RegisterForActorValueChange(ActorValueChange) = 0;
        };
    }

    using RequestInterface = void*(__stdcall*)(AVGCompat::Version);

    constexpr auto kDamageLogLimit = std::uint32_t{ 32 };
    std::atomic<RE::PlayerCharacter*> player{ nullptr };
    std::atomic_uint32_t damageCount{ 0 };
    bool installed = false;

    void OnActorValueChanged(
        RE::Actor* a_target,
        RE::Actor* a_cause,
        RE::ActorValue a_actorValue,
        RE::ACTOR_VALUE_MODIFIER a_modifier,
        float a_before,
        float a_after)
    {
        const auto cachedPlayer = player.load(std::memory_order_acquire);
        if (!cachedPlayer || a_target != cachedPlayer || a_actorValue != RE::ActorValue::kHealth) {
            return;
        }

        if (a_modifier != RE::ACTOR_VALUE_MODIFIER::kDamage || a_after >= a_before) {
            return;
        }

        const auto index = damageCount.fetch_add(1, std::memory_order_relaxed);
        if (index < kDamageLogLimit) {
            const auto damage = a_before - a_after;
            SKSE::log::info(
                "AVG damage candidate #{}: modifier={}, before={:.3f}, after={:.3f}, incoming={:.3f}, cause=0x{:X}",
                index + 1,
                std::to_underlying(a_modifier),
                a_before,
                a_after,
                damage,
                reinterpret_cast<std::uintptr_t>(a_cause));
        } else if (index == kDamageLogLimit) {
            SKSE::log::warn("AVG Health observer reached its {}-damage log limit", kDamageLogLimit);
        }
    }
}

namespace DeathDeferred::ActorValueObserver
{
    bool Install()
    {
        if (installed) {
            return true;
        }

        const auto module = ::GetModuleHandleW(L"ActorValueGenerator.dll");
        if (!module) {
            SKSE::log::warn("AVG Health observer unavailable: ActorValueGenerator.dll is not loaded");
            return false;
        }

        const auto request = reinterpret_cast<RequestInterface>(
            ::GetProcAddress(module, "AVG_RequestInterfaceImpl"));
        if (!request) {
            SKSE::log::error("AVG Health observer unavailable: AVG_RequestInterfaceImpl was not exported");
            return false;
        }

        const auto api = static_cast<AVGCompat::InterfaceVersion2*>(
            request(AVGCompat::Version::kVersion2));
        if (!api) {
            SKSE::log::error("AVG Health observer unavailable: interface version 2 was rejected");
            return false;
        }

        api->RegisterForActorValueChange(OnActorValueChanged);
        installed = true;
        SKSE::log::info(
            "AVG Health observer registered; API Version2, ordinal {}",
            std::to_underlying(api->GetVersion()));
        return true;
    }

    void SetPlayer(RE::PlayerCharacter* a_player) noexcept
    {
        player.store(a_player, std::memory_order_release);
        damageCount.store(0, std::memory_order_relaxed);

        const auto actorValueOwner = a_player ? a_player->AsActorValueOwner() : nullptr;
        const auto playerAddress = reinterpret_cast<std::uintptr_t>(a_player);
        const auto ownerAddress = reinterpret_cast<std::uintptr_t>(actorValueOwner);
        const auto ownerOffset = actorValueOwner ? ownerAddress - playerAddress : 0;

        SKSE::log::info(
            "AVG Health observer player target cached: player=0x{:X}, ActorValueOwner=0x{:X}, offset=0x{:X}",
            playerAddress,
            ownerAddress,
            ownerOffset);
    }
}
