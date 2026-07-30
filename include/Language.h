#pragma once

#include <Arduino.h>

// On-screen text in English, Portuguese or Italian, chosen once at boot from the stored "language"
// config value - the same way Theme picks its palette.
//
// What is NOT translated, and why:
//   - The main radar screen. Once you take out the proper nouns (Flight Tracker, QEX, OpenSky,
//     adsb.lol), the units (km/h, m, C) and the user's own footer, the only language-dependent
//     thing left on it is the compass - which IS translated, below.
//   - The boot screens (touch calibration, WiFi connect, the setup portal). They can run before any
//     config exists, so there is no language to read yet. They are always English.
//     The new-version notice is the exception that proves the rule: it appears during boot too, but
//     only ever on an already-configured device, so its language is known and it IS translated.
//   - The date (fixed DD/MM/YYYY) and the units.
//
// Everything here is ASCII. The display font carries no accented glyphs - the same reason
// CityMapManager has to strip them from city names - so it's "Velocita", not "Velocita`".
namespace Lang {

    enum class Language { English, Portuguese, Italian };

    enum class Str {
        // aircraft detail screen
        AircraftInfo,
        Callsign,
        Country,
        Origin,
        Destination,
        BaroAlt,
        Velocity,
        Track,
        VertRate,
        Category,
        Back,
        SignalLostFor,

        // data-source modal, opened from the QEX button
        DataSources,
        AircraftAdsb,
        Weather,
        Cancel,
        Save,

        // WiFi reset confirmation
        ResetWifiTitle,
        ResetWifiLine1,
        ResetWifiLine2,
        ResetWifiForgetAll, // checkbox: also clear the remembered-network list, not just the portal's

        // new-firmware notice
        NewVersion,
        YouHave,
        DownloadAt,

        // the radar's four cardinal letters. N and S are the same everywhere; East and West are not
        // - Portuguese uses L (Leste) and O (Oeste), Italian uses E and O (Ovest), English E and W.
        CardinalNorth,
        CardinalSouth,
        CardinalEast,
        CardinalWest,

        Count
    };

    extern Language active; // read by every draw call; written once by Initialise()

    void Initialise(const String& stored); // "pt" or "it" select those; anything else stays English

    const char* T(Str id);

    // The 8-point compass for the wind readout: a SECOND table, independent of the radar's four
    // letters above. Index 0 is North, going clockwise. Both have to follow the same language, or
    // the radar would say "E" while the wind says "L".
    const char* WindPoint(int index);

}
