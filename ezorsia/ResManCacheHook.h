#pragma once

// Shared resource initialization hook: numbered WZ mounts are always enabled.
bool HookResourceInitialization(
    bool enable, int retainTimeMs, int nameSpaceCacheTimeMs, bool diagnostics);
