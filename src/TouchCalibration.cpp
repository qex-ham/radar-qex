#include "TouchCalibration.h"
#include <Preferences.h>
#include "Theme.h"

namespace
{
    constexpr const char* NVS_NAMESPACE = "touchcal";
    constexpr const char* NVS_KEY = "params";
    constexpr size_t PARAM_COUNT = 8; // LovyanGFX calibrateTouch() emits exactly 8 uint16_t
    constexpr size_t PARAM_BYTES = PARAM_COUNT * sizeof(uint16_t);

    bool LoadParams(uint16_t* params)
    {
        Preferences prefs;
        prefs.begin(NVS_NAMESPACE, true);
        const bool ok = prefs.getBytesLength(NVS_KEY) == PARAM_BYTES
                     && prefs.getBytes(NVS_KEY, params, PARAM_BYTES) == PARAM_BYTES;
        prefs.end();
        return ok;
    }

    void SaveParams(const uint16_t* params)
    {
        Preferences prefs;
        prefs.begin(NVS_NAMESPACE, false);
        prefs.putBytes(NVS_KEY, params, PARAM_BYTES);
        prefs.end();
    }

    void RunInteractive(LGFX& tft, uint16_t* params)
    {
        const uint32_t fg = Theme::Primary(255);
        const uint32_t bg = lgfx::color888(0, 0, 0);

        tft.fillScreen(bg);
        tft.setTextColor(fg);
        tft.setTextSize(1);
        tft.setTextDatum(lgfx::textdatum::middle_center);
        tft.drawString("Screen calibration", tft.width() / 2, tft.height() / 2 - 20);
        tft.drawString("Tap the centre of each target", tft.width() / 2, tft.height() / 2);
        tft.setTextDatum(lgfx::textdatum::top_left); // restore default datum for the rest of the UI

        // draws a crosshair target in each corner in turn and blocks until all are tapped
        tft.calibrateTouch(params, fg, bg, 20);
    }
}

void TouchCalibration::LoadOrCalibrate(LGFX& tft, bool forceRecalibrate)
{
    uint16_t params[PARAM_COUNT];

    if (!forceRecalibrate && LoadParams(params)) {
        Serial.print("[TouchCalibration] loaded stored params:");
        for (size_t i = 0; i < PARAM_COUNT; i++) Serial.printf(" %u", params[i]);
        Serial.println();
        tft.setTouchCalibrate(params);
        return;
    }
    Serial.printf("[TouchCalibration] running interactive calibration (forced=%d)\n", forceRecalibrate);

    RunInteractive(tft, params);
    SaveParams(params);
    tft.setTouchCalibrate(params);
}
