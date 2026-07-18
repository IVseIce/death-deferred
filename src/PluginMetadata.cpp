#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>

using namespace std::literals;

SKSEPluginInfo(
    .Version = REL::Version{ DEATH_DEFERRED_VERSION_MAJOR, DEATH_DEFERRED_VERSION_MINOR, DEATH_DEFERRED_VERSION_PATCH, 0 },
    .Name = "DeathDeferred"sv,
    .Author = "Death Deferred Contributors"sv,
    .SupportEmail = ""sv,
    .StructCompatibility = SKSE::StructCompatibility::Independent,
    .RuntimeCompatibility = SKSE::VersionIndependence::AddressLibrary,
    .MinimumSKSEVersion = REL::Version{ 0, 0, 0, 0 }
)
