#include "ConfigurationWebServer.h"
#include "CityMapManager.h"
#include "WiFiNetworkStore.h"
#include <ESPmDNS.h>
#include <SD.h>

static constexpr const char* SD_CONFIG_PATH = "/microradar_config.json";

// An SSID is user-controlled text that ends up inside an HTML attribute, so it has to be escaped -
// a network named My "Home" & Co. would otherwise break the page apart.
static String HtmlEscape(const String& text)
{
    String out;
    out.reserve(text.length() + 8);
    for (size_t i = 0; i < text.length(); i++) {
        const char c = text[i];
        switch (c) {
            case '&':  out += "&amp;";  break;
            case '<':  out += "&lt;";   break;
            case '>':  out += "&gt;";   break;
            case '"':  out += "&quot;"; break;
            case '\'': out += "&#39;";  break;
            default:   out += c;        break;
        }
    }
    return out;
}

// HTML stored in flash
// %PLACEHOLDER% tokens are substituted at serve time by the template processor
static const char CONFIG_HTML[] PROGMEM = R"(
<html>
    <head>
        <meta name="viewport" content="width=device-width, initial-scale=1">
        <title>Configure Micro Radar</title>
        <script src="https://cdn.jsdelivr.net/npm/@tailwindcss/browser@4.3.0"></script>
    </head>
    <body class="font-mono bg-gray-900 text-green-500 min-h-screen p-4 sm:p-0 text-md sm:text-sm">
        <fieldset class="border border-green-500 p-5 w-full max-w-2xl mx-auto sm:m-10">
            <legend class="px-2">Configure Micro Radar</legend>

            <form id="cfg" action="/save" method="POST" class="flex flex-col gap-4 sm:gap-2">

                <div class="flex flex-col sm:flex-row gap-4 sm:gap-5">
                    <label class="flex flex-col sm:flex-row gap-2 flex-1">
                        <span>Latitude:</span>
                        <input
                            name="latitude"
                            type="number"
                            min="-90"
                            step="0.000001"
                            max="90"
                            value='%LATITUDE%'
                            class="border border-green-500 bg-gray-900 w-full px-3 py-2 text-lg sm:text-base sm:px-1 sm:py-0">
                    </label>

                    <label class="flex flex-col sm:flex-row gap-2 flex-1">
                        <span>Longitude:</span>
                        <input
                            name="longitude"
                            type="number"
                            min="-180"
                            step="0.000001"
                            max="180"
                            value='%LONGITUDE%'
                            class="border border-green-500 bg-gray-900 w-full px-3 py-2 text-lg sm:text-base sm:px-1 sm:py-0">
                    </label>
                </div>

                <label class="flex flex-col sm:flex-row items-start sm:items-center gap-2">
                    <span>Radius (in &deg;):</span>
                    <input
                        name="radius"
                        type="number"
                        min="0.000001"
                        step="0.000001"
                        max="2.499999"
                        value='%RADIUS%'
                        class="flex-1 border border-green-500 bg-gray-900 w-full px-3 py-2 text-lg sm:text-base sm:px-1 sm:py-0">
                </label>

                <label class="flex flex-col sm:flex-row items-start sm:items-center gap-2">
                    <span>Timezone (UTC offset):</span>
                    <input
                        name="tz-offset"
                        type="number"
                        min="-12"
                        step="0.5"
                        max="14"
                        value='%TZ_OFFSET%'
                        class="flex-1 border border-green-500 bg-gray-900 w-full px-3 py-2 text-lg sm:text-base sm:px-1 sm:py-0">
                </label>

                <label class="flex flex-col sm:flex-row items-start sm:items-center gap-2">
                    <span>Footer text:</span>
                    <input
                        name="footer"
                        value='%FOOTER%'
                        class="flex-1 border border-green-500 bg-gray-900 w-full px-3 py-2 text-lg sm:text-base sm:px-1 sm:py-0">
                </label>

                <div class="flex flex-col sm:flex-row items-start sm:items-center gap-2">
                    <span>Data source:</span>
                    <label class="flex items-center gap-1">
                        <input type="radio" name="data-source" value="opensky" %DATASOURCE_OPENSKY% class="accent-green-500">
                        <span>OpenSky</span>
                    </label>
                    <label class="flex items-center gap-1">
                        <input type="radio" name="data-source" value="adsblol" %DATASOURCE_ADSBLOL% class="accent-green-500">
                        <span>adsb.lol</span>
                    </label>
                    <label class="flex items-center gap-1">
                        <input type="radio" name="data-source" value="airplaneslive" %DATASOURCE_AIRPLANESLIVE% class="accent-green-500">
                        <span>airplanes.live</span>
                    </label>
                </div>

                <label class="flex flex-col sm:flex-row items-start sm:items-center gap-2">
                    <span>OpenSkyAPI Client ID:</span>
                    <input
                        name="opensky-id"
                        value='%OPENSKY_ID%'
                        class="flex-1 border border-green-500 bg-gray-900 w-full px-3 py-2 text-lg sm:text-base sm:px-1 sm:py-0">
                </label>

                <label class="flex flex-col sm:flex-row items-start sm:items-center gap-2">
                    <span>OpenSkyAPI Client Secret:</span>
                    <input
                        name="opensky-secret"
                        value='%OPENSKY_SECRET%'
                        class="flex-1 border border-green-500 bg-gray-900 w-full px-3 py-2 text-lg sm:text-base sm:px-1 sm:py-0">
                </label>

                <div class="flex flex-col sm:flex-row items-start sm:items-center gap-2">
                    <span>Weather source:</span>
                    <label class="flex items-center gap-1">
                        <input type="radio" name="weather-source" value="openweathermap" %WEATHERSOURCE_OWM% class="accent-green-500">
                        <span>OpenWeatherMap</span>
                    </label>
                    <label class="flex items-center gap-1">
                        <input type="radio" name="weather-source" value="open-meteo" %WEATHERSOURCE_OPENMETEO% class="accent-green-500">
                        <span>Open-Meteo</span>
                    </label>
                </div>

                <label class="flex flex-col sm:flex-row items-start sm:items-center gap-2">
                    <span>OpenWeatherMap API Key (not needed for Open-Meteo):</span>
                    <input
                        name="owm-key"
                        value='%OWM_KEY%'
                        class="flex-1 border border-green-500 bg-gray-900 w-full px-3 py-2 text-lg sm:text-base sm:px-1 sm:py-0">
                </label>

                <div class="flex flex-col sm:flex-row items-start sm:items-center gap-2">
                    <span>Wind direction:</span>
                    <label class="flex items-center gap-1">
                        <input type="radio" name="wind-format" value="degrees" %WINDFORMAT_DEGREES% class="accent-green-500">
                        <span>Degrees</span>
                    </label>
                    <label class="flex items-center gap-1">
                        <input type="radio" name="wind-format" value="cardinal" %WINDFORMAT_CARDINAL% class="accent-green-500">
                        <span>Cardinal points</span>
                    </label>
                </div>

                <div class="flex flex-col sm:flex-row gap-4 sm:justify-between">
                    <label class="flex flex-col sm:flex-row items-start sm:items-center gap-2">
                        <span>Radar sweep:</span>
                        <input
                            name="scanline"
                            type="checkbox"
                            %SCANLINE%
                            class="px-3 sm:px-1 accent-green-500">
                    </label>
                    <label class="flex flex-col sm:flex-row items-start sm:items-center gap-2">
                        <span>Aircraft Info:</span>
                        <input
                            name="infotext"
                            type="checkbox"
                            %INFOTEXT%
                            class="px-3 sm:px-1 accent-green-500">
                    </label>
                    <label class="flex flex-col sm:flex-row items-start sm:items-center gap-2">
                        <span>Directional Aircraft:</span>
                        <input
                            name="triangle"
                            type="checkbox"
                            %TRIANGLE%
                            class="px-3 sm:px-1 accent-green-500">
                    </label>
                    <label class="flex flex-col sm:flex-row items-start sm:items-center gap-2">
                        <span>City Map:</span>
                        <input
                            name="citymap"
                            type="checkbox"
                            %CITYMAP%
                            class="px-3 sm:px-1 accent-green-500">
                    </label>
                    <label class="flex flex-col sm:flex-row items-start sm:items-center gap-2">
                        <span title="One beep for a new aircraft, three for an emergency squawk. Needs a speaker plugged into the board's 2-pin connector.">Sound:</span>
                        <input
                            name="sound"
                            type="checkbox"
                            %SOUND%
                            class="px-3 sm:px-1 accent-green-500">
                    </label>
                </div>

                <div class="flex flex-col sm:flex-row items-start sm:items-center gap-2">
                    <!-- Labelled with the native language names on purpose: this page is in English,
                         and someone who doesn't read English still recognises their own language. -->
                    <span>Language / Idioma / Lingua:</span>
                    <label class="flex items-center gap-1">
                        <input type="radio" name="language" value="en" %LANG_EN% class="accent-green-500">
                        <span>English</span>
                    </label>
                    <label class="flex items-center gap-1">
                        <input type="radio" name="language" value="pt" %LANG_PT% class="accent-green-500">
                        <span>Portugues</span>
                    </label>
                    <label class="flex items-center gap-1">
                        <input type="radio" name="language" value="it" %LANG_IT% class="accent-green-500">
                        <span>Italiano</span>
                    </label>
                </div>

                <div class="flex flex-col sm:flex-row items-start sm:items-center gap-2">
                    <span>Screen colour:</span>
                    <label class="flex items-center gap-1">
                        <input type="radio" name="theme" value="green" %THEME_GREEN% class="accent-green-500">
                        <span>Green</span>
                    </label>
                    <label class="flex items-center gap-1">
                        <input type="radio" name="theme" value="red" %THEME_RED% class="accent-green-500">
                        <span>Red</span>
                    </label>
                </div>

                <div class="flex flex-col sm:flex-row items-start sm:items-center gap-2">
                    <span>Screen orientation:</span>
                    <label class="flex items-center gap-1">
                        <input type="radio" name="orientation" value="usb" %ORIENT_USB% class="accent-green-500">
                        <span>Portrait (footer by USB)</span>
                    </label>
                    <label class="flex items-center gap-1">
                        <input type="radio" name="orientation" value="opposite" %ORIENT_OPPOSITE% class="accent-green-500">
                        <span>Portrait (footer opposite USB)</span>
                    </label>
                    <label class="flex items-center gap-1">
                        <input type="radio" name="orientation" value="landscape" %ORIENT_LANDSCAPE% class="accent-green-500">
                        <span>Landscape</span>
                    </label>
                </div>

                <div class="flex flex-col sm:flex-row items-start sm:items-center gap-2">
                    <span title="Aviation units are what the cockpit reads: knots, feet, nautical miles and feet per minute. Temperature stays in Celsius either way - that is the aviation standard too.">Units:</span>
                    <label class="flex items-center gap-1">
                        <input type="radio" name="units" value="metric" %UNITS_METRIC% class="accent-green-500">
                        <span>Metric (km/h, m, km)</span>
                    </label>
                    <label class="flex items-center gap-1">
                        <input type="radio" name="units" value="aviation" %UNITS_AVIATION% class="accent-green-500">
                        <span>Aviation (kt, ft, NM)</span>
                    </label>
                </div>

                <div class="flex flex-col sm:flex-row items-start sm:items-center gap-2">
                    <span title="The firmware works out which board it is running on at boot and almost always gets it right. Only override this if the screen comes up blank, scrambled or the wrong size - and reboot after saving.">Display board:</span>
                    <label class="flex items-center gap-1">
                        <input type="radio" name="board" value="auto" %BOARD_AUTO% class="accent-green-500">
                        <span>Detect automatically</span>
                    </label>
                    <label class="flex items-center gap-1">
                        <input type="radio" name="board" value="28" %BOARD_28% class="accent-green-500">
                        <span>Force 2.8"</span>
                    </label>
                    <label class="flex items-center gap-1">
                        <input type="radio" name="board" value="35" %BOARD_35% class="accent-green-500">
                        <span>Force 3.5"</span>
                    </label>
                </div>

                <div class="flex flex-col sm:flex-row items-start sm:items-center gap-2">
                    <span>Screen brightness:</span>
                    <input
                        name="brightness"
                        type="range" min="10" max="100" step="5"
                        value='%BRIGHTNESS%'
                        oninput='document.getElementById("brival").textContent=this.value+String.fromCharCode(37)'
                        class="flex-1 accent-green-500">
                    <span id="brival">%BRIGHTNESS%</span>
                    <script>document.getElementById("brival").textContent+=String.fromCharCode(37)</script>
                </div>

                <div class="flex flex-col sm:flex-row items-start sm:items-center gap-2">
                    <span title="Loudness of the beeps. Not a linear scale - a small drop makes a big difference.">Beep volume:</span>
                    <input
                        name="volume"
                        type="range" min="0" max="100" step="5"
                        value='%VOLUME%'
                        oninput='document.getElementById("volval").textContent=this.value+String.fromCharCode(37)'
                        class="flex-1 accent-green-500">
                    <span id="volval">%VOLUME%</span>
                    <script>document.getElementById("volval").textContent+=String.fromCharCode(37)</script>
                </div>

                <div class="flex flex-col sm:flex-row items-start sm:items-center gap-2">
                    <span title="Pitch of the beeps. Low is a soft knock; high is a smoke-alarm chirp.">Beep tone:</span>
                    <input
                        name="tone"
                        type="range" min="400" max="4000" step="100"
                        value='%TONE%'
                        oninput='document.getElementById("toneval").textContent=this.value+" Hz"'
                        class="flex-1 accent-green-500">
                    <span id="toneval">%TONE%</span>
                    <script>document.getElementById("toneval").textContent+=" Hz"</script>
                </div>

                <div class="flex flex-col sm:flex-row items-start sm:items-center gap-2">
                    <span>Save configuration to:</span>
                    <label class="flex items-center gap-1">
                        <input type="radio" name="storage-location" value="internal" %STORAGE_INTERNAL% class="accent-green-500">
                        <span>Internal memory</span>
                    </label>
                    <label class="flex items-center gap-1">
                        <input type="radio" name="storage-location" value="sd" %STORAGE_SD% %SD_DISABLED% class="accent-green-500">
                        <span>SD card%SD_UNAVAILABLE_HINT%</span>
                    </label>
                </div>

                <div class="flex flex-col sm:flex-row items-start sm:items-center justify-between gap-2">
                    <span>City map (fetched from OpenStreetMap, kept on the SD card)%SD_UNAVAILABLE_HINT%:</span>
                    <button
                        id="citymap-refresh-btn"
                        type="button"
                        %SD_DISABLED%
                        class="bg-green-500 text-black px-4 py-3 text-lg sm:text-base sm:px-2 sm:py-0 cursor-pointer disabled:opacity-50 disabled:cursor-default">
                        Refresh from internet
                    </button>
                </div>
                <div id="citymap-refresh-result" class="px-1"></div>

                <div class="flex flex-col sm:flex-row gap-4 sm:gap-5">
                    <input
                        id="save-btn"
                        type="submit"
                        value="Save"
                        class="bg-green-500 text-black mt-4 px-4 py-3 text-lg sm:text-base sm:px-2 sm:py-0 self-start cursor-pointer disabled:opacity-50 disabled:cursor-default">

                        <div id="result" class="mt-4 px-1 sm:px-10"></div>
                </div>
            </form>
        </fieldset>

        <fieldset class="border border-green-500 p-5 w-full max-w-2xl mx-auto sm:mx-10 mt-4">
            <legend class="px-2">Saved WiFi networks</legend>
            <p class="text-sm mb-3 opacity-75">
                Tried in this order on every boot, most recently used first. The device connects to
                whichever one it finds on the air, so moving between places needs no setup. Only the
                network names are shown here - the passwords never leave the device.
            </p>
            %WIFI_NETWORKS%
        </fieldset>

        <fieldset class="border border-red-500 p-5 w-full max-w-2xl mx-auto sm:mx-10 mt-4">
            <legend class="px-2 text-red-500">Danger Zone</legend>
            <div class="flex flex-col sm:flex-row items-start sm:items-center justify-between gap-2">
                <span>Change WiFi network:</span>
                <button
                    id="wifi-reset-btn"
                    type="button"
                    class="bg-red-500 text-black px-4 py-3 text-lg sm:text-base sm:px-2 sm:py-0 cursor-pointer disabled:opacity-50 disabled:cursor-default">
                    Reset WiFi &amp; Restart
                </button>
            </div>
            <div id="wifi-reset-result" class="mt-2 px-1"></div>
        </fieldset>

        <script>
            document.getElementById('cfg').addEventListener('submit', function(e) {
                e.preventDefault();
                // the device restarts mid-request to apply the new config, so the HTTP response
                // may never arrive - disable the button and show a message immediately instead
                // of waiting on it (which is what made the button look unresponsive).
                const btn = document.getElementById('save-btn');
                const resultEl = document.getElementById('result');
                btn.disabled = true;
                btn.value = 'Saving...';
                fetch(this.action, { method: 'POST', body: new FormData(this) }).catch(() => {});

                // Reload once the device is back up, so the page shows what was actually stored
                // rather than what was typed. The countdown is the point: a silent 10-second wait
                // on a page that has stopped responding looks like a crash.
                let secondsLeft = 10;
                const tick = function() {
                    resultEl.textContent = 'Saved - device is restarting. Reloading in '
                                         + secondsLeft + 's...';
                    if (secondsLeft-- <= 0) {
                        resultEl.textContent = 'Reloading...';
                        location.reload();
                        return;
                    }
                    setTimeout(tick, 1000);
                };
                tick();
            });

            document.getElementById('wifi-reset-btn').addEventListener('click', function() {
                if (!confirm('This will erase the saved WiFi network and restart the device. You will need to connect to the "MicroRadar-Setup" hotspot to choose a new network. Continue?')) return;
                this.disabled = true;
                document.getElementById('wifi-reset-result').textContent = 'WiFi credentials cleared - device is restarting...';
                fetch('/wifi-reset', { method: 'POST' }).catch(() => {});
            });

            document.querySelectorAll('.wifi-forget').forEach(function(btn) {
                btn.addEventListener('click', function() {
                    const ssid = this.dataset.ssid;
                    if (!confirm('Forget the network "' + ssid + '"? The device will ask for its password again next time it is the only one in range.')) return;
                    this.disabled = true;
                    // no restart needed: the list lives in NVS and is only read at boot
                    fetch('/wifi-forget', { method: 'POST', body: new URLSearchParams({ ssid: ssid }) })
                        .then(function() { location.reload(); })
                        .catch(function() {});
                });
            });

            document.getElementById('citymap-refresh-btn').addEventListener('click', function() {
                const btn = this;
                const resultEl = document.getElementById('citymap-refresh-result');
                btn.disabled = true;
                resultEl.textContent = 'Requesting...';
                // a successful fetch stages the outline then restarts the device to write it to
                // the SD card, so the connection may drop before the response arrives - that's
                // treated as success too, not an error.
                fetch('/city-map-refresh', { method: 'POST' })
                    .then(r => r.text())
                    .then(html => {
                        resultEl.textContent = html;
                        btn.disabled = false;
                    })
                    .catch(() => {
                        resultEl.textContent = 'Fetching new city map - device is restarting...';
                    });
            });
        </script>
    </body>
