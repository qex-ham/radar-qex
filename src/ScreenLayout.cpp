#include "ScreenLayout.h"

namespace
{
    // The column anchors in ScreenLayout::Land were tuned against a 240px-tall landscape column.
    // Scaling them by the live height spreads them over a taller one; on the 2.8" the factor is
    // exactly 1, so every anchor keeps the value it has always had.
    constexpr int LAND_REFERENCE_H = 240;

    int Scaled(int y, int height) { return y * height / LAND_REFERENCE_H; }
}

void ScreenLayout::SetRadarSize(LGFX& tft, int size)
{
    const int w = tft.width();
    const int h = tft.height();

    Radar = size;
    RadarHalf = size / 2;

    if (Landscape) {
        // Flush to the left, centred in whatever height the square does not fill. At the natural
        // size that is the full height, so this is the same flush-top-left placement the 2.8" has
        // always had; it only ever moves when the heap forced a smaller square.
        RadarX = 0;
        RadarY = (h - size) / 2;
    } else {
        RadarX = (w - size) / 2;
        RadarY = PORTRAIT_HEADER_H + (h - PORTRAIT_HEADER_H - PORTRAIT_FOOTER_H - size) / 2;
    }

    // The chrome column abuts the square, so it has to follow it. Anchoring the column to the
    // panel width instead would leave a gap the width of whatever the heap took away.
    Land::COL_X = Radar;
    Land::COL_W = w - Radar;
    Land::COL_CX = Land::COL_X + Land::COL_W / 2;

    // COL_L/COL_R are the edges elements hang off - the wifi button on the left, the zoom buttons
    // and the weather refresh on the right - so they bound a centred content band rather than the
    // column itself. The column is only as wide as it is because the radar square gave up room to
    // the heap; letting the edges follow it would drag those controls apart from the text they
    // belong with, which are centred on COL_CX. The band scales like the vertical anchors do, so
    // on the 2.8" (an 80px column in a 240-tall frame) it is the whole column and nothing moves.
    const int band = Land::COL_W < Scaled(80, h) ? Land::COL_W : Scaled(80, h);
    const int bandX = Land::COL_CX - band / 2;
    Land::COL_L = bandX + 2;
    Land::COL_R = bandX + band - 2;
}

void ScreenLayout::Initialise(LGFX& tft)
{
    const int w = tft.width();
    const int h = tft.height();

    Landscape = w > h;
    StackedChromeButtons = (tft.Board() != BoardType::Cyd28);

    // Landscape: as tall as the screen. Portrait: as large as the width allows, unless the strips
    // above and below leave less room than that - which they never do on either panel, but the
    // min() keeps the square from overrunning the chrome if the strips are ever retuned.
    int natural;
    if (Landscape) {
        natural = h;
    } else {
        const int between = h - PORTRAIT_HEADER_H - PORTRAIT_FOOTER_H;
        natural = w < between ? w : between;
    }
    SetRadarSize(tft, natural);

    // Portrait modals keep the size they were drawn at and move by half the extra pixels, which
    // leaves them centred on a bigger panel and exactly where they were on the 2.8".
    PortraitOffX = (w - MODAL_BASE_W) / 2;
    PortraitOffY = (h - MODAL_BASE_H) / 2;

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
