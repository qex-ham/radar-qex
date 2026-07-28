#pragma once

#include "LGFX.h"

// Single source of truth for the radar square's geometry and for where the chrome (everything that
// isn't that square) sits. Every value is filled in by Initialise() from the panel's live size, so
// the same code lays out both boards.
//
// Portrait: the radar square is full-width, below a header strip and above a footer strip, and is
// centred in whatever vertical space those two leave over.
//   2.8" (240x320): 34px header + 240px square + 46px footer = 320. Exactly fills the screen.
//   3.5" (320x480): 34px header + 320px square + 46px footer = 400, so the square is nudged down by
//                   the leftover 40px and sits centred between the strips.
//
// Landscape: the square is exactly as tall as the screen and flush to the top-left, and ALL chrome
// is stacked into the column to its right.
//   2.8" (320x240): 240px square + an 80px column.
//   3.5" (480x320): 320px square + a 160px column.
//
// The vertical anchors inside that column are scaled from the 240px-tall column they were tuned
// for, so a taller column spreads them out rather than leaving everything bunched at the top.
//
// These are inline variables rather than functions purely so that the call sites - which read them
// as plain names, often through `using namespace ScreenLayout::Land` - did not all have to change
// when they stopped being compile-time constants.
namespace ScreenLayout
{
    // Height of the strips reserved above and below the radar square in portrait. The footer strip
    // holds three rows (source labels, temperature/time, wind/date/footer text) and the header
    // holds the title block.
    constexpr int PORTRAIT_HEADER_H = 34;
    constexpr int PORTRAIT_FOOTER_H = 46;

    // The frame the portrait modals (DIALOG_*/DS_* in main.cpp) were laid out against. On a bigger
    // panel they keep that size and are shifted by half the extra pixels instead of being restyled.
    constexpr int MODAL_BASE_W = 240;
    constexpr int MODAL_BASE_H = 320;

    inline bool Landscape = false;

    // Landscape only: stack the wifi and zoom buttons vertically against the screen's right edge
    // instead of hanging one off each side of the chrome column.
    //
    // Keyed on the board model rather than on any measurement of the panel, because the reason the
    // 2.8" keeps the side-by-side arrangement is not geometric - it is that its layout is already
    // published and matching it exactly is a promise to existing users. A wider column merely made
    // the old arrangement look stretched on the 3.5"; it did not break it.
    inline bool StackedChromeButtons = false;
    inline int Radar = 240;      // edge of the radar square, in px
    inline int RadarHalf = 120;  // Radar / 2
    inline int RadarX = 0;       // where the sprite is pushed
    inline int RadarY = 34;
    inline int PortraitOffX = 0; // portrait modal shift; 0 on the 2.8"
    inline int PortraitOffY = 0;

    // Call once in setup(), after tft.init()/setRotation() and before anything is drawn or the
    // radar sprite is created.
    void Initialise(LGFX& tft);

    // Re-places the radar square, and the chrome that abuts it, for a square of `size`. Call this
    // if the sprite ends up smaller than Initialise() asked for - the heap can refuse the ideal
    // size (see setup()), and the chrome column has to follow the square rather than sit where the
    // original size would have put it, or a gap opens between them.
    void SetRadarSize(LGFX& tft, int size);

    inline bool IsLandscape(LGFX& tft) { return tft.width() > tft.height(); }

    // The chrome column used in landscape, with vertical anchors laid out top -> bottom. Kept here
    // (not scattered across files) so the elements that share the column - drawn by main.cpp,
    // AircraftManager, WeatherManager and TimeManager at different times - never overlap each other.
    namespace Land
    {
        inline int COL_X = 240;  // left edge of the column (== radar square width, so it abuts the square)
        inline int COL_W = 80;
        inline int COL_CX = 280; // column centre, for centred text/buttons
        inline int COL_L = 242;  // left text anchor (2px pad inside the column)
        inline int COL_R = 318;  // right text anchor (2px pad from the screen edge)

        constexpr int TITLE_LINE_H = 12;
        constexpr int QEX_H = 18;

        inline int WIFI_Y = 4;         // wifi button (left) + zoom buttons (right) share this top row
        inline int TITLE_Y = 34;       // "Flight" / "Tracker" stacked on two lines, TITLE_LINE_H apart
        inline int VERSION_Y = 60;
        inline int UPDATE_Y = 72;      // "! v.." newer-firmware badge (only drawn when an update exists)
        inline int IP_Y = 88;
        inline int CITY_Y = 98;
        inline int QEX_Y = 116;        // QEX button frame top
        inline int SQUAWK_Y = 138;     // emergency squawk banner (own row here, unlike portrait)
        inline int SOURCE_ADSB_Y = 150;
        inline int SOURCE_WX_Y = 160;
        inline int WEATHER_TEMP_Y = 180;
        inline int WEATHER_WIND_Y = 190;
        inline int CLOCK_TIME_Y = 208;
        inline int CLOCK_DATE_Y = 218;
        inline int FOOTER_Y = 230;
    }
}
