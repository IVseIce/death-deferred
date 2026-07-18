#include "DeathDeferred/FeedbackService.h"

#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>

namespace
{
    constexpr auto kSkyrimMaster = "Skyrim.esm";
    constexpr auto kHealingSpellLocalFormID = RE::FormID{ 0x00012FCC };
    constexpr auto kBurstShaderLocalFormIDs = std::array{
        RE::FormID{ 0x000506D7 },  // SoulTrapFXShader
        RE::FormID{ 0x00054223 },  // SoulTrapTargetActFXS
        RE::FormID{ 0x000ABF08 },  // AbsorbBlueFXS
        RE::FormID{ 0x000658E2 }   // GhostEtherealFXShaderIntro
    };
    constexpr auto kTriggerSoundLocalFormIDs = std::array{
        RE::FormID{ 0x0003D11A },  // MAGWardTestBreakSD
        RE::FormID{ 0x00056AC5 },  // MAGMysticismSoulTrapCaptureSD
        RE::FormID{ 0x00000E37 },  // MAGMysticismSoulTrapCaptureShader
        RE::FormID{ 0x000FF565 }   // QSTDA16SoulGemOff
    };

    RE::TESEffectShader* rescueShader = nullptr;
    std::array<RE::TESEffectShader*, kBurstShaderLocalFormIDs.size()> burstShaders{};
    std::array<RE::BGSSoundDescriptorForm*, kTriggerSoundLocalFormIDs.size()> triggerSounds{};
    std::optional<RE::BSSoundHandle> triggerSoundHandle;
    std::optional<RE::BSSoundHandle> triggerSoundOverlayHandle;

    std::jthread protectionFxWorker;
    std::atomic_uint64_t protectionFxGeneration{ 0 };
    std::mutex protectionFxWaitMutex;
    std::condition_variable_any protectionFxWaitCondition;

    template <class Enum> [[nodiscard]] constexpr std::size_t PresetIndex(Enum a_value) noexcept
    {
        return static_cast<std::size_t>(a_value);
    }

    void StopProtectionFxWorker() noexcept
    {
        try {
            if (protectionFxWorker.joinable()) {
                protectionFxWorker.request_stop();
                protectionFxWaitCondition.notify_all();
                protectionFxWorker.join();
            }
        } catch (...) {
        }
    }

    void CancelProtectionFxHandoff() noexcept
    {
        protectionFxGeneration.fetch_add(1, std::memory_order_acq_rel);
        StopProtectionFxWorker();
    }

    void ApplyProtectionFx(RE::PlayerCharacter* a_player, float a_durationSeconds) noexcept
    {
        if (!a_player || !rescueShader || a_durationSeconds <= 0.0F) {
            return;
        }
        try {
            static_cast<void>(a_player->ApplyEffectShader(rescueShader, a_durationSeconds));
        } catch (...) {
            try {
                SKSE::log::warn("Death Deferred protection FX application failed safely");
            } catch (...) {
            }
        }
    }

    bool ScheduleProtectionFxHandoff(float a_delaySeconds, float a_durationSeconds) noexcept
    {
        CancelProtectionFxHandoff();
        if (!rescueShader || a_delaySeconds <= 0.0F || a_durationSeconds <= 0.0F) {
            return false;
        }

        const auto generation = protectionFxGeneration.load(std::memory_order_acquire);
        try {
            protectionFxWorker = std::jthread(
                [generation, a_delaySeconds, a_durationSeconds](std::stop_token a_stopToken) {
                    std::unique_lock lock(protectionFxWaitMutex);
                    protectionFxWaitCondition.wait_for(
                        lock,
                        a_stopToken,
                        std::chrono::duration<float>{ a_delaySeconds },
                        [] { return false; });
                    lock.unlock();

                    if (a_stopToken.stop_requested() ||
                        generation != protectionFxGeneration.load(std::memory_order_acquire)) {
                        return;
                    }

                    const auto tasks = SKSE::GetTaskInterface();
                    if (!tasks) {
                        try {
                            SKSE::log::warn(
                                "Death Deferred protection FX handoff skipped: SKSE task interface unavailable");
                        } catch (...) {
                        }
                        return;
                    }

                    tasks->AddTask([generation, a_durationSeconds] {
                        if (generation != protectionFxGeneration.load(std::memory_order_acquire)) {
                            return;
                        }
                        ApplyProtectionFx(RE::PlayerCharacter::GetSingleton(), a_durationSeconds);
                    });
                });
            SKSE::log::info("Death Deferred protection FX handoff scheduled: delay={:.3f}s, duration={:.3f}s",
                            a_delaySeconds, a_durationSeconds);
            return true;
        } catch (...) {
            StopProtectionFxWorker();
            try {
                SKSE::log::warn("Death Deferred protection FX handoff could not be scheduled");
            } catch (...) {
            }
        }
        return false;
    }

