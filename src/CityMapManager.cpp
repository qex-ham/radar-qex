#include "CityMapManager.h"
#include "DrawHelpers.h"
#include "NetworkLock.h"
#include "Theme.h"
#include <SD.h>
#include <LittleFS.h>

constexpr int SCREEN_SIZE = 240;

static constexpr const char* SD_MAP_PATH = "/city_map.json";
static constexpr const char* STAGING_PATH = "/city_map_pending.json";

// coordinate deltas below this are treated as "unchanged" (~11m at the equator) so float/string
// round-tripping through Preferences never triggers a spurious refetch
static constexpr double COORD_EPSILON = 0.0001;

// Folds accented Latin-1 characters (á, ã, ç, ê, ó, ...) down to plain ASCII. The map APIs return
// UTF-8 city names, but the on-device font has no glyphs for accented codepoints, so they'd render
// as garbage boxes - "São Paulo" becomes "Sao Paulo". Handles the U+00C0..U+00FF block (UTF-8:
// 0xC3 0x80..0xBF), which covers every Portuguese/Spanish/French accent; any other non-ASCII byte
// is dropped rather than drawn as a missing-glyph box.
static String StripAccents(const String& input)
{
    // lookup for codepoints 0xC0..0xFF, i.e. second UTF-8 byte 0x80..0xBF (index = byte - 0x80)
    static const char kLatin1[] =
        "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYPs"  // 0xC0..0xDF (upper case)
        "aaaaaaaceeeeiiiidnooooo/ouuuuypy"; // 0xE0..0xFF (lower case)

    String out;
    out.reserve(input.length());

    const size_t n = input.length();
    for (size_t i = 0; i < n; ) {
        const uint8_t c = static_cast<uint8_t>(input[i]);
        if (c < 0x80) {
            out += static_cast<char>(c); // plain ASCII, kept as-is
            i += 1;
        } else if (c == 0xC3 && i + 1 < n) {
            const uint8_t c2 = static_cast<uint8_t>(input[i + 1]);
            if (c2 >= 0x80 && c2 <= 0xBF)
                out += kLatin1[c2 - 0x80];
            i += 2;
        } else {
            i += 1; // some other multibyte/non-ASCII byte - skip it
        }
    }
    return out;
}

void CityMapManager::LoadFromSd()
{
    if (!sdCardManager.IsAvailable())
        return;

    if (FlushStagedMapToSd()) {
        Serial.println("[CityMapManager] Flushed pending city map to SD card.");
    }

    File file = SD.open(SD_MAP_PATH, FILE_READ);
    if (!file)
        return;

    const DeserializationError error = deserializeJson(mapCache, file);
    file.close();

    mapLoaded = (error == DeserializationError::Ok);
    if (mapLoaded) {
        Serial.println("[CityMapManager] Loaded city map from SD card.");
    } else {
        Serial.println("[WARN] City map file on SD card could not be parsed.");
    }
}

bool CityMapManager::FlushStagedMapToSd()
{
    if (!LittleFS.begin(true) || !LittleFS.exists(STAGING_PATH))
        return false;

    File staged = LittleFS.open(STAGING_PATH, FILE_READ);
    if (!staged)
        return false;

    File dest = SD.open(SD_MAP_PATH, FILE_WRITE);
    if (!dest) {
        Serial.println("[ERROR] Failed to open city map file on SD card for writing.");
        staged.close();
        return false;
    }

    uint8_t buf[256];
    size_t n;
    while ((n = staged.read(buf, sizeof(buf))) > 0) {
        dest.write(buf, n);
    }
    dest.close();
    staged.close();

    LittleFS.remove(STAGING_PATH);
    return true;
}

void CityMapManager::RefreshIfNeeded()
{
    if (!sdCardManager.IsAvailable())
        return; // the outline is only ever kept on the SD card; nothing to refresh into

    const String latStr = configServer.GetStoredString("latitude", "");
    const String lonStr = configServer.GetStoredString("longitude", "");
    if (latStr.isEmpty() || lonStr.isEmpty())
        return; // not configured yet

    const double activeLat = ConfigurationWebServer::ParseDecimal(latStr);
    const double activeLon = ConfigurationWebServer::ParseDecimal(lonStr);

    if (mapLoaded) {
        const double cachedLat = mapCache["lat"] | 0.0;
        const double cachedLon = mapCache["lon"] | 0.0;
        if (fabs(cachedLat - activeLat) < COORD_EPSILON && fabs(cachedLon - activeLon) < COORD_EPSILON)
            return; // outline already matches the configured coordinates
    }

    Serial.println("[CityMapManager] Coordinates changed; fetching new city outline...");
    if (FetchAndStageFromNominatim(activeLat, activeLon)) {
        Serial.println("[CityMapManager] Staged new city outline; restarting to write it to the SD card...");
        ESP.restart();
    }
}

