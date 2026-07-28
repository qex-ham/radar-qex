#include "WeatherManager.h"
#include "NetworkLock.h"
#include "Language.h"
#include "Theme.h"
#include "ScreenLayout.h"
#include "Units.h"
#include <ArduinoJson.h>

constexpr int FOOTER_Y_OFFSET = 14; // px above the bottom edge, matches the footer text baseline in main.cpp
constexpr int UPPER_LINE_OFFSET = 10; // px between the two footer lines; matches TimeManager's CLOCK_LINE_HEIGHT so temperature + time share a baseline
constexpr int CORNER_PADDING = 4;
constexpr int CORNER_REGION_WIDTH = 90;
constexpr int CORNER_REGION_HEIGHT = 12;

// Manual-refresh button. It sits just right of the temperature, inside the 12px row the temperature
// already owns: the widest reading ("-10C") ends at x=28, so x=32 clears it. It has to be drawn by
// WeatherManager rather than by the chrome, because Draw() clears this whole strip on every repaint
// and would otherwise wipe it.
constexpr int BTN_X = 32;
constexpr int BTN_SIZE = 12;
// 2px above the temperature row: the glyph reads better lifted off the baseline. Measured up from
// the bottom edge, so it tracks the footer strip on either panel - 292 on the 2.8", as before.
constexpr int BTN_ABOVE_BOTTOM = 28;

// The drawn button is small; the touch target around it is not. 12px is far too fiddly to hit on a
// resistive panel, so the hit box is more than twice that - and still clear of the QEX box.
constexpr int BTN_HIT_X = 26;
constexpr int BTN_HIT_ABOVE_BOTTOM = 32;
constexpr int BTN_HIT_W = 30;
constexpr int BTN_HIT_H = 24;

// Landscape: the refresh button sits at the right end of the temperature row, in the chrome column.
// Resolved per call rather than up front, because the column anchors are only known once
// ScreenLayout::Initialise() has seen the panel.
static int LandBtnX() { return ScreenLayout::Land::COL_R - BTN_SIZE; }
static int LandBtnY() { return ScreenLayout::Land::WEATHER_TEMP_Y - 2; } // lifted 2px like the portrait one
constexpr int LAND_BTN_HIT_W = 22;
constexpr int LAND_BTN_HIT_H = 24;

constexpr unsigned long FEEDBACK_MS = 1500; // how long the "updated"/"failed" state stays on screen

// 8-point compass, in whichever language the radar's own cardinal letters are using - the two tables
// live apart (Language.cpp), so letting them drift would have the radar saying "E" while the wind
// says "L".
static const char* CardinalPoint(float degrees)
{
    int index = static_cast<int>(roundf(degrees / 45.0f)) % 8; // 8 wraps back to N
    if (index < 0) index += 8;
    return Lang::WindPoint(index);
}

void WeatherManager::Initialise()
{
    lat = configServer.GetStoredDouble("latitude", 0.0);
    lon = configServer.GetStoredDouble("longitude", 0.0);
    apiKey = configServer.GetStoredString("owm-key");

    const String source = configServer.GetStoredString("weather-source");
    if (!source.isEmpty()) weatherSource = source;

    windAsCardinal = (configServer.GetStoredString("wind-format", "degrees") == "cardinal");
}

bool WeatherManager::FetchFromOpenWeatherMap()
{
    JsonDocument doc;
    HttpResult result = http.Get(
        "https://api.openweathermap.org/data/2.5/weather",
        doc,
        {
            {"lat", String(lat, 6)},
            {"lon", String(lon, 6)},
            {"appid", apiKey},
            {"units", "metric"}
        }
    );

    if (!result.success) {
        Serial.print("[WARN] OpenWeatherMap API request failed: ");
        Serial.println(result.errorMessage);
        return false;
    }

    temperatureC = doc["main"]["temp"] | 0.0f;
    windSpeedKmh = (doc["wind"]["speed"] | 0.0f) * 3.6f; // OWM "metric" units returns wind speed in m/s
    windDirectionDeg = doc["wind"]["deg"] | 0.0f;
    return true;
}

bool WeatherManager::FetchFromOpenMeteo()
{
    JsonDocument doc;
    HttpResult result = http.Get(
        "https://api.open-meteo.com/v1/forecast",
        doc,
        {
            {"latitude", String(lat, 6)},
            {"longitude", String(lon, 6)},
            {"current_weather", "true"},
            {"windspeed_unit", "kmh"}
        }
    );

    if (!result.success) {
        Serial.print("[WARN] Open-Meteo API request failed: ");
        Serial.println(result.errorMessage);
        return false;
    }

    temperatureC = doc["current_weather"]["temperature"] | 0.0f;
    windSpeedKmh = doc["current_weather"]["windspeed"] | 0.0f; // already km/h - requested via windspeed_unit=kmh
    windDirectionDeg = doc["current_weather"]["winddirection"] | 0.0f;
    return true;
}

bool WeatherManager::Fetch()
{
    // covers the HTTP round-trip AND the JSON parse inside Fetch* - both are heap-heavy and must
    // not overlap AircraftManager's background fetch task's own fetch+parse (see NetworkLock.h)
    const NetworkLock lock;
    return (weatherSource == "open-meteo") ? FetchFromOpenMeteo() : FetchFromOpenWeatherMap();
}