    bool PlayTriggerSound(
        RE::PlayerCharacter* a_player,
        RE::BGSSoundDescriptorForm* a_sound,
        float a_volume,
        bool a_layerGain) noexcept
    {
        if (!a_player || !a_sound) {
            return false;
        }

        try {
            const auto audioManager = RE::BSAudioManager::GetSingleton();
            if (!audioManager) {
                SKSE::log::warn("Death Deferred trigger sound skipped: audio manager unavailable");
                return false;
            }

            const auto stopHandle = [](std::optional<RE::BSSoundHandle>& a_handle) {
                if (a_handle && a_handle->IsPlaying()) {
                    static_cast<void>(a_handle->Stop());
                }
                a_handle.reset();
            };
            stopHandle(triggerSoundHandle);
            stopHandle(triggerSoundOverlayHandle);

            const auto playOne = [&](float a_instanceVolume,
                                     std::optional<RE::BSSoundHandle>& a_destination) {
                RE::BSSoundHandle handle;
                if (!audioManager->BuildSoundDataFromDescriptor(handle, a_sound)) {
                    SKSE::log::warn("Death Deferred trigger sound build failed: form=0x{:08X}", a_sound->GetFormID());
                    return false;
                }

                if (auto* const player3D = a_player->Get3D()) {
                    handle.SetObjectToFollow(player3D);
                } else {
                    static_cast<void>(handle.SetPosition(a_player->GetPosition()));
                }

                const auto volumePrepared = handle.SetVolume(a_instanceVolume);
                if (!handle.Play()) {
                    SKSE::log::warn("Death Deferred trigger sound play failed: form=0x{:08X}", a_sound->GetFormID());
                    return false;
                }
                if (!volumePrepared && !handle.SetVolume(a_instanceVolume)) {
                    SKSE::log::warn(
                        "Death Deferred trigger sound volume could not be set: form=0x{:08X}, volume={:.2f}",
                        a_sound->GetFormID(), a_instanceVolume);
                }
                a_destination.emplace(handle);
                return true;
            };

            const auto layered = a_layerGain && a_volume > 1.0F;
            const auto primaryVolume = layered ? 1.0F : std::min(a_volume, 1.0F);
            const auto primaryPlayed = playOne(primaryVolume, triggerSoundHandle);
            auto overlayPlayed = false;
            if (layered) {
                overlayPlayed = playOne(a_volume - 1.0F, triggerSoundOverlayHandle);
            }

            if (primaryPlayed) {
                SKSE::log::info(
                    "Death Deferred trigger sound played: form=0x{:08X}, primary={}, overlay={}, requestedVolume={:.2f}, mode={}",
                    a_sound->GetFormID(), triggerSoundHandle->soundID,
                    overlayPlayed && triggerSoundOverlayHandle ? triggerSoundOverlayHandle->soundID : 0,
                    a_volume, layered ? "layered" : "single");
            }
            return primaryPlayed;
        } catch (...) {
            try {
                SKSE::log::warn("Death Deferred trigger sound failed safely");
            } catch (...) {
            }
        }
        return false;
    }
}