</html>
)";

void ConfigurationWebServer::LoadActiveStorageCache() {
    String storage = GetActiveStorageLocation();

    // "sd-pending" means a /save call staged new values while SD wasn't reachable (display was
    // already using the shared SPI bus); the card is free right now, so flush them for real.
    if (storage == "sd-pending") {
        if (sdCardManager.IsAvailable() && FlushNvsConfigToSd()) {
            Serial.println("[ConfigurationWebServer] Flushed pending config to SD card.");
            storage = "sd";
        } else {
            Serial.println("[WARN] Could not flush staged config to SD card; keeping internal memory active.");
            storage = "internal";
        }
        prefs.begin("config", false);
        prefs.putString("storage", storage);
        prefs.end();
    }

    if (storage == "sd") {
        sdConfigLoaded = TryLoadSdConfig(sdConfigCache);
        if (sdConfigLoaded) {
            Serial.println("[ConfigurationWebServer] Loaded config from SD card.");
        } else {
            Serial.println("[WARN] SD storage selected but config could not be loaded from the card; falling back to internal memory.");
        }
    } else {
        Serial.printf("[ConfigurationWebServer] Active storage: %s\n", storage.c_str());
    }
}

void ConfigurationWebServer::Initialise() {
    // start mDNS and check result
    if (!MDNS.begin("microradar")) {
        Serial.println("[WARN] Failed to start mDNS. Continuing without mDNS...");
    }

    // Handle visit to config web server
    server.on("/", HTTP_GET, [&](AsyncWebServerRequest* request) {
        Serial.println("[GET] Handling request to config web server...");

        // read all values up front so the processor lambda can capture by value
        const String latitude = GetStoredString("latitude", "");
        const String longitude = GetStoredString("longitude", "");
        const String radius = GetStoredString("radius", "1.0");
        const String tzOffset = GetStoredString("tz-offset", "0");
        const String footer = GetStoredString("footer", "");
        const String dataSource = GetStoredString("data-source", "opensky");
        const String openskyClientId = GetStoredString("opensky-id", "");
        String openskySecret = GetStoredString("opensky-secret", "");
        String owmKey = GetStoredString("owm-key", "");
        const String weatherSource = GetStoredString("weather-source", "openweathermap");
        const String windFormat = GetStoredString("wind-format", "degrees");
        const String scanlineEnabled = GetStoredString("scanline", "true");
        const String infoTextEnabled = GetStoredString("infotext", "true");
        const String triangleEnabled = GetStoredString("triangle", "true");
        const String cityMapEnabled = GetStoredString("citymap", "true");
        const String soundEnabled = GetStoredString("sound", "true");
        const String volume = GetStoredString("volume", "30");
        const String tone = GetStoredString("tone", "2200");
        const String theme = GetStoredString("theme", "green");
        const String language = GetStoredString("language", "en");
        const String orientation = GetStoredString("orientation", "usb");
        const String board = GetStoredString("board", "auto");
        const String units = GetStoredString("units", "metric");
        const String brightness = GetStoredString("brightness", "100");
        const String activeStorage = GetActiveStorageLocation();
        const bool sdAvailable = sdCardManager.IsAvailable();

        // built here rather than inside the processor lambda, which captures by value and so can't
        // reach the store. SSIDs only - a password is never sent to a browser.
        String wifiNetworksHtml;
        if (wifiNetworkStore == nullptr || wifiNetworkStore->IsEmpty()) {
            wifiNetworksHtml = "<p class='opacity-75'>None saved yet.</p>";
        } else {
            int position = 1;
            for (const auto& network : wifiNetworkStore->Networks()) {
                const String safeSsid = HtmlEscape(network.ssid);
                wifiNetworksHtml +=
                    "<div class='flex items-center justify-between gap-2 border-b border-green-900 py-2'>"
                    "<span>" + String(position++) + ". " + safeSsid + "</span>"
                    "<button type='button' class='wifi-forget bg-red-500 text-black px-3 py-1 sm:py-0 cursor-pointer disabled:opacity-50' "
                    "data-ssid=\"" + safeSsid + "\">Forget</button>"
                    "</div>";
            }
        }

        // mask secrets before sending to client
        std::fill(openskySecret.begin(), openskySecret.end(), '*');
        std::fill(owmKey.begin(), owmKey.end(), '*');

        // template processor called once per %PLACEHOLDER% token found in CONFIG_HTML.
        AsyncWebServerResponse* response = request->beginResponse(
            200, "text/html",
            (const uint8_t*)CONFIG_HTML, sizeof(CONFIG_HTML) - 1,
            [latitude, longitude, radius, tzOffset, footer, dataSource, openskyClientId, openskySecret, owmKey, weatherSource, windFormat, scanlineEnabled, infoTextEnabled, triangleEnabled, cityMapEnabled, soundEnabled, volume, tone, theme, language, orientation, board, units, brightness, activeStorage, sdAvailable, wifiNetworksHtml]
            (const String& var) -> String {
                if (var == "LATITUDE")       return latitude;
                if (var == "LONGITUDE")      return longitude;
                if (var == "RADIUS")         return radius;
                if (var == "TZ_OFFSET")      return tzOffset;
                if (var == "FOOTER")         return footer;
                if (var == "DATASOURCE_OPENSKY") return dataSource == "opensky" ? "checked" : "";
                if (var == "DATASOURCE_ADSBLOL") return dataSource == "adsblol" ? "checked" : "";
                if (var == "DATASOURCE_AIRPLANESLIVE") return dataSource == "airplaneslive" ? "checked" : "";
                if (var == "OPENSKY_ID")     return openskyClientId;
                if (var == "OPENSKY_SECRET") return openskySecret;
                if (var == "OWM_KEY")        return owmKey;
                if (var == "WEATHERSOURCE_OWM")       return weatherSource == "openweathermap" ? "checked" : "";
                if (var == "WEATHERSOURCE_OPENMETEO") return weatherSource == "open-meteo" ? "checked" : "";
                if (var == "WINDFORMAT_DEGREES")  return windFormat == "cardinal" ? "" : "checked"; // degrees is the default
                if (var == "WINDFORMAT_CARDINAL") return windFormat == "cardinal" ? "checked" : "";
                if (var == "SCANLINE")       return scanlineEnabled == "true" ? "checked" : "";
                if (var == "INFOTEXT")       return infoTextEnabled == "true" ? "checked" : "";
                if (var == "TRIANGLE")       return triangleEnabled == "true" ? "checked" : "";
                if (var == "CITYMAP")        return cityMapEnabled == "true" ? "checked" : "";
                if (var == "SOUND")          return soundEnabled == "true" ? "checked" : "";
                if (var == "VOLUME")         return volume;
                if (var == "TONE")           return tone;
                if (var == "LANG_EN")         return language == "pt" || language == "it" ? "" : "checked"; // English is the default
                if (var == "LANG_PT")         return language == "pt" ? "checked" : "";
                if (var == "LANG_IT")         return language == "it" ? "checked" : "";
                if (var == "THEME_GREEN")     return theme == "red" ? "" : "checked"; // green is the default
                if (var == "THEME_RED")       return theme == "red" ? "checked" : "";
                if (var == "ORIENT_USB")      return orientation == "usb" ? "checked" : ""; // portrait, USB side is the default
                if (var == "ORIENT_OPPOSITE") return orientation == "opposite" ? "checked" : "";
                if (var == "ORIENT_LANDSCAPE") return orientation == "landscape" ? "checked" : "";
                if (var == "BOARD_AUTO")      return board == "28" || board == "35" ? "" : "checked"; // auto-detect is the default
                if (var == "BOARD_28")        return board == "28" ? "checked" : "";
                if (var == "BOARD_35")        return board == "35" ? "checked" : "";
                if (var == "UNITS_METRIC")    return units == "aviation" ? "" : "checked"; // metric is the default
                if (var == "UNITS_AVIATION")  return units == "aviation" ? "checked" : "";
                if (var == "BRIGHTNESS")      return brightness;
                if (var == "STORAGE_INTERNAL") return activeStorage == "internal" ? "checked" : "";
                if (var == "STORAGE_SD")       return activeStorage == "sd" ? "checked" : "";
                if (var == "SD_DISABLED")      return sdAvailable ? "" : "disabled";
                if (var == "SD_UNAVAILABLE_HINT") return sdAvailable ? "" : " (not detected)";
                if (var == "WIFI_NETWORKS")    return wifiNetworksHtml;
                return "";
            }
        );
        request->send(response);
        }
    );

    // Handle save submission to web server
    server.on("/save", HTTP_POST, [&](AsyncWebServerRequest* request) {
        Serial.println("[POST] Handling form submission to config web server...");

        // pick the target backend; fall back to internal memory if SD was requested but isn't usable
        const auto* storageParam = request->getParam("storage-location", true);
        String targetStorage = storageParam != nullptr ? storageParam->value() : "internal";
        if (targetStorage == "sd" && !sdCardManager.IsAvailable()) {
            Serial.println("[WARN] SD storage requested but no SD card is available; saving to internal memory instead.");
            targetStorage = "internal";
        }

        // plain param retrieval helper
        auto FieldOrDefault = [request](const char* paramName) -> String {
            const auto* param = request->getParam(paramName, true);
            return param != nullptr ? param->value() : "";
            };

        // Numeric fields are stored with a dot, always. A browser normalises <input type="number">
        // back to a dot before submitting, so this shouldn't fire - but storing the raw string means
        // trusting every current and future client to do that. Normalising on the way IN keeps the
        // stored config canonical, which is what the SD-card JSON and every reader downstream expect.
        auto DecimalFieldOrDefault = [&FieldOrDefault](const char* paramName) -> String {
            String value = FieldOrDefault(paramName);
            value.replace(',', '.');
            return value;
            };

        // secrets: a masked value (contains '*') means the user didn't change it - keep the old one
        String openskySecret = FieldOrDefault("opensky-secret");
        if (openskySecret.indexOf('*') != -1)
            openskySecret = GetStoredString("opensky-secret", "");

        String owmKey = FieldOrDefault("owm-key");
        if (owmKey.indexOf('*') != -1)
            owmKey = GetStoredString("owm-key", "");

        // Config values always land in NVS first. The display already owns the only SPI bus the
        // SD card can use, so an "sd" save can't be written to the card right now - it's staged
        // here (storage="sd-pending") and actually flushed to the card on the next boot, before
        // the display claims the bus (see LoadActiveStorageCache()). The restart happens either way.
        prefs.begin("config", false);
        prefs.putString("latitude", DecimalFieldOrDefault("latitude"));
        prefs.putString("longitude", DecimalFieldOrDefault("longitude"));
        prefs.putString("radius", DecimalFieldOrDefault("radius"));
        prefs.putString("tz-offset", DecimalFieldOrDefault("tz-offset"));
        prefs.putString("footer", FieldOrDefault("footer"));
        prefs.putString("data-source", FieldOrDefault("data-source"));
        prefs.putString("opensky-id", FieldOrDefault("opensky-id"));
        prefs.putString("opensky-secret", openskySecret);
        prefs.putString("owm-key", owmKey);
        prefs.putString("weather-source", FieldOrDefault("weather-source"));
        prefs.putString("wind-format", FieldOrDefault("wind-format"));
        prefs.putString("theme", FieldOrDefault("theme"));
        prefs.putString("language", FieldOrDefault("language"));
        prefs.putString("orientation", FieldOrDefault("orientation"));
        prefs.putString("board", FieldOrDefault("board"));
        prefs.putString("units", FieldOrDefault("units"));
        prefs.putString("brightness", FieldOrDefault("brightness"));
        prefs.putString("scanline", request->hasParam("scanline", true) ? "true" : "false");
        prefs.putString("triangle", request->hasParam("triangle", true) ? "true" : "false");
        prefs.putString("infotext", request->hasParam("infotext", true) ? "true" : "false");
        prefs.putString("citymap", request->hasParam("citymap", true) ? "true" : "false");
        prefs.putString("sound", request->hasParam("sound", true) ? "true" : "false");
        prefs.putString("volume", FieldOrDefault("volume"));
        prefs.putString("tone", FieldOrDefault("tone"));
        prefs.putString("storage", targetStorage == "sd" ? "sd-pending" : "internal");
        prefs.end();

        request->send(200, "text/html", "Saved - restarting device...");
        ESP.restart();
        }
    );

    // Handle manual "refresh city map from internet" request
    server.on("/city-map-refresh", HTTP_POST, [&](AsyncWebServerRequest* request) {
        Serial.println("[POST] Handling manual city map refresh request...");

        if (cityMapManager == nullptr) {
            request->send(200, "text/html", "City map feature is not available.");
            return;
        }
        if (!sdCardManager.IsAvailable()) {
            request->send(200, "text/html", "No SD card detected - the city map requires one.");
            return;
        }

        if (cityMapManager->ForceRefresh()) {
            request->send(200, "text/html", "Fetching new city map - restarting to write it to the SD card...");
            ESP.restart();
        } else {
            request->send(200, "text/html", "Failed to fetch city map - check that coordinates are set and the Serial Monitor for details.");
        }
        }
    );

    // Drop one remembered network. No restart: the list lives in NVS and is only read at boot, so
    // the running connection is untouched - forgetting the network you're currently on simply means
    // the device won't reconnect to it automatically next time.
    server.on("/wifi-forget", HTTP_POST, [&](AsyncWebServerRequest* request) {
        const auto* param = request->getParam("ssid", true);
        if (param == nullptr || wifiNetworkStore == nullptr) {
            request->send(400, "text/plain", "Missing ssid.");
            return;
        }

        const bool removed = wifiNetworkStore->Forget(param->value());
        request->send(200, "text/plain", removed ? "Network forgotten." : "That network wasn't saved.");
        }
    );

    // Handle WiFi reset request: erases saved credentials and reboots into the setup hotspot
    server.on("/wifi-reset", HTTP_POST, [&](AsyncWebServerRequest* request) {
        Serial.println("[POST] Handling WiFi reset request...");
        request->send(200, "text/html", "WiFi credentials cleared - restarting into setup mode...");
        wm.resetSettings();
        ESP.restart();
        }
    );

    server.begin();
}

