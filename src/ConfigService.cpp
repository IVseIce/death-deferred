#include "DeathDeferred/ConfigService.h"

#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>

namespace
{
    using Section = std::unordered_map<std::string, std::string>;
    using Document = std::unordered_map<std::string, Section>;

    DeathDeferred::ConfigService::Config activeConfig{};

    [[nodiscard]] std::string Trim(std::string_view a_value)
    {
        constexpr auto whitespace = std::string_view{ " \t\r\n" };
        const auto first = a_value.find_first_not_of(whitespace);
        if (first == std::string_view::npos) {
            return {};
        }
        const auto last = a_value.find_last_not_of(whitespace);
        return std::string{ a_value.substr(first, last - first + 1) };
    }

    [[nodiscard]] std::string Lower(std::string_view a_value)
    {
        auto result = Trim(a_value);
        std::ranges::transform(result, result.begin(),
                               [](unsigned char a_character) { return static_cast<char>(std::tolower(a_character)); });
        return result;
    }

    template <class T> [[nodiscard]] std::optional<T> ParseNumber(std::string_view a_value)
    {
        const auto trimmed = Trim(a_value);
        T result{};
        const auto conversion = std::from_chars(trimmed.data(), trimmed.data() + trimmed.size(), result);
        if (conversion.ec != std::errc{} || conversion.ptr != trimmed.data() + trimmed.size()) {
            return std::nullopt;
        }
        return result;
    }

