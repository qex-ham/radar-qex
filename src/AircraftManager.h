#pragma once

#include <map>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>

#include "models/TrackedAircraft.h"
#include "ConfigurationWebServer.h"
#include "OpenSkyAuthTokenHandler.h"
#include "LGFX.h"
#include "PlaneIcons.h"
#include "HelicopterIcons.h"
#include "StatusLed.h"
#include "Buzzer.h"

class AircraftManager
{
private:
    double lat = 0.0;
    double lon = 0.0;
    double rad = 0.2;
    std::map<String, TrackedAircraft> trackedAircraft;

    bool displayInfoText = true;
    bool displayTriangles = true;
    String dataSource = "opensky"; // "opensky", "adsblol" or "airplaneslive", read once at Initialise()
    String weatherSource = "openweathermap"; // "openweathermap" or "open-meteo", shown as a radar label so the user knows which weather API is active

    unsigned long fetchInterval = 0;

    // Origin/destination for the detail screen. No ADS-B source carries a route, so it has to be
    // looked up per callsign against hexdb.io - a separate, slow, network round-trip that must not
    // happen on the render thread. The detail screen therefore only ever *asks* (pendingRouteCallsign)
    // and reads what has already arrived; the fetch task does the lookup and fills routeCache, and
    // the screen redraws itself when the answer lands (ShowAircraftDetail folds the route into its
    // change-detection key).
    struct AircraftRoute {
        String origin;      // "LIS - Lisboa", or the bare ICAO if the airport is unknown; empty when there's no route
        String destination;
        bool resolved = false; // the lookup finished - even a miss counts, so we never ask hexdb twice for one callsign
    };
    std::map<String, AircraftRoute> routeCache; // keyed by callsign; guarded by stateMutex (written on the fetch task, read on the render thread)
    String pendingRouteCallsign;                // guarded by stateMutex; set by the render thread, consumed by the fetch task
    std::map<String, String> airportCache;      // ICAO -> display label. Fetch task only, so it needs no lock.

    // background fetch task: does the blocking HTTP round-trip off the render loop, so the
    // radar sweep never freezes waiting on the network. Hands results to Update() (main/render
    // thread) via pendingAircraft, guarded by stateMutex since it's written from the other core.
    TaskHandle_t fetchTaskHandle = nullptr;
    SemaphoreHandle_t stateMutex = nullptr; // guards lat/lon/rad snapshots and the pending handoff below
    std::vector<Aircraft> pendingAircraft;
    bool pendingReady = false;

    static void FetchTaskTrampoline(void* param);
    [[noreturn]] void FetchTaskLoop();

    String lastDrawnEmergencySquawk = "\x01"; // sentinel that never matches a real squawk (or ""), forces the first banner draw/clear
    String lastDrawnDetailContent = "\x01"; // sentinel, forces the first detail-screen draw

    // The first poll after boot reports every aircraft in the sky as "new". Beeping once per plane
    // there would fire a dozen beeps in a row at startup, which sounds broken rather than
    // informative - so the opening batch is silent and only genuinely new arrivals beep after it.
    bool firstBatchSeen = false;

    ConfigurationWebServer& configServer;
    OpenSkyAuthTokenHandler& authHandler;
    HttpRequestManager& http;
    LGFX& tft;
    StatusLed& led;
    Buzzer& buzzer;

    // all three run on the fetch task, never on the render thread
    void ServePendingRouteRequest();                   // does nothing unless the detail screen asked for a route
    AircraftRoute FetchRoute(const String& callsign);
    String DescribeAirport(const String& icao);        // ICAO -> "LIS - Lisboa", cached; falls back to the bare ICAO

    bool FetchFromOpenSky(double snapLat, double snapLon, double snapRad, std::vector<Aircraft>& outAircraft);
    // adsb.lol and airplanes.live both speak the ADSBExchange v2 format; only the URL shape differs
    bool FetchFromAdsbV2(double snapLat, double snapLon, double snapRad, std::vector<Aircraft>& outAircraft);
    bool UsesAdsbV2() const { return dataSource == "adsblol" || dataSource == "airplaneslive"; }
    void DrawRadarCircles(LGFX_Sprite& backbuffer) const;
    std::pair<int, int> ProjectCoordinateToScreen(float predLat, float predLon) const;
    void DrawAircraftTrail(LGFX_Sprite& backbuffer, const TrackedAircraft& tracked, float curLat, float curLon) const;
    void DrawAircraftInfo(LGFX_Sprite& backbuffer, int x, int y, const TrackedAircraft& tracked) const;
    void DrawAircraftIcon(LGFX_Sprite& backbuffer, int x, int y, const TrackedAircraft& tracked) const;
    uint32_t AltitudeColor(float altitudeMeters) const;
    bool IsEmergencySquawk(const String& squawk) const;
    bool IsHelicopter(const TrackedAircraft& tracked) const;
    bool IsMilitary(const TrackedAircraft& tracked) const;
    uint32_t AircraftColor(const TrackedAircraft& tracked) const;
    void DrawAircraftDetailScreen(const Aircraft& aircraft, const AircraftRoute& route) const;
    void DrawAircraftLostScreen(const String& icao24) const;

public:
    static constexpr int DETAIL_BACK_BUTTON_Y = 280;
    static constexpr int DETAIL_BACK_BUTTON_HEIGHT = 30; // generous touch target below the drawn text

    AircraftManager(ConfigurationWebServer& config, OpenSkyAuthTokenHandler& auth, HttpRequestManager& httpManager, LGFX& tftGfx, StatusLed& statusLed, Buzzer& speaker)
        : configServer(config), authHandler(auth), http(httpManager), tft(tftGfx), led(statusLed), buzzer(speaker)
    {
    }
    ~AircraftManager() = default;

    void Initialise();
    void Update();
    void Draw(LGFX_Sprite& backbuffer);
    void AdjustZoom(float factor); // multiplies the radius live (session-only, not persisted); factor<1 zooms in, >1 zooms out

    // exposed so other layers (e.g. CityMapManager) can project onto the same backbuffer using
    // the exact same centre/zoom, staying visually locked to the radar plot
    [[nodiscard]] double GetCentreLat() const { return lat; }
    [[nodiscard]] double GetCentreLon() const { return lon; }
    [[nodiscard]] double GetRadius() const { return rad; }
    // ADS-B + weather source names, on the strip just below the radar. Static chrome drawn straight
    // to the tft (they no longer fit inside the radar sprite), so the caller redraws them whenever
    // it repaints the chrome. Shares its row with the emergency banner, which clears only the middle.
    void DrawSourceLabels() const;

    void DrawEmergencyBanner(); // drawn directly to tft (static chrome area), independent of the backbuffer's per-frame redraw
    void ForceRedrawEmergencyBanner(); // call after anything else has overwritten the tft, so the banner reappears even if unchanged

    // aircraft detail overlay: localX/localY are backbuffer-local coordinates (matching ProjectCoordinateToScreen)
    const Aircraft* FindAircraftAtPoint(int localX, int localY) const;
    void ShowAircraftDetail(const String& icao24); // live: redraws only when the tracked data actually changes
    bool IsBackButtonPressed(int screenY) const;
};