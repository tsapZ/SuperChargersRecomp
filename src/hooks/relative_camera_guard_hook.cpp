// A crash when a level is left in the first moment of the vehicle's camera.
//
// sub_82E01FF0 (CRelativeCamera, every frame) takes two of its values, +148 and +152 of the state it fills, from the camera
// that is current when nothing else sets them: sub_82DF9528 hands it out, and right after a level was asked for there is
// none (two test runs, read of guest 0x38). The state is the camera's own and lives on, so without a current camera the
// two keep what they were a frame ago.

#include <rex/ppc/context.h>

// Before 0x82E02174 (lfs f0,56(r3)); true jumps over both.
bool RelativeCameraGuardHook(PPCRegister& r3) { return r3.u32 == 0; }
