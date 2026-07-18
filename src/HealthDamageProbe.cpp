#include "DeathDeferred/HealthDamageProbe.h"

#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>

namespace DeathDeferred::HealthDamageProbe
{
    void Install()
    {
        // The prior unsafe vtable experiment is deliberately not retained.
        // It corrupted a dispatch path in a real 1.5.97 mod list. This probe
        // only records addresses so future hook work can be independently
        // verified before any game-memory write is attempted.
        constexpr auto kSESlot = std::size_t{ 0x104 };
        constexpr auto kAESlot = std::size_t{ 0x106 };
        const auto slot = REL::Relocate(kSESlot, kAESlot);

        REL::Relocation<std::uintptr_t> staticVtable{ RE::PlayerCharacter::VTABLE[0] };
        const auto staticEntry = *reinterpret_cast<const std::uintptr_t*>(
            staticVtable.address() + (sizeof(std::uintptr_t) * slot));

        const auto player = RE::PlayerCharacter::GetSingleton();
        const auto objectVtable = player ? *reinterpret_cast<const std::uintptr_t*>(player) : 0;

        SKSE::log::info(
            "Phase 1 read-only validation: slot 0x{:X}, player vtable 0x{:X}, static vtable 0x{:X}, static entry 0x{:X}; no hook installed",
            slot,
            objectVtable,
            staticVtable.address(),
            staticEntry);
    }
}
