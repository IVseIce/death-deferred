#include "DeathDeferred/LethalDamageHook.h"

#include "DeathDeferred/TriggerController.h"

#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>

#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>

namespace
{
    using NegativeHealthHandler = void (*)(RE::Character*, RE::Character*, float);

    constexpr auto kScanLength = std::size_t{ 0x300 };
    constexpr auto kInstructionLength = std::size_t{ 6 };

    std::atomic_bool installed{ false };
    std::size_t negativeHealthVtableSlot = 0;

    void CallOriginal(
        RE::Character* a_target,
        RE::Character* a_cause,
        float a_healthDelta) noexcept
    {
        if (!a_target || negativeHealthVtableSlot == 0) {
            return;
        }

        const auto vtable = *reinterpret_cast<std::uintptr_t* const*>(a_target);
        const auto address = vtable ? vtable[negativeHealthVtableSlot] : 0;
        if (!address) {
            return;
        }

        const auto handler = reinterpret_cast<NegativeHealthHandler>(address);
        handler(a_target, a_cause, a_healthDelta);
    }

    void OnNegativeHealthChange(
        RE::Character* a_target,
        RE::Character* a_cause,
        float a_healthDelta) noexcept
    {
        const auto player = RE::PlayerCharacter::GetSingleton();
        if (!player || a_target != player) {
            CallOriginal(a_target, a_cause, a_healthDelta);
            return;
        }

        try {
            if (DeathDeferred::TriggerController::HandleNegativeHealthChange(
                    player,
                    a_healthDelta)) {
                return;
            }
        } catch (const std::exception& error) {
            SKSE::log::error(
                "Death Deferred trigger failed safely: {}",
                error.what());
        } catch (...) {
            SKSE::log::error("Death Deferred trigger failed safely with an unknown exception");
        }

        CallOriginal(a_target, a_cause, a_healthDelta);
    }

    [[nodiscard]] std::uintptr_t FindVerifiedCallSite(
        std::uintptr_t a_function,
        std::uint32_t a_vtableDisplacement) noexcept
    {
        const auto expectedDisplacement = std::bit_cast<std::array<std::byte, 4>>(
            a_vtableDisplacement);
        std::uintptr_t result = 0;
        std::size_t matches = 0;

        for (std::size_t offset = 0; offset + kInstructionLength <= kScanLength; ++offset) {
            const auto* instruction = reinterpret_cast<const std::byte*>(a_function + offset);
            if (instruction[0] != std::byte{ 0xFF } ||
                instruction[1] != std::byte{ 0x90 } ||
                std::memcmp(
                    instruction + 2,
                    expectedDisplacement.data(),
                    expectedDisplacement.size()) != 0) {
                continue;
            }

            result = a_function + offset;
            ++matches;
        }

        return matches == 1 ? result : 0;
    }
}

namespace DeathDeferred::LethalDamageHook
{
    bool Install()
    {
        if (installed.load(std::memory_order_acquire)) {
            return true;
        }

        negativeHealthVtableSlot = REL::Relocate(
            std::size_t{ 0x104 },
            std::size_t{ 0x106 });
        const auto displacement = static_cast<std::uint32_t>(
            negativeHealthVtableSlot * sizeof(std::uintptr_t));

        const REL::Relocation<std::uintptr_t> modifyActorValue{
            REL::RelocationID{ 37523, 38468 }
        };
        const auto callSite = FindVerifiedCallSite(
            modifyActorValue.address(),
            displacement);
        if (!callSite) {
            SKSE::log::critical(
                "Lethal damage hook disabled: expected unique negative-Health dispatch call was not found (function=0x{:X}, vtableSlot=0x{:X}, displacement=0x{:X})",
                modifyActorValue.address(),
                negativeHealthVtableSlot,
                displacement);
            negativeHealthVtableSlot = 0;
            return false;
        }

        SKSE::AllocTrampoline(64);
        auto& trampoline = SKSE::GetTrampoline();
        static_cast<void>(trampoline.write_call<6>(callSite, OnNegativeHealthChange));

        installed.store(true, std::memory_order_release);
        SKSE::log::info(
            "Lethal damage hook installed: function=0x{:X}, callSite=0x{:X}, vtableSlot=0x{:X}, displacement=0x{:X}",
            modifyActorValue.address(),
            callSite,
            negativeHealthVtableSlot,
            displacement);
        return true;
    }

    void ResetTransient() noexcept
    {
        TriggerController::ResetTransient();
    }

    void Reset() noexcept
    {
        TriggerController::Reset();
    }
}
