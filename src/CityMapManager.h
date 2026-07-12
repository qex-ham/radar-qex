#pragma once

#include <ArduinoJson.h>

#include "ConfigurationWebServer.h"
#include "HttpRequestManager.h"
#include "SdCardManager.h"
#include "AircraftManager.h"
#include "LGFX.h"

// Draws a simplified outline of the city at the configured coordinates (fetched from
// OpenStreetMap/Nominatim) as a background layer behind the radar plot, scaling with the same
// zoom as the aircraft. Requires a microSD card - the outline lives there permanently to avoid
// spending flash/NVS on what can be several KB of polygon data.
//
// Fetching needs WiFi (unavailable during the early boot SD window) and writing to the SD card
// needs the SPI bus the display already owns during normal operation (unavailable once it's
// running) - so a coordinate change is applied in two steps, each ending in its own restart:
// RefreshIfNeeded() fetches and stages the new outline on LittleFS (internal flash, no bus
// conflict) and restarts; the next boot's LoadFromSd() flushes that staged file onto the SD
// card, before the display claims the bus.
class CityMapManager
{
private:
    ConfigurationWebServer& configServer;
    HttpRequestManager& http;
    SdCardManager& sdCardManager;
    AircraftManager& aircraftManager;

    // { "name", "lat", "lon", "rings": [ [[lat,lon], ...], ... ] }
    //
    // A list of rings, not a single point list: a city's boundary can arrive as a MultiPolygon (a
    // town with an exclave, an island group) or as a Polygon with holes (another municipality
    // enclosed inside it). Flattening those into one list would draw a stray line from the end of
    // one piece to the start of the next, straight across the map. Maps cached by older firmware
    // carry a flat "points" list instead, and Draw() still understands it.
    JsonDocument mapCache;
    bool mapLoaded = false;

    bool FetchAndStageFromNominatim(double lat, double lon);
    bool FlushStagedMapToSd();
    bool LoadMapFile(const String& path);
    bool SaveMapToSd(const JsonDocument& doc, const String& path);
    void DrawRing(LGFX_Sprite& backbuffer, JsonArrayConst ring,
                  double centreLat, double centreLon, double radius, double minimumSpan) const;

public:
    CityMapManager(ConfigurationWebServer& config, HttpRequestManager& httpManager, SdCardManager& sdCard, AircraftManager& aircraft)
        : configServer(config), http(httpManager), sdCardManager(sdCard), aircraftManager(aircraft) {}

    // Call while the SD card is mounted, before tft.init() claims the shared SPI bus.
    void LoadFromSd();

    // Call once WiFi is connected. Restarts the device if it stages a refreshed outline.
    void RefreshIfNeeded();

    // Fetches and stages a new outline right now, regardless of whether the coordinates
    // changed. Unlike RefreshIfNeeded(), does NOT restart - the caller (the "refresh from
    // internet" button's HTTP handler) needs to send its response first. Returns false (no
    // restart needed) if there's no SD card, no coordinates configured yet, or the fetch failed.
    bool ForceRefresh();

    void Draw(LGFX_Sprite& backbuffer) const;

    // Name of the loaded city (accent-stripped), or "" if no map is loaded. Drawn as tft chrome
    // (below the WiFi button) rather than inside the radar backbuffer, so it can sit above the
    // radar area.
    [[nodiscard]] String GetCityName() const;
};
