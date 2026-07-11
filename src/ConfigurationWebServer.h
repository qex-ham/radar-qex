#pragma once

#include <WiFiManager.h> // must precede ESPAsyncWebServer.h: it guards its own HTTP_* enum with #ifndef WEBSERVER_H
#include <ESPAsyncWebServer.h>
#include <Preferences.h>
#include <ArduinoJson.h>

#include "SdCardManager.h"

class CityMapManager; // forward-declared: avoids a circular include with CityMapManager.h, which
                       // itself depends on ConfigurationWebServer for reading stored coordinates

class ConfigurationWebServer {
private:
    AsyncWebServer server;
    Preferences prefs;
    WiFiManager& wm;
    SdCardManager& sdCardManager;
    CityMapManager* cityMapManager = nullptr; // wired via SetCityMapManager() after both globals exist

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

    [[nodiscard]] const String GetStoredString(const char* key) { return GetStoredString(key, ""); }
    [[nodiscard]] const String GetStoredString(const char* key, const char* defaultValue);

    // Persists new data-source / weather-source selections (from the on-device QEX modal) using the
    // exact same NVS-staging + storage-backend logic as the web /save handler, so an on-device
    // change behaves identically to editing via the browser. The caller restarts afterwards to
    // apply it, just like /save does.
    void SaveSourceSelection(const String& dataSource, const String& weatherSource);
};