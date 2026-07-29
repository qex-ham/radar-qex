#include "UpdateChecker.h"

#include <ArduinoJson.h>
#include <Preferences.h>

#include "Language.h"
#include "NetworkLock.h"
#include "Theme.h"
#include "Version.h"

using Lang::Str;
using Lang::T;

namespace {
    // O projeto passou a viver na organizacao qex-ham a partir da v1.21. O antigo
    // rodrigoux.github.io parou de receber versoes e agora serve so um aviso de mudanca.
    //
    // Este endereco vai COMPILADO dentro do binario, entao nenhuma placa gravada ate a v1.20
    // aprende sozinha o endereco novo - ela continua perguntando no antigo, que responde v1.20, e
    // conclui que esta atualizada para sempre. Isso foi aceito de propósito: sao poucos usuarios e
    // eles sao avisados por WhatsApp. Quem estiver <= 1.20 tem de reinstalar pelo endereco novo uma
    // vez; dai em diante volta a se atualizar sozinha.
    constexpr const char* VERSION_URL = "https://qex-ham.github.io/radar-qex-install/version.json";
    constexpr const char* INSTALL_URL = "qex-ham.github.io/radar-qex-install";

    // the notice waits for a tap, but a device can perfectly well boot with nobody in front of it -
    // so it also dismisses itself rather than sitting there forever
    constexpr unsigned long NOTICE_TIMEOUT_MS = 30000;
}

// "1.10" is newer than "1.9", but a string comparison says the opposite ('1' < '9'), so the parts
// have to be compared as numbers.
bool UpdateChecker::IsNewer(const String& candidate, const String& current)
{
    const int candidateDot = candidate.indexOf('.');
    const int currentDot = current.indexOf('.');
    if (candidateDot < 0 || currentDot < 0) return false; // malformed - assume we're up to date

    const int candidateMajor = candidate.substring(0, candidateDot).toInt();
    const int candidateMinor = candidate.substring(candidateDot + 1).toInt();
    const int currentMajor = current.substring(0, currentDot).toInt();
    const int currentMinor = current.substring(currentDot + 1).toInt();

    if (candidateMajor != currentMajor) return candidateMajor > currentMajor;
    return candidateMinor > currentMinor;
}

void UpdateChecker::CheckOnBoot()
{
    JsonDocument doc;
    HttpResult result;
    {
        const NetworkLock lock;
        result = http.Get(VERSION_URL, doc);
    }

    // no network, no DNS, GitHub down, malformed answer: stay quiet and let the radar boot
    if (result.statusCode <= 0 || doc["version"].isNull()) {
        Serial.println("[INFO] update check skipped (no usable answer from the version endpoint)");
        return;
    }

    const String published = doc["version"].as<String>();
    if (!IsNewer(published, FIRMWARE_VERSION)) {
        Serial.println("[INFO] firmware is current (running v" + String(FIRMWARE_VERSION)
                     + ", published v" + published + ")");
        return;
    }

    latestVersion = published;
    updateAvailable = true; // from here on the title-block badge shows it, even after the notice is dismissed
    Serial.println("[INFO] new firmware available: v" + published + " (running v" + String(FIRMWARE_VERSION) + ")");

    // The notice screen is shown once per version. Without this, a device that gets power-cycled
    // every day would show the same notice every day. Kept in its own NVS namespace rather than in
    // the user's config, which is mirrored to the SD card - this is device state, not a setting.
    Preferences prefs;
    prefs.begin("update", false);
    const bool alreadySeen = prefs.getString("notified", "") == published;
    if (!alreadySeen) {
        DrawNoticeScreen(doc["notas"].isNull() ? "" : doc["notas"].as<String>());
        prefs.putString("notified", published);
    }
    prefs.end();
}

void UpdateChecker::DrawNoticeScreen(const String& notes)
{
    constexpr int BTN_W = 100;
    constexpr int BTN_H = 34;
    const int btnX = (tft.width() - BTN_W) / 2;
    const int btnY = tft.height() - 70;
    const int centreX = tft.width() / 2;

    tft.fillScreen(lgfx::color888(0, 0, 0));

    tft.setTextSize(2);
    tft.setTextColor(lgfx::color888(255, 255, 0));
    // Translated, even though it's drawn during boot: unlike the calibration and WiFi screens, this
    // one only ever appears on an already-configured device, so the language is known by now.
    tft.drawCentreString(T(Str::NewVersion), centreX, 46);
    tft.setTextColor(Theme::Primary(255));
    tft.drawCentreString("v" + latestVersion, centreX, 76);

    tft.setTextSize(1);
    int y = 116;
    if (!notes.isEmpty()) {
        tft.setTextColor(Theme::Primary(200));
        tft.drawCentreString(notes, centreX, y);
        y += 20;
    }

    tft.setTextColor(Theme::Primary(160));
    tft.drawCentreString(String(T(Str::YouHave)) + FIRMWARE_VERSION, centreX, y);
    y += 26;
    tft.drawCentreString(T(Str::DownloadAt), centreX, y);
    y += 14;
    tft.setTextColor(lgfx::color888(255, 255, 0));
    tft.drawCentreString(INSTALL_URL, centreX, y); // 35 chars at size 1 = 210px, fits the 240px screen

    tft.drawRect(btnX, btnY, BTN_W, BTN_H, Theme::Primary(200));
    tft.setTextSize(2);
    tft.setTextColor(Theme::Primary(200));
    tft.drawCentreString("OK", centreX, btnY + (BTN_H - tft.fontHeight()) / 2);

    // Blocking is fine here and nowhere else: this runs during setup(), before the render loop and
    // the fetch task exist, so there is nothing to starve.
    const unsigned long deadline = millis() + NOTICE_TIMEOUT_MS;
    while ((long)(millis() - deadline) < 0) {
        int32_t touchX = 0, touchY = 0;
        if (tft.getTouch(&touchX, &touchY)
            && touchX >= btnX && touchX <= btnX + BTN_W
            && touchY >= btnY && touchY <= btnY + BTN_H) {
            return;
        }
        delay(20);
    }
}
