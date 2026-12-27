#ifndef FLAME_PATCH_IMP_HAUL_PATHING_H
#define FLAME_PATCH_IMP_HAUL_PATHING_H

#include <cstdint>

namespace patch::smart_imp_haul_pathing {

    // Synchronous nextState bridge set by Hook A (0x004718BB) around 0x004D0F60
    // and unconditionally reset to -1 immediately on return (zero cross-tick state).
    extern volatile int g_pendingGotoNextState;

    // True when flame:smart-imp-haul-pathing is ON and !patch::original_compatible::enable.
    bool enabled();

    // Reset per-match telemetry counters and g_pendingGotoNextState (called from resetEngineGameplayFixes).
    void reset();

    // Hook B (0x004D5150) entry point (__cdecl):
    // Returns 1 when a weighted 2D path was written to outBuf (0x006ECB18),
    // or 0 to fall back transparently to vanilla 0x004D0E10.
    int __cdecl impHaulTryCalcPath(void *nav, int32_t *outBuf,
                                   int32_t startX16, int32_t startY16,
                                   int32_t endX16, int32_t endY16);

}  // namespace patch::smart_imp_haul_pathing

#endif  // FLAME_PATCH_IMP_HAUL_PATHING_H
