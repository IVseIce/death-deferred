cmake_minimum_required(VERSION 3.24)

project(
    DeathDeferred
    VERSION 1.0.1
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(
    DEATH_DEFERRED_ENABLE_HEALTH_DAMAGE_PROBE
    "Install the Phase 1 health-damage observation hook. Not for normal builds."
    OFF
)

option(
    DEATH_DEFERRED_ENABLE_AVG_OBSERVER
    "Register a read-only player Health observer through Actor Value Generator. Not for normal builds."
    OFF
)

option(
    DEATH_DEFERRED_ENABLE_CORE
    "Install the Death Deferred lethal-damage interception and gameplay core."
    OFF
)

# CommonLibSSE-NG is supplied by the pinned custom vcpkg registry declared in
# vcpkg-configuration.json. Keep it outside this source tree's targets: the
# package owns its fmt/spdlog/rapidcsv dependency graph and stays reusable.
find_package(CommonLibSSE CONFIG REQUIRED)

set(DEATH_DEFERRED_SOURCES
    src/PluginMetadata.cpp
    src/Plugin.cpp
    include/DeathDeferred/Plugin.h
    src/HealthDamageProbe.cpp
    include/DeathDeferred/HealthDamageProbe.h
    src/ActorValueObserver.cpp
    include/DeathDeferred/ActorValueObserver.h
    src/LethalDamageHook.cpp
    include/DeathDeferred/LethalDamageHook.h
    src/ConfigService.cpp
    include/DeathDeferred/ConfigService.h
    src/ResourceService.cpp
    include/DeathDeferred/ResourceService.h
    src/TriggerController.cpp
    include/DeathDeferred/TriggerController.h
    src/SerializationService.cpp
    include/DeathDeferred/SerializationService.h
    src/DebuffService.cpp
    include/DeathDeferred/DebuffService.h
    src/FeedbackService.cpp
    include/DeathDeferred/FeedbackService.h
)

# The CommonLibSSE-NG vcpkg port currently provides a broken
# add_commonlibsse_plugin helper (it expands an include-directory variable as
# a literal path). PluginMetadata.cpp uses the same modern SKSEPluginInfo macro
# directly, while this normal CMake target retains the library's interface.
add_library(${PROJECT_NAME} SHARED ${DEATH_DEFERRED_SOURCES})
target_link_libraries(${PROJECT_NAME} PRIVATE CommonLibSSE::CommonLibSSE)

target_include_directories(
    ${PROJECT_NAME}
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_definitions(
    ${PROJECT_NAME}
    PRIVATE
        DEATH_DEFERRED_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
        DEATH_DEFERRED_VERSION_MINOR=${PROJECT_VERSION_MINOR}
        DEATH_DEFERRED_VERSION_PATCH=${PROJECT_VERSION_PATCH}
        DEATH_DEFERRED_VERSION_STRING="${PROJECT_VERSION}"
        DEATH_DEFERRED_ENABLE_HEALTH_DAMAGE_PROBE=$<BOOL:${DEATH_DEFERRED_ENABLE_HEALTH_DAMAGE_PROBE}>
        DEATH_DEFERRED_ENABLE_AVG_OBSERVER=$<BOOL:${DEATH_DEFERRED_ENABLE_AVG_OBSERVER}>
        DEATH_DEFERRED_ENABLE_CORE=$<BOOL:${DEATH_DEFERRED_ENABLE_CORE}>
)

if(MSVC)
    target_compile_options(
        ${PROJECT_NAME}
        PRIVATE
            /W4
            /WX
            /permissive-
            /Zc:preprocessor
            /utf-8
            /EHsc
    )
endif()

set_property(TARGET ${PROJECT_NAME} PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)

install(
    TARGETS ${PROJECT_NAME}
    RUNTIME DESTINATION "SKSE/Plugins"
)

install(
    FILES config/DeathDeferred.ini
    DESTINATION "SKSE/Plugins"
)

install(
    FILES plugin/DeathDeferred.esp
    DESTINATION "."
)