namespace DeathDeferred::FeedbackService
{
    bool Install() noexcept
    {
        try {
            const auto dataHandler = RE::TESDataHandler::GetSingleton();
            if (!dataHandler) {
                SKSE::log::warn("Death Deferred feedback disabled: TESDataHandler is unavailable");
                return false;
            }
            const auto healingSpell =
                dataHandler->LookupForm<RE::SpellItem>(kHealingSpellLocalFormID, kSkyrimMaster);
            if (!healingSpell) {
                SKSE::log::warn("Death Deferred FX disabled: Skyrim Healing spell 0x{:08X} was not found",
                                kHealingSpellLocalFormID);
            } else {
                for (auto* effect : healingSpell->effects) {
                    if (effect && effect->baseEffect && effect->baseEffect->data.effectShader) {
                        rescueShader = effect->baseEffect->data.effectShader;
                        break;
                    }
                }
            }
            if (!rescueShader) {
                SKSE::log::warn("Death Deferred FX disabled: Skyrim Healing spell has no effect shader");
            }

            for (std::size_t index = 0; index < kBurstShaderLocalFormIDs.size(); ++index) {
                burstShaders[index] =
                    dataHandler->LookupForm<RE::TESEffectShader>(kBurstShaderLocalFormIDs[index], kSkyrimMaster);
                if (!burstShaders[index]) {
                    SKSE::log::warn("Death Deferred burst FX candidate 0x{:08X} was not found",
                                    kBurstShaderLocalFormIDs[index]);
                }
            }
            for (std::size_t index = 0; index < kTriggerSoundLocalFormIDs.size(); ++index) {
                triggerSounds[index] = dataHandler->LookupForm<RE::BGSSoundDescriptorForm>(
                    kTriggerSoundLocalFormIDs[index], kSkyrimMaster);
                if (!triggerSounds[index]) {
                    SKSE::log::warn("Death Deferred trigger sound candidate 0x{:08X} was not found",
                                    kTriggerSoundLocalFormIDs[index]);
                }
            }

            SKSE::log::info("Death Deferred feedback service installed: protectionShader={}, burstShaders={}/{}, "
                            "triggerSounds={}/{}",
                            rescueShader ? rescueShader->GetFormID() : 0,
                            std::ranges::count_if(burstShaders, [](const auto* a_shader) { return a_shader != nullptr; }),
                            burstShaders.size(),
                            std::ranges::count_if(triggerSounds, [](const auto* a_sound) { return a_sound != nullptr; }),
                            triggerSounds.size());
            return rescueShader || std::ranges::any_of(burstShaders, [](const auto* a_shader) {
                       return a_shader != nullptr;
                   }) ||
                   std::ranges::any_of(triggerSounds, [](const auto* a_sound) { return a_sound != nullptr; });
        } catch (...) {
            try {
                SKSE::log::warn("Death Deferred FX disabled after an unexpected form-resolution failure");
            } catch (...) {
            }
            rescueShader = nullptr;
            burstShaders.fill(nullptr);
            triggerSounds.fill(nullptr);
            return false;
        }
    }

    void Trigger(
        RE::PlayerCharacter* a_player,
        const ConfigService::Config& a_config,
        ConfigService::CostMode a_consumedResource) noexcept
    {
        if (!a_player) {
            return;
        }

        try {
            CancelProtectionFxHandoff();
            bool burstApplied = false;
            if (a_config.enableBurstFx && a_config.burstFxDurationSeconds > 0.0F) {
                auto* const shader = burstShaders[PresetIndex(a_config.burstFxPreset)];
                if (shader) {
                    static_cast<void>(a_player->ApplyEffectShader(shader, a_config.burstFxDurationSeconds));
                    burstApplied = true;
                }
            }

            if (a_config.enableFx && rescueShader && a_config.invulnerabilitySeconds > 0.0F) {
                const auto handoffDelay = burstApplied ? a_config.burstFxDurationSeconds : 0.0F;
                const auto remainingDuration = a_config.invulnerabilitySeconds - handoffDelay;
                if (handoffDelay <= 0.0F || remainingDuration <= 0.0F ||
                    !ScheduleProtectionFxHandoff(handoffDelay, remainingDuration)) {
                    ApplyProtectionFx(a_player, a_config.invulnerabilitySeconds);
                }
            }
            if (a_config.enableTriggerSound) {
                auto* const sound = triggerSounds[PresetIndex(a_config.triggerSoundPreset)];
                static_cast<void>(PlayTriggerSound(
                    a_player, sound, a_config.triggerSoundVolume, a_config.layerTriggerSoundGain));
            }
            if (a_config.showNotification) {
                const auto notification = [&]() {
                    switch (a_consumedResource) {
                    case ConfigService::CostMode::kFilledBlackSoulGem:
                        return "Death Deferred!\nFilled Black Soul Gem Consumed";
                    case ConfigService::CostMode::kDragonSoul:
                        return "Death Deferred!\nDragon Soul Consumed";
                    case ConfigService::CostMode::kGold:
                        return "Death Deferred!\nGold Consumed";
                    default:
                        return "Death Deferred!\nResource Consumed";
                    }
                }();
                RE::DebugNotification(notification);
            }
        } catch (...) {
            try {
                SKSE::log::warn("Death Deferred trigger feedback failed safely");
            } catch (...) {
            }
        }
    }

    void Reset() noexcept
    {
        CancelProtectionFxHandoff();
        try {
            if (triggerSoundHandle && triggerSoundHandle->IsPlaying()) {
                static_cast<void>(triggerSoundHandle->Stop());
            }
            if (triggerSoundOverlayHandle && triggerSoundOverlayHandle->IsPlaying()) {
                static_cast<void>(triggerSoundOverlayHandle->Stop());
            }
            triggerSoundHandle.reset();
            triggerSoundOverlayHandle.reset();
        } catch (...) {
        }
    }
}
