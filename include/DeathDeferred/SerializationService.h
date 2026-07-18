#pragma once

namespace DeathDeferred::SerializationService
{
    // Registers a compact, versioned SKSE co-save record. The record contains
    // no form IDs or game object pointers and is ignored when the DLL is absent.
    bool Install();
}