// the "storage" key always lives in NVS (never in the SD file itself), so the device can tell
// which backend is active even when no card is inserted.
String ConfigurationWebServer::GetActiveStorageLocation()
{
    prefs.begin("config", true);
    const String storage = prefs.getString("storage", "internal");
    prefs.end();
    return storage;
}

bool ConfigurationWebServer::TryLoadSdConfig(JsonDocument& doc)
{
    if (!sdCardManager.IsAvailable())
        return false;

    File file = SD.open(SD_CONFIG_PATH, FILE_READ);
    if (!file)
        return false;

    const DeserializationError error = deserializeJson(doc, file);
    file.close();
    return error == DeserializationError::Ok;
}

// Copies whatever is currently in NVS (the staging area every /save writes to) onto the SD
// card as a single JSON file. Only safe to call while the SD card's SPI bus isn't also claimed
// by the display - see LoadActiveStorageCache().
bool ConfigurationWebServer::FlushNvsConfigToSd()
{
    prefs.begin("config", true);
    JsonDocument doc;
    doc["latitude"] = prefs.getString("latitude", "");
    doc["longitude"] = prefs.getString("longitude", "");
    doc["radius"] = prefs.getString("radius", "1.0");
    doc["tz-offset"] = prefs.getString("tz-offset", "0");
    doc["footer"] = prefs.getString("footer", "");
    doc["data-source"] = prefs.getString("data-source", "opensky");
    doc["opensky-id"] = prefs.getString("opensky-id", "");
    doc["opensky-secret"] = prefs.getString("opensky-secret", "");
    doc["owm-key"] = prefs.getString("owm-key", "");
    doc["weather-source"] = prefs.getString("weather-source", "openweathermap");
    doc["wind-format"] = prefs.getString("wind-format", "degrees");
    doc["theme"] = prefs.getString("theme", "green");
    doc["language"] = prefs.getString("language", "en");
    doc["orientation"] = prefs.getString("orientation", "usb");
    doc["board"] = prefs.getString("board", "auto");
    doc["units"] = prefs.getString("units", "metric");
    doc["brightness"] = prefs.getString("brightness", "100");
    doc["scanline"] = prefs.getString("scanline", "true");
    doc["triangle"] = prefs.getString("triangle", "true");
    doc["infotext"] = prefs.getString("infotext", "true");
    doc["citymap"] = prefs.getString("citymap", "true");
    doc["sound"] = prefs.getString("sound", "true");
    doc["volume"] = prefs.getString("volume", "30");
    doc["tone"] = prefs.getString("tone", "2200");
    prefs.end();

    File file = SD.open(SD_CONFIG_PATH, FILE_WRITE);
    if (!file) {
        Serial.println("[ERROR] Failed to open config file on SD card for writing.");
        return false;
    }
    serializeJson(doc, file);
    file.close();
    return true;
}

