#include "TimeManager.h"
#include "Theme.h"

constexpr int FOOTER_Y_OFFSET = 14; // px above the bottom edge, matches the footer/wind row in main.cpp/WeatherManager
constexpr int CORNER_PADDING = 4;
constexpr int CLOCK_REGION_WIDTH = 90;
constexpr int CLOCK_LINE_HEIGHT = 10;
constexpr int MIN_SANE_YEAR = 2024; // guards against drawing 1970-01-01 before the first NTP sync completes

void TimeManager::Initialise()
{
    utcOffsetHours = (float)configServer.GetStoredDouble("tz-offset", 0.0); // half-hour zones exist (e.g. -3.5), so this is not an int
    SyncTime();
}

void TimeManager::SyncTime()
{
    configTime((long)(utcOffsetHours * 3600), 0, "pool.ntp.org", "time.nist.gov");

    struct tm timeinfo;
    getLocalTime(&timeinfo, 5000); // best-effort wait; Draw() guards against a still-unsynced clock regardless

    lastSync = millis();
}

void TimeManager::Update()
{
    if (millis() - lastSync >= resyncInterval)
        SyncTime();
}

void TimeManager::Draw()
{
    time_t now;
    time(&now);
    if (now == lastDrawnEpochSecond) return; // already drawn this second
    lastDrawnEpochSecond = now;

    struct tm timeinfo;
    localtime_r(&now, &timeinfo);
    if (timeinfo.tm_year + 1900 < MIN_SANE_YEAR) return; // not synced yet

    char dateStr[16];
    snprintf(dateStr, sizeof(dateStr), "%02d/%02d/%04d", timeinfo.tm_mday, timeinfo.tm_mon + 1, timeinfo.tm_year + 1900);

    char timeStr[9];
    snprintf(timeStr, sizeof(timeStr), "%02d:%02d:%02d", timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec);

    const int footerY = tft.height() - FOOTER_Y_OFFSET; // lower line
    const int upperY = footerY - CLOCK_LINE_HEIGHT;      // upper line

    tft.setTextSize(1);
    tft.setTextColor(Theme::Primary(120));

    // time, right column / upper line (the old bottom-left spot now holds the temperature)
    tft.fillRect(tft.width() - CLOCK_REGION_WIDTH, upperY - 2, CLOCK_REGION_WIDTH, CLOCK_LINE_HEIGHT, lgfx::color888(0, 0, 0));
    tft.drawRightString(timeStr, tft.width() - CORNER_PADDING, upperY);

    // date, right column / lower line (moved down into the old temperature spot)
    tft.fillRect(tft.width() - CLOCK_REGION_WIDTH, footerY - 2, CLOCK_REGION_WIDTH, CLOCK_LINE_HEIGHT, lgfx::color888(0, 0, 0));
    tft.drawRightString(dateStr, tft.width() - CORNER_PADDING, footerY);
}
