#pragma once

#include <Arduino.h>

#include "HttpRequestManager.h"
#include "LGFX.h"

// Boot-time "a newer firmware exists" notice.
//
// Deliberately NOT an OTA updater. The board's partition table (huge_app) has a single app slot, so
// a real over-the-air update would need a repartition - which OTA itself cannot do, and which would
// force every existing user through one more USB flash anyway. This just *tells* the user a new
// version is out and where to get it; the install is done with the browser installer.
class UpdateChecker
{
private:
    HttpRequestManager& http;
    LGFX& tft;

    String latestVersion;        // the published version, once we know it's newer than ours
    bool updateAvailable = false;

    static bool IsNewer(const String& candidate, const String& current);
    void DrawNoticeScreen(const String& notes); // full-screen, blocking; only ever called at boot

public:
    UpdateChecker(HttpRequestManager& httpManager, LGFX& tftGfx)
        : http(httpManager), tft(tftGfx)
    {
    }
    ~UpdateChecker() = default;

    // One small HTTPS GET, right after WiFi comes up. Any failure - offline, DNS down, GitHub
    // unreachable - is swallowed: a version notice must never keep the radar from booting. Shows
    // the notice screen at most once per new version (remembered in NVS), then returns.
    void CheckOnBoot();

    // for the persistent badge in the title block, so the reminder outlives the one-off notice
    [[nodiscard]] bool HasUpdate() const { return updateAvailable; }
    [[nodiscard]] const String& LatestVersion() const { return latestVersion; }
};
