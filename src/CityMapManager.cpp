#include "CityMapManager.h"
#include "DrawHelpers.h"
#include "NetworkLock.h"
#include "Theme.h"
#include "ScreenLayout.h"
#include <SD.h>
#include <LittleFS.h>

// One file per coordinate, so that going back to somewhere you have used before finds its outline
// already on the card instead of downloading it again. Older firmware kept a single map at
// SD_LEGACY_MAP_PATH; LoadFromSd() adopts it rather than making the user re-fetch.
static constexpr const char* MAP_DIR = "/citymaps";
static constexpr const char* SD_LEGACY_MAP_PATH = "/city_map.json";
static constexpr const char* STAGING_PATH = "/city_map_pending.json";

// coordinate deltas below this are treated as "unchanged" (~11m at the equator) so float/string
// round-tripping through Preferences never triggers a spurious refetch
static constexpr double COORD_EPSILON = 0.0001;

// Guards the heap against a pathologically detailed boundary. Nominatim is asked for a simplified
// outline (polygon_threshold=0.01, about 1.1km), which in practice comes back well under 100 points
// even for a big city, so this only ever bites in the weird cases.
static constexpr int MAX_MAP_POINTS = 600;

// Names the file for a coordinate. Rounded to 4 decimals - the same precision COORD_EPSILON already
// treats as "unchanged" - and encoded without '.' or '-' so it stays a plain FAT filename:
// s275900_w0485580.json is 27.5900 S, 48.5580 W.
static String MapPathFor(double lat, double lon)
{
    char path[48];
    snprintf(path, sizeof(path), "%s/%c%06ld_%c%07ld.json",
             MAP_DIR,
             lat < 0 ? 's' : 'n', lround(fabs(lat) * 10000.0),
             lon < 0 ? 'w' : 'e', lround(fabs(lon) * 10000.0));
    return String(path);
}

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

bool CityMapManager::LoadMapFile(const String& path)
{
    File file = SD.open(path.c_str(), FILE_READ);
    if (!file)
        return false;

    const DeserializationError error = deserializeJson(mapCache, file);
    file.close();

    mapLoaded = (error == DeserializationError::Ok);
    if (mapLoaded)
        Serial.println("[CityMapManager] Loaded city map " + path + " from the SD card.");
    else
        Serial.println("[WARN] City map " + path + " could not be parsed.");

    return mapLoaded;
}

bool CityMapManager::SaveMapToSd(const JsonDocument& doc, const String& path)
{
    SD.mkdir(MAP_DIR); // no-op once it exists

    File dest = SD.open(path.c_str(), FILE_WRITE);
    if (!dest) {
        Serial.println("[ERROR] Failed to open " + path + " on the SD card for writing.");
        return false;
    }

    serializeJson(doc, dest);
    dest.close();
    return true;
}

void CityMapManager::LoadFromSd()
{
    if (!sdCardManager.IsAvailable())
        return;

    if (FlushStagedMapToSd()) {
        Serial.println("[CityMapManager] Flushed pending city map to SD card.");
    }

    const double lat = configServer.GetStoredDouble("latitude", 0.0);
    const double lon = configServer.GetStoredDouble("longitude", 0.0);

    // the map for wherever we're pointed right now - the whole point of the library: coordinates
    // the user has visited before never need downloading again
    if (LoadMapFile(MapPathFor(lat, lon)))
        return;

    // A card written by older firmware has a single map at the legacy path. If it happens to be the
    // one for the configured coordinates, adopt it and re-file it under the new scheme, so the
    // library starts out with whatever the user already had rather than re-fetching it.
    if (LoadMapFile(SD_LEGACY_MAP_PATH)) {
        const double cachedLat = mapCache["lat"] | 0.0;
        const double cachedLon = mapCache["lon"] | 0.0;
        if (fabs(cachedLat - lat) < COORD_EPSILON && fabs(cachedLon - lon) < COORD_EPSILON) {
            SaveMapToSd(mapCache, MapPathFor(lat, lon));
            Serial.println("[CityMapManager] Migrated the legacy city map into the per-coordinate library.");
            return;
        }
        mapLoaded = false; // it's a map of somewhere else entirely; RefreshIfNeeded() will fetch the right one
    }
}

