#pragma once

#include "ConfigurationWebServer.h"
#include "HttpRequestManager.h"
#include "LGFX.h"

class WeatherManager
{
private:
    double lat = 0.0;
    double lon = 0.0;
    String apiKey;
    String weatherSource = "openweathermap"; // "openweathermap" or "open-meteo", read once at Initialise()
    bool windAsCardinal = false; // "wind-format" config: show wind direction as cardinal points (N/NE/L/...) instead of degrees

    float temperatureC = 0.0f;
    float windSpeedKmh = 0.0f;
    float windDirectionDeg = 0.0f;
    bool dirty = false;

    unsigned long fetchInterval = 10UL * 60UL * 1000UL; // 10 minutes, well within OWM's free-tier rate limit
    unsigned long retryInterval = 30UL * 1000UL; // short backoff after a failed fetch (e.g. the first attempt right after Wi-Fi connects, before routing/DNS has settled), so it doesn't leave the display stale for a full 10 minutes
    unsigned long lastFetch = 999999999UL;
    bool lastFetchOk = true;

    // Manual-refresh button, drawn right of the temperature. Ten minutes is a long time to stare at
    // a reading you suspect is stale, so the user can force a round-trip - and, since that round
    // trip blocks for a second or two, see that something is happening while it does.
    enum class RefreshState { Idle, Fetching, Ok, Failed };
    RefreshState refreshState = RefreshState::Idle;
    unsigned long feedbackUntil = 0; // when the Ok/Failed flash falls back to Idle

    ConfigurationWebServer& configServer;
    HttpRequestManager& http;
    LGFX& tft;

    bool FetchFromOpenWeatherMap();
    bool FetchFromOpenMeteo();
    bool Fetch();              // the round-trip itself, shared by the 10-minute poll and the manual refresh
    void DrawRefreshButton();  // straight to the tft: it has to show up *before* a blocking fetch, not after

public:
    WeatherManager(ConfigurationWebServer& config, HttpRequestManager& httpManager, LGFX& tftGfx)
        : configServer(config), http(httpManager), tft(tftGfx)
    {
    }
    ~WeatherManager() = default;

    void Initialise();
    void Update();
    void Draw();
    void ForceRedraw() { dirty = true; } // call after anything else has overwritten the tft, so the last known reading reappears

    // Manual refresh: fetches temperature and wind right now instead of waiting out the 10-minute
    // poll. Blocking, like the periodic fetch it reuses.
    [[nodiscard]] bool IsRefreshButtonPressed(int screenX, int screenY) const;
    void ForceRefresh();
};