void WeatherManager::Update()
{
    // let the "updated"/"failed" flash expire back into the plain button
    if ((refreshState == RefreshState::Ok || refreshState == RefreshState::Failed)
        && (long)(millis() - feedbackUntil) >= 0) {
        refreshState = RefreshState::Idle;
        dirty = true;
    }

    const bool needsApiKey = weatherSource != "open-meteo";
    if (needsApiKey && apiKey.isEmpty()) return;

    const unsigned long now = millis();
    if (now - lastFetch < (lastFetchOk ? fetchInterval : retryInterval)) return;
    lastFetch = now;

    lastFetchOk = Fetch();
    if (lastFetchOk) dirty = true;
}

void WeatherManager::ForceRefresh()
{
    const bool needsApiKey = weatherSource != "open-meteo";
    if (needsApiKey && apiKey.isEmpty()) return; // no key, nothing to fetch with - the button would lie

    // Paint the "working" state BEFORE the fetch, not after. The round-trip below blocks the render
    // loop for a second or two (a full TLS handshake - the same price the 10-minute poll already
    // pays), so without this the screen would simply freeze with no explanation for the tap.
    refreshState = RefreshState::Fetching;
    DrawRefreshButton();

    lastFetchOk = Fetch();
    lastFetch = millis(); // a manual refresh restarts the 10-minute clock; no point polling again straight away

    refreshState = lastFetchOk ? RefreshState::Ok : RefreshState::Failed;
    feedbackUntil = millis() + FEEDBACK_MS;
    dirty = true; // repaints the readings and the button in its new state
}

bool WeatherManager::IsRefreshButtonPressed(int screenX, int screenY) const
{
    if (ScreenLayout::IsLandscape(tft)) {
        const int hitX = LandBtnX() - 4;
        const int hitY = LandBtnY() - 4;
        return screenX >= hitX && screenX <= hitX + LAND_BTN_HIT_W
            && screenY >= hitY && screenY <= hitY + LAND_BTN_HIT_H;
    }
    const int hitY = tft.height() - BTN_HIT_ABOVE_BOTTOM;
    return screenX >= BTN_HIT_X && screenX <= BTN_HIT_X + BTN_HIT_W
        && screenY >= hitY && screenY <= hitY + BTN_HIT_H;
}

// A circular arrow, at 12px: an almost-closed ring with an arrowhead at the gap. The colour is the
// whole status indicator - there is no room down here for a word.
void WeatherManager::DrawRefreshButton()
{
    const bool landscape = ScreenLayout::IsLandscape(tft);
    const int btnX = landscape ? LandBtnX() : BTN_X;
    const int btnY = landscape ? LandBtnY() : tft.height() - BTN_ABOVE_BOTTOM;
    const int cx = btnX + BTN_SIZE / 2;
    const int cy = btnY + BTN_SIZE / 2;

    uint32_t colour;
    switch (refreshState) {
        case RefreshState::Fetching: colour = lgfx::color888(255, 255, 0); break; // yellow: working
        case RefreshState::Ok:       colour = Theme::Primary(255);         break; // bright: just updated
        case RefreshState::Failed:   colour = lgfx::color888(255, 0, 0);   break; // red: the fetch failed
        default:                     colour = Theme::Primary(120);         break; // dim: idle, same weight as the readings
    }

    tft.fillRect(btnX, btnY, BTN_SIZE, BTN_SIZE, lgfx::color888(0, 0, 0));
    tft.drawArc(cx, cy, 3, 4, 40, 320, colour);
    tft.fillTriangle(cx + 5, cy - 1, cx + 1, cy - 1, cx + 3, cy - 4, colour);
}

void WeatherManager::Draw()
{
    if (!dirty) return;
    dirty = false;

    tft.setTextSize(1);
    tft.setTextColor(Theme::Primary(120));

    const String tempText = String((int)roundf(temperatureC)) + "C";
    const String windDir = windAsCardinal
        ? String(CardinalPoint(windDirectionDeg))
        : String((int)roundf(windDirectionDeg)) + "deg";
    const String windText = windDir + " " + Units::WindSpeed(windSpeedKmh);

    if (ScreenLayout::IsLandscape(tft)) {
        using namespace ScreenLayout::Land;
        // temperature then wind, centred on their own rows in the chrome column
        tft.fillRect(COL_X, WEATHER_TEMP_Y - 2, COL_W, CORNER_REGION_HEIGHT, lgfx::color888(0, 0, 0));
        tft.drawCentreString(tempText, COL_CX, WEATHER_TEMP_Y);
        tft.fillRect(COL_X, WEATHER_WIND_Y - 2, COL_W, CORNER_REGION_HEIGHT, lgfx::color888(0, 0, 0));
        tft.drawCentreString(windText, COL_CX, WEATHER_WIND_Y);
        DrawRefreshButton(); // last: the fillRects above overlap the button's row
        return;
    }

    const int footerY = tft.height() - FOOTER_Y_OFFSET; // lower line (wind)
    const int upperY = footerY - UPPER_LINE_OFFSET;      // upper line (temperature)

    // temperature, left column / upper line (moved here from bottom-right, into the old time spot)
    tft.fillRect(0, upperY - 2, CORNER_REGION_WIDTH, CORNER_REGION_HEIGHT, lgfx::color888(0, 0, 0));
    tft.drawString(tempText, CORNER_PADDING, upperY);

    // wind speed + direction, left column / lower line (unchanged). Direction shown as degrees or
    // as a cardinal point per the "wind-format" config.
    tft.fillRect(0, footerY - 2, CORNER_REGION_WIDTH, CORNER_REGION_HEIGHT, lgfx::color888(0, 0, 0));
    tft.drawString(windText, CORNER_PADDING, footerY);

    // last: both fillRects above overlap the button's row, so drawing it any earlier would erase it
    DrawRefreshButton();
}
