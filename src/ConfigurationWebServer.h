#pragma once

#include <WiFiManager.h> // must precede ESPAsyncWebServer.h: it guards its own HTTP_* enum with #ifndef WEBSERVER_H
#include <ESPAsyncWebServer.h>
#include <Preferences.h>
#include <ArduinoJson.h>

#include "SdCardManager.h"

class CityMapManager; // forward-declared: avoids a circular include with CityMapManager.h, which
                       // itself depends on ConfigurationWebServer for reading stored coordinates
class WiFiNetworkStore;

class ConfigurationWebServer {
private:
    AsyncWebServer server;
    Preferences prefs;
    WiFiManager& wm;
    SdCardManager& sdCardManager;
    CityMapManager* cityMapManager = nullptr; // wired via SetCityMapManager() after both globals exist
    WiFiNetworkStore* wifiNetworkStore = nullptr; // wired via SetWiFiNetworkStore(); the page lists the saved SSIDs (never the passwords)

    // config values live either in NVS (Preferences) or, if the user picked SD storage and a
    // card is present, in a JSON file on the SD card. The "storage" key itself always lives in
    // NVS, so the device always knows where to look even without a card inserted.
    // When SD is active, its contents are cached in RAM at Initialise() time - GetStoredString()
    // is called every loop() iteration, and re-reading the SD card that often is too slow.
    JsonDocument sdConfigCache;
    bool sdConfigLoaded = false;

    [[nodiscard]] String GetActiveStorageLocation();
    bool TryLoadSdConfig(JsonDocument& doc);
    bool FlushNvsConfigToSd();

public:
    ConfigurationWebServer(WiFiManager& wifiManager, SdCardManager& sdCardManager)
        : server(80), prefs(), wm(wifiManager), sdCardManager(sdCardManager) {}
    ConfigurationWebServer(WiFiManager& wifiManager, SdCardManager& sdCardManager, int port)
        : server(port), prefs(), wm(wifiManager), sdCardManager(sdCardManager) {}

    // Must be called while the SD card is mounted and BEFORE tft.init() claims the shared SPI
    // bus: flushes any config staged for SD by a previous /save call, then loads the active
    // backend's values into RAM. Initialise() (HTTP routes) never touches the SD card itself.
    void LoadActiveStorageCache();
    void Initialise();

    // Wires the "refresh city map" button's HTTP route to CityMapManager::ForceRefresh(). Call
    // once, after both globals are constructed (e.g. as the first line of setup()) - the two
    // classes reference each other, so this indirection avoids a constructor-order cycle.
    void SetCityMapManager(CityMapManager& manager) { cityMapManager = &manager; }

    // Lets the config page list the remembered WiFi networks and drop one. Call before Initialise(),
    // which is what registers the /wifi-forget route.
    void SetWiFiNetworkStore(WiFiNetworkStore& store) { wifiNetworkStore = &store; }

    [[nodiscard]] const String GetStoredString(const char* key) { return GetStoredString(key, ""); }
    [[nodiscard]] const String GetStoredString(const char* key, const char* defaultValue);

    // ALWAYS read numeric config through this, never through GetStoredString().toDouble().
    //
    // toDouble() is atof(), which stops dead at the first character it doesn't understand and
    // reports no error at all: "-27,59" parses as -27.0, silently moving the radar 65km without a
    // single warning anywhere. A decimal comma is not far-fetched - it is what a Portuguese browser
    // *displays* in the config form, and what anyone hand-editing config.json on the SD card would
    // naturally type. ParseDecimal() normalises the separator before converting, so a comma can't
    // reach a coordinate no matter which way the value got in.
    [[nodiscard]] static double ParseDecimal(const String& value); // exposed for callers that already hold the string
    [[nodiscard]] double GetStoredDouble(const char* key, double defaultValue);

    // Persists new data-source / weather-source selections (from the on-device QEX modal) using the
    // exact same NVS-staging + storage-backend logic as the web /save handler, so an on-device
    // change behaves identically to editing via the browser. The caller restarts afterwards to
    // apply it, just like /save does.
    void SaveSourceSelection(const String& dataSource, const String& weatherSource);
};