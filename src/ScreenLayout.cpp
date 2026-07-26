#include "ScreenLayout.h"

namespace
{
    // The column anchors in ScreenLayout::Land were tuned against a 240px-tall landscape column.
    // Scaling them by the live height spreads them over a taller one; on the 2.8" the factor is
    // exactly 1, so every anchor keeps the value it has always had.
    constexpr int LAND_REFERENCE_H = 240;

    int Scaled(int y, int height) { return y * height / LAND_REFERENCE_H; }
}

void ScreenLayout::Initialise(LGFX& tft)
{
    const int w = tft.width();
    const int h = tft.height();

    Landscape = w > h;

    if (Landscape) {
        Radar = h;
        RadarX = 0;
        RadarY = 0;
    } else {
        // The square is as large as the width allows, unless the strips above and below leave less
        // room than that - which they never do on either panel, but the min() keeps the square from
        // ever overrunning the chrome if the strips are retuned.
        const int between = h - PORTRAIT_HEADER_H - PORTRAIT_FOOTER_H;
        Radar = w < between ? w : between;
        RadarX = (w - Radar) / 2;
        RadarY = PORTRAIT_HEADER_H + (between - Radar) / 2;
    }

    RadarHalf = Radar / 2;

    // Portrait modals keep the size they were drawn at and move by half the extra pixels, which
    // leaves them centred on a bigger panel and exactly where they were on the 2.8".
    PortraitOffX = (w - MODAL_BASE_W) / 2;
    PortraitOffY = (h - MODAL_BASE_H) / 2;

    Land::COL_X = Radar;
    Land::COL_W = w - Radar;
    Land::COL_CX = Land::COL_X + Land::COL_W / 2;
    Land::COL_L = Land::COL_X + 2;
    Land::COL_R = w - 2;

    Land::WIFI_Y = Scaled(4, h);
    Land::TITLE_Y = Scaled(34, h);
    Land::VERSION_Y = Scaled(60, h);
    Land::UPDATE_Y = Scaled(72, h);
    Land::IP_Y = Scaled(88, h);
    Land::CITY_Y = Scaled(98, h);
    Land::QEX_Y = Scaled(116, h);
    Land::SQUAWK_Y = Scaled(138, h);
    Land::SOURCE_ADSB_Y = Scaled(150, h);
    Land::SOURCE_WX_Y = Scaled(160, h);
    Land::WEATHER_TEMP_Y = Scaled(180, h);
    Land::WEATHER_WIND_Y = Scaled(190, h);
    Land::CLOCK_TIME_Y = Scaled(208, h);
    Land::CLOCK_DATE_Y = Scaled(218, h);
    Land::FOOTER_Y = Scaled(230, h);

    Serial.printf("[ScreenLayout] %dx%d %s, radar %dpx at (%d,%d)\n",
                  w, h, Landscape ? "landscape" : "portrait", Radar, RadarX, RadarY);
}