    [[nodiscard]] std::optional<bool> ParseBool(std::string_view a_value)
    {
        const auto value = Lower(a_value);
        if (value == "true" || value == "1" || value == "yes" || value == "on") {
            return true;
        }
        if (value == "false" || value == "0" || value == "no" || value == "off") {
            return false;
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<DeathDeferred::ConfigService::CostMode> ParseCostMode(
        std::string_view a_value,
        bool a_allowFallback)
    {
        using DeathDeferred::ConfigService::CostMode;

        const auto value = Lower(a_value);
        if (value == "filledblacksoulgem") {
            return CostMode::kFilledBlackSoulGem;
        }
        if (value == "dragonsoul") {
            return CostMode::kDragonSoul;
        }
        if (value == "gold") {
            return CostMode::kGold;
        }
        if (a_allowFallback && value == "fallback") {
            return CostMode::kFallback;
        }
        return std::nullopt;
    }

    [[nodiscard]] bool ParseFallbackOrder(
        std::string_view a_value,
        std::array<DeathDeferred::ConfigService::CostMode, 3>& a_destination)
    {
        std::array<DeathDeferred::ConfigService::CostMode, 3> parsed{};
        std::size_t index = 0;
        auto remaining = a_value;

        while (true) {
            const auto separator = remaining.find(',');
            const auto token = remaining.substr(0, separator);
            const auto mode = ParseCostMode(token, false);
            if (!mode || index >= parsed.size()) {
                return false;
            }
            parsed[index++] = *mode;

            if (separator == std::string_view::npos) {
                break;
            }
            remaining.remove_prefix(separator + 1);
        }

        if (index != parsed.size() || parsed[0] == parsed[1] || parsed[0] == parsed[2] || parsed[1] == parsed[2]) {
            return false;
        }
        a_destination = parsed;
        return true;
    }

    [[nodiscard]] const std::string* Find(const Document& a_document,
                                          std::string_view a_section,
                                          std::string_view a_key)
    {
        const auto section = a_document.find(std::string{ a_section });
        if (section == a_document.end()) {
            return nullptr;
        }
        const auto value = section->second.find(std::string{ a_key });
        return value != section->second.end() ? std::addressof(value->second) : nullptr;
    }

    [[nodiscard]] bool ReadDocument(const std::filesystem::path& a_path, Document& a_result)
    {
        std::ifstream stream{ a_path };
        if (!stream) {
            SKSE::log::error("Unable to open configuration: {}", a_path.string());
            return false;
        }

        std::string section;
        std::string line;
        std::uint32_t lineNumber = 0;
        while (std::getline(stream, line)) {
            ++lineNumber;
            auto value = Trim(line);
            if (value.empty() || value.starts_with(';') || value.starts_with('#')) {
                continue;
            }
            if (value.starts_with('[') && value.ends_with(']')) {
                section = Trim(std::string_view{ value }.substr(1, value.size() - 2));
                continue;
            }

            const auto separator = value.find('=');
            if (separator == std::string::npos || section.empty()) {
                SKSE::log::error("Invalid configuration line {}: {}", lineNumber, value);
                return false;
            }
            auto key = Trim(std::string_view{ value }.substr(0, separator));
            auto data = Trim(std::string_view{ value }.substr(separator + 1));
            if (key.empty()) {
                SKSE::log::error("Empty configuration key on line {}", lineNumber);
                return false;
            }
            a_result[section].insert_or_assign(std::move(key), std::move(data));
        }
        return true;
    }

    template <class T, class Parser>
    bool AssignIfPresent(const Document& a_document,
                         std::string_view a_section,
                         std::string_view a_key,
                         T& a_destination,
                         Parser a_parser)
    {
        const auto value = Find(a_document, a_section, a_key);
        if (!value) {
            return true;
        }
        const auto parsed = a_parser(*value);
        if (!parsed) {
            SKSE::log::error("Invalid configuration value [{}] {} = {}", a_section, a_key, *value);
            return false;
        }
        a_destination = *parsed;
        return true;
    }

    [[nodiscard]] bool Validate(const DeathDeferred::ConfigService::Config& a_config)
    {
        using DeathDeferred::ConfigService::CostMode;

        const auto validDuration = [](float a_value) {
            return std::isfinite(a_value) && a_value >= 0.0F && a_value <= 3600.0F;
        };
        const auto fallbackOrder = a_config.fallbackOrder;
        const auto invalidFallbackOrder = fallbackOrder[0] == CostMode::kFallback ||
                                          fallbackOrder[1] == CostMode::kFallback ||
                                          fallbackOrder[2] == CostMode::kFallback ||
                                          fallbackOrder[0] == fallbackOrder[1] ||
                                          fallbackOrder[0] == fallbackOrder[2] ||
                                          fallbackOrder[1] == fallbackOrder[2];
        if (a_config.maxTriggersPerWindow > 1000 || !std::isfinite(a_config.resetWindowGameHours) ||
            a_config.resetWindowGameHours <= 0.0F || a_config.resetWindowGameHours > 87600.0F ||
            !validDuration(a_config.cooldownSeconds) || !validDuration(a_config.invulnerabilitySeconds) ||
            !std::isfinite(a_config.restoreHealthPercent) || a_config.restoreHealthPercent <= 0.0F ||
            a_config.restoreHealthPercent > 100.0F || a_config.blackSoulGemCount == 0 ||
            a_config.dragonSoulCount == 0 || a_config.goldCost == 0 || invalidFallbackOrder ||
            a_config.attributeCountMin < 1 ||
            a_config.attributeCountMin > a_config.attributeCountMax || a_config.attributeCountMax > 3 ||
            !std::isfinite(a_config.penaltyPercentMin) || !std::isfinite(a_config.penaltyPercentMax) ||
            !std::isfinite(a_config.totalPenaltyCapPercent) || a_config.penaltyPercentMin < 0.0F ||
            a_config.penaltyPercentMin > a_config.penaltyPercentMax ||
            a_config.penaltyPercentMax > a_config.totalPenaltyCapPercent || a_config.totalPenaltyCapPercent >= 100.0F ||
            !validDuration(a_config.debuffClearDelaySeconds) || !std::isfinite(a_config.burstFxDurationSeconds) ||
            a_config.burstFxDurationSeconds < 0.0F || a_config.burstFxDurationSeconds > 0.5F ||
            !std::isfinite(a_config.triggerSoundVolume) || a_config.triggerSoundVolume < 0.0F ||
            a_config.triggerSoundVolume > 2.0F) {
            SKSE::log::error("Configuration values are outside their supported ranges");
            return false;
        }
        return true;
    }

    [[nodiscard]] const char* BurstFxPresetName(DeathDeferred::ConfigService::BurstFxPreset a_preset) noexcept
    {
        using DeathDeferred::ConfigService::BurstFxPreset;
        switch (a_preset) {
        case BurstFxPreset::kSoulTrapCapture:
            return "SoulTrapCapture";
        case BurstFxPreset::kSoulTrapTarget:
            return "SoulTrapTarget";
        case BurstFxPreset::kAbsorbBlue:
            return "AbsorbBlue";
        case BurstFxPreset::kEtherealIntro:
            return "EtherealIntro";
        default:
            return "Unknown";
        }
    }

    [[nodiscard]] const char* TriggerSoundPresetName(
        DeathDeferred::ConfigService::TriggerSoundPreset a_preset) noexcept
    {
        using DeathDeferred::ConfigService::TriggerSoundPreset;
        switch (a_preset) {
        case TriggerSoundPreset::kWardBreak:
            return "WardBreak";
        case TriggerSoundPreset::kSoulTrapCapture:
            return "SoulTrapCapture";
        case TriggerSoundPreset::kSoulTrapShader:
            return "SoulTrapShader";
        case TriggerSoundPreset::kSoulGemOff:
            return "SoulGemOff";
        default:
            return "Unknown";
        }
    }
}

namespace DeathDeferred::ConfigService
{
    bool Load()
    {
        std::array<wchar_t, 32768> executablePath{};
        const auto pathLength =
            ::GetModuleFileNameW(nullptr, executablePath.data(), static_cast<std::uint32_t>(executablePath.size()));
        if (pathLength == 0 || pathLength >= executablePath.size()) {
            SKSE::log::error("Unable to resolve the Skyrim executable path for configuration loading");
            return false;
        }
        const auto executable = std::filesystem::path{ std::wstring_view{ executablePath.data(), pathLength } };
        const auto path = executable.parent_path() / "Data" / "SKSE" / "Plugins" / "DeathDeferred.ini";

        Document document;
        if (!ReadDocument(path, document)) {
            return false;
        }

        Config candidate{};
        bool valid = true;
        valid &= AssignIfPresent(document, "General", "bEnabled", candidate.enabled, ParseBool);
        valid &= AssignIfPresent(document, "General", "bRequireCombat", candidate.requireCombat, ParseBool);
        valid &= AssignIfPresent(document, "General", "uMaxTriggersPerWindow", candidate.maxTriggersPerWindow,
                                 ParseNumber<std::uint32_t>);
        valid &= AssignIfPresent(document, "General", "fResetWindowGameHours", candidate.resetWindowGameHours,
                                 ParseNumber<float>);
        valid &=
            AssignIfPresent(document, "General", "fCooldownSeconds", candidate.cooldownSeconds, ParseNumber<float>);
        valid &= AssignIfPresent(document, "General", "fInvulnerabilitySeconds", candidate.invulnerabilitySeconds,
                                 ParseNumber<float>);
        valid &= AssignIfPresent(document, "General", "fRestoreHealthPercent", candidate.restoreHealthPercent,
                                 ParseNumber<float>);
        valid &= AssignIfPresent(document, "Cost", "uBlackSoulGemCount", candidate.blackSoulGemCount,
                                 ParseNumber<std::uint32_t>);
        valid &= AssignIfPresent(document, "Cost", "uDragonSoulCount", candidate.dragonSoulCount,
                                 ParseNumber<std::uint32_t>);
        valid &= AssignIfPresent(document, "Cost", "uGoldCost", candidate.goldCost, ParseNumber<std::uint32_t>);
        valid &= AssignIfPresent(document, "Cost", "bAllowBlackStar", candidate.allowBlackStar, ParseBool);
        valid &= AssignIfPresent(document, "Debuff", "uAttributeCountMin", candidate.attributeCountMin,
                                 ParseNumber<std::uint32_t>);
        valid &= AssignIfPresent(document, "Debuff", "uAttributeCountMax", candidate.attributeCountMax,
                                 ParseNumber<std::uint32_t>);
        valid &=
            AssignIfPresent(document, "Debuff", "fPenaltyPercentMin", candidate.penaltyPercentMin, ParseNumber<float>);
        valid &=
            AssignIfPresent(document, "Debuff", "fPenaltyPercentMax", candidate.penaltyPercentMax, ParseNumber<float>);
        valid &= AssignIfPresent(document, "Debuff", "fTotalPenaltyCapPercent", candidate.totalPenaltyCapPercent,
                                 ParseNumber<float>);
        valid &= AssignIfPresent(document, "Debuff", "fClearDelaySeconds", candidate.debuffClearDelaySeconds,
                                 ParseNumber<float>);
        valid &= AssignIfPresent(document, "Debuff", "bStackWithinCombat", candidate.stackWithinCombat, ParseBool);
        valid &= AssignIfPresent(document, "Visual", "bEnableFx", candidate.enableFx, ParseBool);
        valid &= AssignIfPresent(document, "Visual", "bEnableBurstFx", candidate.enableBurstFx, ParseBool);
        valid &= AssignIfPresent(document, "Visual", "fBurstFxDurationSeconds", candidate.burstFxDurationSeconds,
                                 ParseNumber<float>);
        valid &= AssignIfPresent(document, "Visual", "bShowNotification", candidate.showNotification, ParseBool);
        valid &= AssignIfPresent(document, "Audio", "bEnableTriggerSound", candidate.enableTriggerSound, ParseBool);
        valid &= AssignIfPresent(document, "Audio", "fTriggerSoundVolume", candidate.triggerSoundVolume,
                                 ParseNumber<float>);
        valid &= AssignIfPresent(document, "Audio", "bLayerTriggerSoundGain", candidate.layerTriggerSoundGain,
                                 ParseBool);

        if (const auto preset = Find(document, "Visual", "sBurstFxPreset")) {
            const auto value = Lower(*preset);
            if (value == "soultrapcapture") {
                candidate.burstFxPreset = BurstFxPreset::kSoulTrapCapture;
            } else if (value == "soultraptarget") {
                candidate.burstFxPreset = BurstFxPreset::kSoulTrapTarget;
            } else if (value == "absorbblue") {
                candidate.burstFxPreset = BurstFxPreset::kAbsorbBlue;
            } else if (value == "etherealintro") {
                candidate.burstFxPreset = BurstFxPreset::kEtherealIntro;
            } else {
                SKSE::log::error("Unknown [Visual] sBurstFxPreset = {}", *preset);
                valid = false;
            }
        }

        if (const auto preset = Find(document, "Audio", "sTriggerSoundPreset")) {
            const auto value = Lower(*preset);
            if (value == "wardbreak") {
                candidate.triggerSoundPreset = TriggerSoundPreset::kWardBreak;
            } else if (value == "soultrapcapture") {
                candidate.triggerSoundPreset = TriggerSoundPreset::kSoulTrapCapture;
            } else if (value == "soultrapshader") {
                candidate.triggerSoundPreset = TriggerSoundPreset::kSoulTrapShader;
            } else if (value == "soulgemoff") {
                candidate.triggerSoundPreset = TriggerSoundPreset::kSoulGemOff;
            } else {
                SKSE::log::error("Unknown [Audio] sTriggerSoundPreset = {}", *preset);
                valid = false;
            }
        }

        if (const auto mode = Find(document, "Cost", "sMode")) {
            const auto parsed = ParseCostMode(*mode, true);
            if (!parsed) {
                SKSE::log::error("Unknown [Cost] sMode = {}", *mode);
                valid = false;
            } else {
                candidate.costMode = *parsed;
            }
        }

        if (const auto fallbackOrder = Find(document, "Cost", "sFallbackOrder")) {
            if (!ParseFallbackOrder(*fallbackOrder, candidate.fallbackOrder)) {
                SKSE::log::error("Invalid [Cost] sFallbackOrder = {}; expected each resource exactly once", *fallbackOrder);
                valid = false;
            }
        }

        if (!valid || !Validate(candidate)) {
            SKSE::log::error("Configuration reload rejected; previous values remain active");
            return false;
        }

        activeConfig = candidate;
        SKSE::log::info("Configuration loaded: enabled={}, requireCombat={}, restore={:.1f}%, protection={:.3f}s, "
                        "cooldown={:.3f}s, maxTriggers={}, resetHours={:.3f}, costMode={}, "
                        "fallbackOrder={}>{}>{}, debuffCount={}-{}, "
                        "debuffPenalty={:.1f}-{:.1f}%, debuffCap={:.1f}%, debuffClear={:.3f}s, protectionFx={}, "
                        "protectionFxDuration={:.3f}s, burstFx={}({}), burstFxDuration={:.3f}s, sound={}({}), "
                        "soundVolume={:.2f}, layeredGain={}, notification={}",
                        candidate.enabled, candidate.requireCombat, candidate.restoreHealthPercent,
                        candidate.invulnerabilitySeconds, candidate.cooldownSeconds, candidate.maxTriggersPerWindow,
                        candidate.resetWindowGameHours, CostModeName(candidate.costMode),
                        CostModeName(candidate.fallbackOrder[0]), CostModeName(candidate.fallbackOrder[1]),
                        CostModeName(candidate.fallbackOrder[2]), candidate.attributeCountMin, candidate.attributeCountMax,
                        candidate.penaltyPercentMin, candidate.penaltyPercentMax,
                        candidate.totalPenaltyCapPercent, candidate.debuffClearDelaySeconds, candidate.enableFx,
                        candidate.invulnerabilitySeconds, candidate.enableBurstFx,
                        BurstFxPresetName(candidate.burstFxPreset), candidate.burstFxDurationSeconds,
                        candidate.enableTriggerSound, TriggerSoundPresetName(candidate.triggerSoundPreset),
                        candidate.triggerSoundVolume, candidate.layerTriggerSoundGain, candidate.showNotification);
        return true;
    }

    const Config& Get() noexcept
    {
        return activeConfig;
    }

    const char* CostModeName(CostMode a_mode) noexcept
    {
        switch (a_mode) {
        case CostMode::kFilledBlackSoulGem:
            return "FilledBlackSoulGem";
        case CostMode::kDragonSoul:
            return "DragonSoul";
        case CostMode::kGold:
            return "Gold";
        case CostMode::kFallback:
            return "Fallback";
        default:
            return "Unknown";
        }
    }
}
