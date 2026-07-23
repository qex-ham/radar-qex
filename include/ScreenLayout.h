#pragma once

#include "LGFX.h"

// Single source of truth for where the chrome (everything that isn't the 240x240 radar sprite) sits.
//
// Portrait (240x320): the radar square is full-width at the top (below a 34px header strip) and the
// chrome lives in the header strip and the ~46px footer strip below the square.
//
// Landscape (320x240): the square is exactly as tall as the screen, so there is no header/footer
// strip. The square is pushed flush to the left edge and ALL chrome is stacked into an 80px column
// on the right (x 240..320). Every landscape coordinate below is anchored to that column.
namespace ScreenLayout
{
    inline bool IsLandscape(LGFX& tft) { return tft.width() > tft.height(); }

    // The 80px right-hand chrome column used in landscape, with vertical anchors laid out top -> bottom.
    // Kept here (not scattered across files) so the elements that share the column - drawn by main.cpp,
    // AircraftManager, WeatherManager and TimeManager at different times - never overlap each other.
    namespace Land
    {
        constexpr int COL_X  = 240; // left edge of the column (== radar square width, so it abuts the square)
        constexpr int COL_W  = 80;
        constexpr int COL_CX = 280; // column centre, for centred text/buttons
        constexpr int COL_L  = 242; // left text anchor (2px pad inside the column)
        constexpr int COL_R  = 318; // right text anchor (2px pad from the screen edge)

        constexpr int WIFI_Y        = 4;   // wifi button (left) + zoom buttons (right) share this top row
        constexpr int TITLE_Y       = 34;  // "Flight" / "Tracker" stacked on two lines, 12px apart
        constexpr int TITLE_LINE_H  = 12;
        constexpr int VERSION_Y     = 60;
        constexpr int UPDATE_Y      = 72;  // "! v.." newer-firmware badge (only drawn when an update exists)
        constexpr int IP_Y          = 88;
        constexpr int CITY_Y        = 98;
        constexpr int QEX_Y         = 116; // QEX button frame top
        constexpr int QEX_H         = 18;
        constexpr int SQUAWK_Y      = 138; // emergency squawk banner (own row here, unlike portrait)
        constexpr int SOURCE_ADSB_Y = 150; // ADS-B source name
        constexpr int SOURCE_WX_Y   = 160; // weather source name
        constexpr int WEATHER_TEMP_Y = 180;
        constexpr int WEATHER_WIND_Y = 190;
        constexpr int CLOCK_TIME_Y   = 208;
        constexpr int CLOCK_DATE_Y   = 218;
        constexpr int FOOTER_Y       = 230;
    }
}
