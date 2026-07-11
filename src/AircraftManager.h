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

class AircraftManager
{
private:
    double lat = 0.0;
    double lon = 0.0;
    double rad = 0.2;
    std::map<String, TrackedAircraft> trackedAircraft;

    bool displayInfoText = true;
    bool displayTriangles = true;
    String dataSource = "opensky"; // "opensky" or "adsblol", read once at Initialise()
    String weatherSource = "openweathermap"; // "openweathermap" or "open-meteo", shown as a radar label so the user knows which weather API is active

    unsigned long fetchInterval = 0;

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

    ConfigurationWebServer& configServer;
    OpenSkyAuthTokenHandler& authHandler;
    HttpRequestManager& http;
    LGFX& tft;
    StatusLed& led;

    bool FetchFromOpenSky(double snapLat, double snapLon, double snapRad, std::vector<Aircraft>& outAircraft);
    bool FetchFromAdsbLol(double snapLat, double snapLon, double snapRad, std::vector<Aircraft>& outAircraft);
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
    void DrawAircraftDetailScreen(const Aircraft& aircraft) const;
    void DrawAircraftLostScreen(const String& icao24) const;

public:
    static constexpr int DETAIL_BACK_BUTTON_Y = 280;
    static constexpr int DETAIL_BACK_BUTTON_HEIGHT = 30; // generous touch target below the drawn text

    AircraftManager(ConfigurationWebServer& config, OpenSkyAuthTokenHandler& auth, HttpRequestManager& httpManager, LGFX& tftGfx, StatusLed& statusLed)
        : configServer(config), authHandler(auth), http(httpManager), tft(tftGfx), led(statusLed)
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
    void DrawEmergencyBanner(); // drawn directly to tft (static chrome area), independent of the backbuffer's per-frame redraw
    void ForceRedrawEmergencyBanner(); // call after anything else has overwritten the tft, so the banner reappears even if unchanged

    // aircraft detail overlay: localX/localY are backbuffer-local coordinates (matching ProjectCoordinateToScreen)
    const Aircraft* FindAircraftAtPoint(int localX, int localY) const;
    void ShowAircraftDetail(const String& icao24); // live: redraws only when the tracked data actually changes
    bool IsBackButtonPressed(int screenY) const;
};