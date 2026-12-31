// A crash in the camera behind a Skylander or vehicle while the level has no zone.
//
// sub_82E01FF0 (CRelativeCamera, every frame) takes two of its values, +148 and +152 of the state it fills, from the level's
// zone (CZoneInfo: the near and the far plane) when nothing else sets them: sub_82DF9528 hands it out. After a level change
// that was asked for but didn't begin there is none (three test runs, read of guest 0x38). The state is the camera's own and
// lives on, so without a zone the two keep what they were a frame ago, and the game goes on in the level it is in.

#include <rex/ppc/context.h>

// Before 0x82E02174 (lfs f0,56(r3)); true jumps over both.
bool RelativeCameraGuardHook(PPCRegister& r3) { return r3.u32 == 0; }

// The same missing zone in sub_83030A50 (CCharacterProgressionComponent), before 0x83030AC8 (lwz r10,88(r3)); true goes on
// as for a character that isn't below the zone's level: no bonus.
bool ProgressionZoneGuardHook(PPCRegister& r3) { return r3.u32 == 0; }
