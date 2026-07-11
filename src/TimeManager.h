#pragma once

#include <time.h>

#include "ConfigurationWebServer.h"
#include "LGFX.h"

class TimeManager
{
private:
    float utcOffsetHours = 0.0f;
    time_t lastDrawnEpochSecond = -1;

    unsigned long resyncInterval = 60UL * 60UL * 1000UL; // 1 hour, keeps the local clock corrected against drift
    unsigned long lastSync = 0;

    ConfigurationWebServer& configServer;
    LGFX& tft;

    void SyncTime();

public:
    TimeManager(ConfigurationWebServer& config, LGFX& tftGfx)
        : configServer(config), tft(tftGfx)
    {
    }
    ~TimeManager() = default;

    void Initialise();
    void Update();
    void Draw();
};
