#include "DeathDeferred/SerializationService.h"

#include "DeathDeferred/DebuffService.h"
#include "DeathDeferred/TriggerController.h"

#include <SKSE/SKSE.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <type_traits>

namespace
{
    [[nodiscard]] consteval std::uint32_t FourCC(char a_first, char a_second, char a_third, char a_fourth) noexcept
    {
        return static_cast<std::uint32_t>(static_cast<unsigned char>(a_first)) |
               (static_cast<std::uint32_t>(static_cast<unsigned char>(a_second)) << 8U) |
               (static_cast<std::uint32_t>(static_cast<unsigned char>(a_third)) << 16U) |
               (static_cast<std::uint32_t>(static_cast<unsigned char>(a_fourth)) << 24U);
    }

    constexpr auto kSerializationID = FourCC('D', 'D', 'E', 'F');
    constexpr auto kStateRecordType = FourCC('D', 'D', 'S', 'T');
    constexpr auto kStateRecordVersion = std::uint32_t{ 1 };
    constexpr auto kStateSchemaVersion = std::uint32_t{ 1 };
    constexpr auto kMaximumPlausibleTriggerCount = std::uint32_t{ 1'000'000 };

    struct StateRecordV1
    {
        std::uint32_t schemaVersion{ kStateSchemaVersion };
        std::uint32_t triggersUsed{ 0 };
        double windowStartGameDays{ 0.0 };
        std::uint8_t windowActive{ 0 };
        std::array<std::uint8_t, 7> reserved{};
    };
    static_assert(sizeof(StateRecordV1) == 24);
    static_assert(std::is_trivially_copyable_v<StateRecordV1>);

    [[nodiscard]] bool IsValid(const StateRecordV1& a_record) noexcept
    {
        if (a_record.schemaVersion != kStateSchemaVersion || a_record.triggersUsed > kMaximumPlausibleTriggerCount ||
            a_record.windowActive > 1 || !std::isfinite(a_record.windowStartGameDays) ||
            a_record.windowStartGameDays < 0.0) {
            return false;
        }

        if (a_record.windowActive == 0) {
            return a_record.triggersUsed == 0;
        }
        return a_record.triggersUsed > 0;
    }

    void SaveCallback(SKSE::SerializationInterface* a_interface)
    {
        if (!a_interface) {
            return;
        }

        const auto state = DeathDeferred::TriggerController::GetPersistentState();
        StateRecordV1 record;
        record.triggersUsed = state.triggersUsed;
        record.windowStartGameDays = state.windowStartGameDays;
        record.windowActive = state.windowActive ? 1 : 0;

        if (!a_interface->WriteRecord(kStateRecordType, kStateRecordVersion, record)) {
            SKSE::log::error("Unable to write Death Deferred co-save state");
            return;
        }

        SKSE::log::info("Co-save state written: uses={}, windowActive={}, windowStartGameDays={:.6f}",
                        record.triggersUsed, record.windowActive != 0, record.windowStartGameDays);
    }

    void LoadCallback(SKSE::SerializationInterface* a_interface)
    {
        DeathDeferred::DebuffService::Reset();
        DeathDeferred::TriggerController::Reset();
        if (!a_interface) {
            return;
        }

        std::uint32_t type = 0;
        std::uint32_t version = 0;
        std::uint32_t length = 0;
        bool loaded = false;

        while (a_interface->GetNextRecordInfo(type, version, length)) {
            if (type != kStateRecordType) {
                SKSE::log::warn("Ignoring unknown Death Deferred co-save record: type=0x{:08X}, version={}, length={}",
                                type, version, length);
                continue;
            }

            if (version != kStateRecordVersion || length != sizeof(StateRecordV1)) {
                SKSE::log::warn("Ignoring unsupported Death Deferred state record: version={}, length={}", version,
                                length);
                continue;
            }

            StateRecordV1 record;
            if (a_interface->ReadRecordData(record) != sizeof(record)) {
                SKSE::log::error("Unable to read the complete Death Deferred state record");
                continue;
            }
            if (!IsValid(record)) {
                SKSE::log::error("Death Deferred state record failed validation and was discarded");
                continue;
            }

            DeathDeferred::TriggerController::RestorePersistentState(
                { record.triggersUsed, record.windowStartGameDays, record.windowActive != 0 });
            loaded = true;
            SKSE::log::info("Co-save state loaded: uses={}, windowActive={}, windowStartGameDays={:.6f}",
                            record.triggersUsed, record.windowActive != 0, record.windowStartGameDays);
        }

        if (!loaded) {
            SKSE::log::info("No valid Death Deferred co-save state found; using a fresh state");
        }
    }

    void RevertCallback(SKSE::SerializationInterface*)
    {
        DeathDeferred::DebuffService::Reset();
        DeathDeferred::TriggerController::Reset();
        SKSE::log::info("Death Deferred co-save state reverted");
    }
} // namespace

namespace DeathDeferred::SerializationService
{
    bool Install()
    {
        const auto serialization = SKSE::GetSerializationInterface();
        if (!serialization) {
            SKSE::log::critical("SKSE serialization interface is unavailable");
            return false;
        }

        serialization->SetUniqueID(kSerializationID);
        serialization->SetSaveCallback(SaveCallback);
        serialization->SetLoadCallback(LoadCallback);
        serialization->SetRevertCallback(RevertCallback);
        SKSE::log::info("SKSE co-save serialization registered: ID=0x{:08X}, record=0x{:08X}, schema={}",
                        kSerializationID, kStateRecordType, kStateSchemaVersion);
        return true;
    }
} // namespace DeathDeferred::SerializationService
