#pragma once

#include <string_view>

#ifndef DEATH_DEFERRED_VERSION_STRING
#    error "Death Deferred version must be supplied by CMake."
#endif

namespace DeathDeferred
{
    inline constexpr std::string_view kPluginName = "Death Deferred";
    inline constexpr std::string_view kPluginVersion = DEATH_DEFERRED_VERSION_STRING;

    void Initialize();
    void HandlePostLoad();
    void HandleDataLoaded();
    void HandleNewGame();
    void HandlePreLoadGame();
    void HandlePostLoadGame();
    void HandleRevert();
}
