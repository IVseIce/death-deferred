#include "DeathDeferred/Plugin.h"

#if DEATH_DEFERRED_ENABLE_HEALTH_DAMAGE_PROBE
#    include "DeathDeferred/HealthDamageProbe.h"
#endif

#if DEATH_DEFERRED_ENABLE_AVG_OBSERVER
#    include "DeathDeferred/ActorValueObserver.h"
#endif

#if DEATH_DEFERRED_ENABLE_CORE
#    include "DeathDeferred/ConfigService.h"
#    include "DeathDeferred/DebuffService.h"
#    include "DeathDeferred/FeedbackService.h"
#    include "DeathDeferred/LethalDamageHook.h"
#    include "DeathDeferred/SerializationService.h"
#    include "DeathDeferred/TriggerController.h"
#endif

#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <spdlog/sinks/basic_file_sink.h>

namespace
{
    bool InitializeLogging()
    {
        try {
            auto logPath = SKSE::log::log_directory();
            if (!logPath) {
                return false;
            }

            *logPath /= "DeathDeferred.log";
            auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(logPath->string(), true);
            auto logger = std::make_shared<spdlog::logger>("DeathDeferred", std::move(sink));
            logger->set_level(spdlog::level::info);
            logger->flush_on(spdlog::level::info);
            spdlog::set_default_logger(std::move(logger));
            return true;
        } catch (const spdlog::spdlog_ex&) {
            return false;
        }
    }

    void MessageHandler(SKSE::MessagingInterface::Message* a_message)
    {
        if (!a_message) {
            return;
        }

        switch (a_message->type) {
        case SKSE::MessagingInterface::kPostLoad:
            DeathDeferred::HandlePostLoad();
            break;
        case SKSE::MessagingInterface::kDataLoaded:
            DeathDeferred::HandleDataLoaded();
            break;
        case SKSE::MessagingInterface::kNewGame:
            DeathDeferred::HandleNewGame();
            break;
        case SKSE::MessagingInterface::kPreLoadGame:
            DeathDeferred::HandlePreLoadGame();
            break;
        case SKSE::MessagingInterface::kPostLoadGame:
            DeathDeferred::HandlePostLoadGame();
            break;
        case SKSE::MessagingInterface::kDeleteGame:
            DeathDeferred::HandleRevert();
            break;
        default:
            break;
        }
    }
} // namespace

namespace DeathDeferred
{
    void Initialize()
    {
        SKSE::log::info("{} v{} initialized", kPluginName, kPluginVersion);
    }

    void HandlePostLoad()
    {
        SKSE::log::info("SKSE post-load");

#if DEATH_DEFERRED_ENABLE_AVG_OBSERVER
        ActorValueObserver::Install();
#endif
    }

    void HandleDataLoaded()
    {
        SKSE::log::info("Data loaded");

#if DEATH_DEFERRED_ENABLE_AVG_OBSERVER
        ActorValueObserver::SetPlayer(RE::PlayerCharacter::GetSingleton());
#endif

#if DEATH_DEFERRED_ENABLE_HEALTH_DAMAGE_PROBE
        HealthDamageProbe::Install();
#endif

#if DEATH_DEFERRED_ENABLE_CORE
        TriggerController::SetGameplayReady(false);
        ConfigService::Load();
        if (!DebuffService::Install()) {
            SKSE::log::critical("Death Deferred disabled because the debuff service could not be installed");
            return;
        }
        static_cast<void>(FeedbackService::Install());
        DebuffService::Reset();
        LethalDamageHook::Install();
        LethalDamageHook::Reset();
#endif
    }

    void HandleNewGame()
    {
        SKSE::log::info("New game");

#if DEATH_DEFERRED_ENABLE_CORE
        TriggerController::SetGameplayReady(false);
        ConfigService::Load();
        DebuffService::Reset();
        FeedbackService::Reset();
        LethalDamageHook::Reset();
        TriggerController::SetGameplayReady(true);
#endif
    }

    void HandlePreLoadGame()
    {
        SKSE::log::info("Pre-load game");

#if DEATH_DEFERRED_ENABLE_CORE
        TriggerController::SetGameplayReady(false);
        DebuffService::Reset();
        FeedbackService::Reset();
        LethalDamageHook::Reset();
#endif
    }

    void HandlePostLoadGame()
    {
        SKSE::log::info("Post-load game");

#if DEATH_DEFERRED_ENABLE_CORE
        ConfigService::Load();
        DebuffService::Reset();
        FeedbackService::Reset();
        LethalDamageHook::ResetTransient();
        TriggerController::SetGameplayReady(true);
#endif
    }

    void HandleRevert()
    {
        SKSE::log::info("Game state reverted");

#if DEATH_DEFERRED_ENABLE_CORE
        TriggerController::SetGameplayReady(false);
        DebuffService::Reset();
        FeedbackService::Reset();
        LethalDamageHook::Reset();
#endif
    }
} // namespace DeathDeferred

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
    SKSE::Init(a_skse);
    if (!InitializeLogging()) {
        return false;
    }

    DeathDeferred::Initialize();

#if DEATH_DEFERRED_ENABLE_CORE
    if (!DeathDeferred::SerializationService::Install()) {
        return false;
    }
#endif

    const auto messaging = SKSE::GetMessagingInterface();
    if (!messaging || !messaging->RegisterListener(MessageHandler)) {
        SKSE::log::critical("Unable to register the SKSE messaging listener");
        return false;
    }

    SKSE::log::info("{} loaded", DeathDeferred::kPluginName);
    return true;
}
