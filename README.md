# Death Deferred

100% AI coding & writing, 0% human review.

Death Deferred is a lightweight native SKSE plugin that gives the player a configurable last chance when lethal damage is received in combat. It has no Papyrus scripts and does not add quests, aliases, or task-script hooks. The gameplay core is driven by one verified native damage hook and fails open when a required runtime check cannot be satisfied.

Implemented features:

- configurable lethal-hit interception while the player is in combat;
- filled black soul gem, dragon soul, or gold costs, with optional fallback order;
- health restoration, invulnerability/cooldown, trigger limits, and a 24-hour reset window;
- random Health/Magicka/Stamina penalties with stacking, cap, and out-of-combat clearing;
- SKSE co-save persistence for the trigger window;
- vanilla protection shader, burst FX, notification, and Ward Break (or another configured vanilla) sound;
- all gameplay settings in `DeathDeferred.ini`.

The support plugin `DeathDeferred.esp` is intentionally minimal (ESL-flagged, three magic effects and one ability). It supplies the vanilla-form records used by the native debuff implementation; the core does not depend on Papyrus.

## Compatibility

- **Skyrim SE 1.5.97:** tested in-game with SKSE and MO2.
- **Skyrim 1.6.x:** built through CommonLibSSE-NG runtime relocations and expected to be compatible, but not tested because I don't have a 1.6.x game installed.

Required runtime dependencies are the matching SKSE build and Address Library for SKSE Plugins. CommonLibSSE-NG is a build-time dependency only.

The hook covers normal negative Health changes. Direct `Kill()` calls, some scripted death paths, and certain killmove/decapitation paths can bypass it by design; `bInterceptDuringKillmove` is off by default. Damage from unattributed sources can be controlled with `bInterceptUnattributedHealthDamage`.

## Installation

Install the release archive through MO2 or Vortex. Its root contains exactly:

```text
DeathDeferred.esp
SKSE/Plugins/DeathDeferred.dll
SKSE/Plugins/DeathDeferred.ini
```

The INI is optional; if absent, built-in defaults are used. The plugin can be removed after exiting the game. Its only persistent data is a versioned SKSE co-save record for the trigger window; no Papyrus instances or quest state are created.

## Build

Prerequisites: CMake 3.24+, Visual Studio 2022 C++ Build Tools, vcpkg, and Git. Set `VCPKG_ROOT`, then run:

```powershell
.\scripts\Configure.ps1 -Configuration Release -VcpkgRoot 'C:\path\to\vcpkg' -Core
cmake --install out\build\ninja-multi-x64 --config Release --prefix release\DeathDeferred-1.0.0
```

The optional `-HealthDamageProbe` and `-AvgObserver` switches are diagnostic-only and should remain disabled for a release build. Regional download failures can be resolved by placing the requested archive in `out\vcpkg_downloads\` and rerunning the configure step.

## Testing notes

Use a disposable test save for regression checks. Verify three successful rescues, fourth-hit normal death, each resource mode, 24 in-game-hour reset, debuff clearing after combat, save/load cleanup, FX handoff, and trigger sound. The production package does not include diagnostic probes or prototype-only files.

The Chinese design document records the architecture and historical decisions; its implementation status is updated alongside releases.