bool CityMapManager::ForceRefresh()
{
    if (!sdCardManager.IsAvailable()) {
        Serial.println("[WARN] Manual city map refresh requested but no SD card is available.");
        return false;
    }

    const String latStr = configServer.GetStoredString("latitude", "");
    const String lonStr = configServer.GetStoredString("longitude", "");
    if (latStr.isEmpty() || lonStr.isEmpty()) {
        Serial.println("[WARN] Manual city map refresh requested but coordinates aren't configured yet.");
        return false;
    }

    Serial.println("[CityMapManager] Manual refresh requested; fetching new city outline...");
    return FetchAndStageFromNominatim(ConfigurationWebServer::ParseDecimal(latStr),
                                      ConfigurationWebServer::ParseDecimal(lonStr));
}

bool CityMapManager::FetchAndStageFromNominatim(double lat, double lon)
{
    // this can be triggered from the AsyncWebServer task (manual refresh button) as well as from
    // setup() - covers the HTTP round-trip AND the JSON parse below so it can't overlap
    // AircraftManager's background fetch task's own fetch+parse (see NetworkLock.h)
    const NetworkLock lock;

    JsonDocument raw;
    HttpResult result = http.Get(
        "https://nominatim.openstreetmap.org/reverse",
        raw,
        {
            { "format", "jsonv2" },
            { "lat", String(lat, 6) },
            { "lon", String(lon, 6) },
            { "polygon_geojson", "1" },
            { "polygon_threshold", "0.01" },
            { "zoom", "10" }
        },
        // Nominatim's usage policy requires an identifying User-Agent on every request
        { { "User-Agent", "micro-radar-cyd/1.0" } }
    );

    if (!result.success) {
        Serial.print("[WARN] Nominatim request failed: ");
        Serial.println(result.errorMessage);
        return false;
    }

    if (result.jsonError != DeserializationError::Ok) {
        Serial.println("[WARN] Failed to parse Nominatim response.");
        return false;
    }

    if (raw["geojson"]["type"] != "Polygon") {
        Serial.println("[WARN] Nominatim response had no usable polygon for this location.");
        return false;
    }

    JsonArrayConst ring = raw["geojson"]["coordinates"][0];
    if (ring.isNull() || ring.size() < 2) {
        Serial.println("[WARN] Nominatim response had no usable polygon for this location.");
        return false;
    }

    String cityName = raw["name"].as<String>();
    if (cityName.isEmpty())
        cityName = raw["display_name"].as<String>();
    cityName = StripAccents(cityName); // the map font can't render accented glyphs

    // trim down to just what the device needs to draw: name + a flat [lat,lon] point list
    // (GeoJSON stores points as [lon,lat], swapped here to match how the rest of the app plots)
    JsonDocument trimmed;
    trimmed["name"] = cityName;
    trimmed["lat"] = lat;
    trimmed["lon"] = lon;
    JsonArray points = trimmed["points"].to<JsonArray>();
    for (JsonArrayConst point : ring) {
        JsonArray p = points.add<JsonArray>();
        p.add(point[1].as<double>());
        p.add(point[0].as<double>());
    }

    if (!LittleFS.begin(true)) {
        Serial.println("[ERROR] Failed to mount LittleFS for map staging.");
        return false;
    }

    File file = LittleFS.open(STAGING_PATH, FILE_WRITE);
    if (!file) {
        Serial.println("[ERROR] Failed to open LittleFS staging file for the city map.");
        return false;
    }
    serializeJson(trimmed, file);
    file.close();
    return true;
}

void CityMapManager::Draw(LGFX_Sprite& backbuffer) const
{
    if (!mapLoaded)
        return;

    JsonArrayConst points = mapCache["points"];
    if (points.size() < 2)
        return;

    const double centreLat = aircraftManager.GetCentreLat();
    const double centreLon = aircraftManager.GetCentreLon();
    const double radius = aircraftManager.GetRadius();

    auto prev = ProjectCoordinateToScreen(points[0][0].as<double>(), points[0][1].as<double>(), centreLat, centreLon, radius, SCREEN_SIZE);
    for (size_t i = 1; i < points.size(); i++) {
        const auto next = ProjectCoordinateToScreen(points[i][0].as<double>(), points[i][1].as<double>(), centreLat, centreLon, radius, SCREEN_SIZE);
        backbuffer.drawLine(prev.first, prev.second, next.first, next.second, Theme::Primary(110));
        prev = next;
    }
}

String CityMapManager::GetCityName() const
{
    if (!mapLoaded)
        return "";
    return mapCache["name"] | "";
}