void ConfigurationWebServer::SaveSourceSelection(const String& dataSource, const String& weatherSource)
{
    // Mirror the web /save flow: re-stage the COMPLETE current config into NVS (so nothing else is
    // lost), swap in the two new values, and pick the storage backend. For SD storage the card
    // isn't writable now (the display owns the shared SPI bus), so mark it "sd-pending" and let
    // LoadActiveStorageCache() flush NVS -> SD on the next boot - exactly what /save does.
    const bool usingSd = (GetActiveStorageLocation() == "sd");

    // read the current effective values first (GetStoredString reads whichever backend is active)
    const String latitude      = GetStoredString("latitude", "");
    const String longitude     = GetStoredString("longitude", "");
    const String radius        = GetStoredString("radius", "1.0");
    const String tzOffset      = GetStoredString("tz-offset", "0");
    const String footer        = GetStoredString("footer", "");
    const String openskyId     = GetStoredString("opensky-id", "");
    const String openskySecret = GetStoredString("opensky-secret", "");
    const String owmKey        = GetStoredString("owm-key", "");
    const String windFormat    = GetStoredString("wind-format", "degrees");
    const String theme         = GetStoredString("theme", "green");
    const String language      = GetStoredString("language", "en");
    const String orientation   = GetStoredString("orientation", "usb");
    const String board         = GetStoredString("board", "auto");
    const String units         = GetStoredString("units", "metric");
    const String brightness    = GetStoredString("brightness", "100");
    const String scanline      = GetStoredString("scanline", "true");
    const String triangle      = GetStoredString("triangle", "true");
    const String infotext      = GetStoredString("infotext", "true");
    const String citymap       = GetStoredString("citymap", "true");
    const String sound         = GetStoredString("sound", "true");
    const String volume        = GetStoredString("volume", "30");
    const String tone          = GetStoredString("tone", "2200");

    prefs.begin("config", false);
    prefs.putString("latitude", latitude);
    prefs.putString("longitude", longitude);
    prefs.putString("radius", radius);
    prefs.putString("tz-offset", tzOffset);
    prefs.putString("footer", footer);
    prefs.putString("data-source", dataSource);       // the newly chosen ADS-B source
    prefs.putString("opensky-id", openskyId);
    prefs.putString("opensky-secret", openskySecret);
    prefs.putString("owm-key", owmKey);
    prefs.putString("weather-source", weatherSource); // the newly chosen weather source
    prefs.putString("wind-format", windFormat);
    prefs.putString("theme", theme);
    prefs.putString("language", language);
    prefs.putString("orientation", orientation);
    prefs.putString("board", board);
    prefs.putString("units", units);
    prefs.putString("brightness", brightness);
    prefs.putString("scanline", scanline);
    prefs.putString("triangle", triangle);
    prefs.putString("infotext", infotext);
    prefs.putString("citymap", citymap);
    prefs.putString("sound", sound);
    prefs.putString("volume", volume);
    prefs.putString("tone", tone);
    prefs.putString("storage", usingSd ? "sd-pending" : "internal");
    prefs.end();
}

const String ConfigurationWebServer::GetStoredString(const char* key, const char* defaultValue)
{
    if (sdConfigLoaded) {
        const char* value = sdConfigCache[key] | defaultValue;
        return String(value);
    }

    prefs.begin("config", true);
    const String value = prefs.getString(key, defaultValue);
    prefs.end();
    return value;
}

// See the warning in the header: a decimal comma must never reach atof().
double ConfigurationWebServer::ParseDecimal(const String& value)
{
    String normalised = value;
    normalised.replace(',', '.');
    return normalised.toDouble();
}

double ConfigurationWebServer::GetStoredDouble(const char* key, double defaultValue)
{
    const String value = GetStoredString(key, "");
    if (value.isEmpty()) return defaultValue; // unset - "" would otherwise parse as a perfectly plausible 0.0
    return ParseDecimal(value);
}