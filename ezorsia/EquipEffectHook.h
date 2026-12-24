#pragma once

// Migrated cape effects. Reads EquipEff.img first; legacy ItemEff paths
// are only considered when they explicitly contain the modern /effect tree.
bool HookEquipEffects();
