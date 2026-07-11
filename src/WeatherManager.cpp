#include "WeatherManager.h"
#include "NetworkLock.h"
#include "Theme.h"
#include <ArduinoJson.h>

constexpr int FOOTER_Y_OFFSET = 14; // px above the bottom edge, matches the footer text baseline in main.cpp
constexpr int UPPER_LINE_OFFSET = 10; // px between the two footer lines; matches TimeManager's CLOCK_LINE_HEIGHT so temperature + time share a baseline
constexpr int CORNER_PADDING = 4;
constexpr int CORNER_REGION_WIDTH = 90;
constexpr int CORNER_REGION_HEIGHT = 12;

// 8-point compass in the same Portuguese convention as the radar (L=Leste/East, O=Oeste/West)
static const char* CardinalPoint(float degrees)
{
    static const char* points[] = { "N", "NE", "L", "SE", "S", "SO", "O", "NO" };
    int index = static_cast<int>(roundf(degrees / 45.0f)) % 8; // 8 wraps back to N
    if (index < 0) index += 8;
    return points[index];
}

void WeatherManager::Initialise()
{
    lat = configServer.GetStoredString("latitude").toDouble();
    lon = configServer.GetStoredString("longitude").toDouble();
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

void WeatherManager::Update()
{
    const bool needsApiKey = weatherSource != "open-meteo";
    if (needsApiKey && apiKey.isEmpty()) return;

    const unsigned long now = millis();
    if (now - lastFetch < (lastFetchOk ? fetchInterval : retryInterval)) return;
    lastFetch = now;

    // covers the HTTP round-trip AND the JSON parse inside Fetch* - both are heap-heavy and must
    // not overlap AircraftManager's background fetch task's own fetch+parse (see NetworkLock.h)
    const NetworkLock lock;
    lastFetchOk = (weatherSource == "open-meteo") ? FetchFromOpenMeteo() : FetchFromOpenWeatherMap();

    if (lastFetchOk) dirty = true;
}

void WeatherManager::Draw()
{
    if (!dirty) return;
    dirty = false;

    const int footerY = tft.height() - FOOTER_Y_OFFSET; // lower line (wind)
    const int upperY = footerY - UPPER_LINE_OFFSET;      // upper line (temperature)

    tft.setTextSize(1);
    tft.setTextColor(Theme::Primary(120));

    // temperature, left column / upper line (moved here from bottom-right, into the old time spot)
    tft.fillRect(0, upperY - 2, CORNER_REGION_WIDTH, CORNER_REGION_HEIGHT, lgfx::color888(0, 0, 0));
    const String tempText = String((int)roundf(temperatureC)) + "C";
    tft.drawString(tempText, CORNER_PADDING, upperY);

    // wind speed + direction, left column / lower line (unchanged). Direction shown as degrees or
    // as a cardinal point per the "wind-format" config.
    tft.fillRect(0, footerY - 2, CORNER_REGION_WIDTH, CORNER_REGION_HEIGHT, lgfx::color888(0, 0, 0));
    const String windDir = windAsCardinal
        ? String(CardinalPoint(windDirectionDeg))
        : String((int)roundf(windDirectionDeg)) + "deg";
    const String windText = windDir + " " + String((int)roundf(windSpeedKmh)) + "km/h";
    tft.drawString(windText, CORNER_PADDING, footerY);
}
