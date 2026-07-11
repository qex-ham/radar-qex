#pragma once

#include "LGFX.h"

// Per-panel resistive-touch (XPT2046) calibration. The hardcoded x/y min/max in LGFX.h are only
// rough generic defaults; every CYD panel differs slightly, which is what makes taps land off the
// drawn buttons/aircraft. This runs LovyanGFX's interactive corner-tap routine once, stores the
// resulting 8 calibration values in NVS, and reapplies them on every subsequent boot.
namespace TouchCalibration
{
    // Call once in setup(), after tft.init()/setRotation() and before any touch is read.
    // - stored values present and forceRecalibrate == false -> applies them, returns immediately
    // - otherwise -> runs the on-screen "tap each corner" routine, then persists + applies it
    // (so first boot on a fresh device self-calibrates, and holding a finger on the screen during
    //  boot forces a redo).
    void LoadOrCalibrate(LGFX& tft, bool forceRecalibrate);
}
