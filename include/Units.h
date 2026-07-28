#pragma once

#include <Arduino.h>

// Formats the readings that have a unit attached, in whichever system the user picked.
//
// Everything the firmware stores is metric - see Aircraft.h, which normalises each source on the
// way in - so these are display-time conversions only. Nothing upstream of the screen changes, and
// no reading is ever converted twice.
//
// Each function returns the number AND its unit, because the two must not drift apart: a call site
// that formatted the value itself and appended a label separately would eventually be edited on one
// side only. `separator` is what goes between them ("" hugs the unit, " " spaces it), which is the
// one thing the call sites genuinely disagree about.
namespace Units
{
    enum class System
    {
        Metric,   // km/h, m, m/s, km - what every released version has shown
        Aviation, // kt, ft, ft/min, NM - what the instruments in the cockpit read
    };

    // Call once in setup(), before anything is drawn. Anything other than "aviation" means metric,
    // so an absent or unrecognised config value keeps the shipped behaviour.
    void Initialise(const String& stored);

    [[nodiscard]] System Active();

    // Metric output is byte-for-byte what the call sites produced before this existed, decimals
    // included. Aviation rounds to whole units, which is how altitudes and speeds are actually read.
    [[nodiscard]] String Speed(float metresPerSecond, const char* separator = "");
    [[nodiscard]] String Altitude(float metres, const char* separator = "");
    [[nodiscard]] String VerticalRate(float metresPerSecond, const char* separator = "");
    [[nodiscard]] String Distance(float kilometres, const char* separator = "");
    [[nodiscard]] String WindSpeed(float kilometresPerHour, const char* separator = "");
}
