#pragma once

#include <Arduino.h>
#include <LovyanGFX.hpp>

// Radar chrome palette, chosen once at boot from the stored "theme" config value.
//
// Every green in the UI is a pure-green colour - lgfx::color888(0, i, 0) - that only ever varies in
// intensity, so a theme is just a choice of which channel that intensity drives. Call Primary(i)
// wherever the old code said colour888(0, i, 0) and the whole UI follows the theme.
//
// Deliberately NOT themed: black backgrounds, the yellow QEX/cardinal/ring accents (yellow reads
// well over both palettes), and every aircraft colour - the altitude gradient, the emergency-squawk
// red and the military red all encode data rather than chrome, so recolouring them would change
// what the display means.
namespace Theme {

    enum class Palette { Green, Red };

    extern Palette active; // read by every draw call; written once by Initialise()

    void Initialise(const String& stored); // "red" selects the red palette; anything else stays green

    // the themed chrome colour at the given intensity: the old lgfx::color888(0, intensity, 0)
    inline uint32_t Primary(uint8_t intensity)
    {
        return active == Palette::Red
            ? lgfx::color888(intensity, 0, 0)
            : lgfx::color888(0, intensity, 0);
    }

}