bool CityMapManager::FlushStagedMapToSd()
{
    if (!LittleFS.begin(true) || !LittleFS.exists(STAGING_PATH))
        return false;

    File staged = LittleFS.open(STAGING_PATH, FILE_READ);
    if (!staged)
        return false;

    // Parsed rather than copied byte-for-byte, because the staged map's own coordinates are what
    // name its file on the card.
    JsonDocument doc;
    const DeserializationError error = deserializeJson(doc, staged);
    staged.close();

    if (error != DeserializationError::Ok) {
        Serial.println("[WARN] The staged city map could not be parsed; discarding it.");
        LittleFS.remove(STAGING_PATH);
        return false;
    }

    if (!SaveMapToSd(doc, MapPathFor(doc["lat"] | 0.0, doc["lon"] | 0.0)))
        return false; // leave it staged: the next boot gets another go at writing it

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

    String cityName = raw["name"].as<String>();
    if (cityName.isEmpty())
        cityName = raw["display_name"].as<String>();
    cityName = StripAccents(cityName); // the map font can't render accented glyphs

    // Trim down to what the device actually draws: the name, plus the boundary as a list of rings.
    // GeoJSON orders points [lon,lat]; they're swapped here to match how the rest of the app plots.
    JsonDocument trimmed;
    trimmed["name"] = cityName;
    trimmed["lat"] = lat;
    trimmed["lon"] = lon;
    JsonArray rings = trimmed["rings"].to<JsonArray>();

    int totalPoints = 0;
    auto addRing = [&](JsonArrayConst source) {
        if (source.isNull() || source.size() < 2) return;
        if (totalPoints + (int)source.size() > MAX_MAP_POINTS) return;

        JsonArray out = rings.add<JsonArray>();
        for (JsonArrayConst point : source) {
            JsonArray stored = out.add<JsonArray>();
            stored.add(point[1].as<double>()); // lat
            stored.add(point[0].as<double>()); // lon
            totalPoints++;
        }
    };

    // Two shapes come back from Nominatim. A Polygon is one outer ring plus, sometimes, holes -
    // another municipality enclosed inside this one. A MultiPolygon arrives whenever the territory
    // is in separate pieces: an exclave, an island group. Both are just collections of rings, and
    // taking every one of them means Norderstedt (north of Hamburg, and the reason this came up)
    // gets its second piece drawn instead of the whole city being thrown away.
    const String geometry = raw["geojson"]["type"].as<String>();
    JsonArrayConst coordinates = raw["geojson"]["coordinates"].as<JsonArrayConst>();

    if (geometry == "Polygon") {
        for (JsonVariantConst ring : coordinates)
            addRing(ring.as<JsonArrayConst>());
    } else if (geometry == "MultiPolygon") {
        for (JsonVariantConst polygon : coordinates)
            for (JsonVariantConst ring : polygon.as<JsonArrayConst>())
                addRing(ring.as<JsonArrayConst>());
    }

    if (rings.size() == 0) {
        // Says which geometry actually arrived. The old message ("no usable polygon") couldn't tell
        // "nothing came back" apart from "something came back in a shape I refuse", which is exactly
        // what made the Norderstedt case hard to diagnose. A "Point" here is not a bug: some
        // coordinates genuinely resolve to a place with no boundary at all.
        Serial.println("[WARN] Nominatim response had no usable polygon for this location (geometry: "
                     + (geometry.isEmpty() ? String("none") : geometry) + ").");
        return false;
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

void CityMapManager::DrawRing(LGFX_Sprite& backbuffer, JsonArrayConst ring,
                              double centreLat, double centreLon, double radius, double minimumSpan) const
{
    if (ring.isNull() || ring.size() < 2)
        return;

    double minLat = 1e9, maxLat = -1e9, minLon = 1e9, maxLon = -1e9;
    for (JsonArrayConst point : ring) {
        const double pointLat = point[0].as<double>();
        const double pointLon = point[1].as<double>();
        minLat = min(minLat, pointLat); maxLat = max(maxLat, pointLat);
        minLon = min(minLon, pointLon); maxLon = max(maxLon, pointLon);
    }

    // Skip pieces too small to be anything but a speck at this zoom. This is NOT a performance
    // guard - a handful of drawLine calls costs nothing. It's that an isolated one-pixel dot on a
    // radar screen reads as an aircraft, and a fake contact is worse than an undrawn 200m exclave.
    // Zoom in and the piece comes back, because minimumSpan shrinks with the radius.
    if (max(maxLat - minLat, maxLon - minLon) < minimumSpan)
        return;

    auto prev = ProjectCoordinateToScreen(ring[0][0].as<double>(), ring[0][1].as<double>(), centreLat, centreLon, radius, ScreenLayout::Radar);
    for (size_t i = 1; i < ring.size(); i++) {
        const auto next = ProjectCoordinateToScreen(ring[i][0].as<double>(), ring[i][1].as<double>(), centreLat, centreLon, radius, ScreenLayout::Radar);
        backbuffer.drawLine(prev.first, prev.second, next.first, next.second, Theme::Primary(110));
        prev = next;
    }
}

void CityMapManager::Draw(LGFX_Sprite& backbuffer) const
{
    if (!mapLoaded)
        return;

    const double centreLat = aircraftManager.GetCentreLat();
    const double centreLon = aircraftManager.GetCentreLon();
    const double radius = aircraftManager.GetRadius();

    // The sprite is ScreenLayout::Radar px across and spans 2*radius degrees, so one pixel is
    // radius/(Radar/2) degrees. Anything under a couple of pixels isn't an outline any more.
    const double minimumSpan = 2.0 * radius / (ScreenLayout::Radar / 2.0);

    JsonArrayConst rings = mapCache["rings"];
    if (!rings.isNull()) {
        for (JsonArrayConst ring : rings)
            DrawRing(backbuffer, ring, centreLat, centreLon, radius, minimumSpan);
        return;
    }

    // a map cached by firmware older than the multi-ring format: one flat point list
    DrawRing(backbuffer, mapCache["points"].as<JsonArrayConst>(), centreLat, centreLon, radius, minimumSpan);
}

String CityMapManager::GetCityName() const
{
    if (!mapLoaded)
        return "";
    return mapCache["name"] | "";
}
