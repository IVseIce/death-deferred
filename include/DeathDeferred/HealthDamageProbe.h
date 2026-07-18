#pragma once

namespace DeathDeferred::HealthDamageProbe
{
    // Phase 1 only: reads the candidate dispatch addresses without writing to
    // game memory. This is excluded from ordinary release builds.
    void Install();
}
