#include "AircraftManager.h"
#include "DrawHelpers.h"
#include "NetworkLock.h"
#include "Language.h"
#include "Theme.h"
#include "ScreenLayout.h"
#include "Units.h"

using Lang::Str;
using Lang::T;

// The 10px strip immediately below the radar sprite, shared by the source labels (at the two ends)
// and the emergency squawk banner (centred). Measured up from the bottom edge rather than down from
// the sprite, because it belongs to the footer strip: 320 - 46 = 274 on the 2.8", where it has
// always sat.
constexpr int SOURCE_ROW_ABOVE_BOTTOM = ScreenLayout::PORTRAIT_FOOTER_H;
static int SourceRowY(LGFX& tft) { return tft.height() - SOURCE_ROW_ABOVE_BOTTOM; }

#include <ArduinoJson.h>

void AircraftManager::Initialise()
{
    // get centre point + radius
    lat = configServer.GetStoredDouble("latitude", 0.0);
    lon = configServer.GetStoredDouble("longitude", 0.0);
    rad = configServer.GetStoredDouble("radius", 1.0);

    // configuration
    const String renderText = configServer.GetStoredString("infotext");
    const String renderTris = configServer.GetStoredString("triangle");
    if (!renderText.isEmpty()) displayInfoText = renderText == "true" ? true : false;
    if (!renderTris.isEmpty()) displayTriangles = renderTris == "true" ? true : false;

    const String source = configServer.GetStoredString("data-source");
    if (!source.isEmpty()) dataSource = source;
    activeSource = dataSource; // we start on the user's choice; failover only moves us off it

    const String wSource = configServer.GetStoredString("weather-source");
    if (!wSource.isEmpty()) weatherSource = wSource;

    if (!UsesAdsbV2()) {
        // calculate how often we can call OpenSky API before being rate limited
        constexpr int MS_PER_DAY = 24 * 60 * 60 * 1000;
        constexpr int ANONYMOUS_TOKENS_PER_DAY = 400;
        constexpr int AUTHED_TOKENS_PER_DAY = 4000;
        constexpr int TOKEN_BUFFER = 3;
        int dailyRequestBudget = ANONYMOUS_TOKENS_PER_DAY - TOKEN_BUFFER; // non-authed tokens minus buffer

        const String token = authHandler.GetValidToken(configServer.GetStoredString("opensky-id"), configServer.GetStoredString("opensky-secret"));
        if (!token.isEmpty())
            dailyRequestBudget = AUTHED_TOKENS_PER_DAY - TOKEN_BUFFER; // authed tokens minus buffer

        fetchInterval = MS_PER_DAY / dailyRequestBudget;
    } else {
        // adsb.lol documents no rate limit; airplanes.live allows 1 request/second. 10s is a
        // responsive default that stays well inside both.
        fetchInterval = 10000;
    }

    // fetch happens on its own core so the render loop (and the radar sweep) never blocks
    // waiting on the network - see FetchTaskLoop().
    stateMutex = xSemaphoreCreateMutex();
    xTaskCreatePinnedToCore(FetchTaskTrampoline, "AircraftFetch", 8192, this, 1, &fetchTaskHandle, 0);
}

bool AircraftManager::FetchFromOpenSky(double snapLat, double snapLon, double snapRad, std::vector<Aircraft>& outAircraft)
{
    const String token = authHandler.GetValidToken(
        configServer.GetStoredString("opensky-id"),
        configServer.GetStoredString("opensky-secret")
    );

    std::vector<std::pair<String, String>> headers = {};
    if (!token.isEmpty()) headers.push_back({ "Authorization", "Bearer " + token });

    JsonDocument doc;
    HttpResult result = http.Get(
        "https://opensky-network.org/api/states/all",
        doc,
        {
          {"lamin", String(snapLat - snapRad)},
          {"lamax", String(snapLat + snapRad)},
          {"lomin", String(snapLon - snapRad)},
          {"lomax", String(snapLon + snapRad)}
        },
        headers
    );

    if (!result.success) {
        Serial.print("[WARN] OpenSky API request failed: ");
        Serial.println(result.errorMessage);
        return false;
    }

    outAircraft = JsonParser::ParseArray<Aircraft>(doc["states"]);
    return true;
}

// adsb.lol and airplanes.live serve the same ADSBExchange v2 payload (an "ac" array of named-field
// objects), so they share one fetch + parse path; only the URL spells the query differently.
bool AircraftManager::FetchFromAdsbV2(double snapLat, double snapLon, double snapRad, std::vector<Aircraft>& outAircraft)
{
    constexpr float NM_PER_DEGREE_LAT = 60.0f; // 1 degree latitude ~= 60 nautical miles
    constexpr float MAX_RADIUS_NM = 250.0f;    // API-documented cap on both sources
    const float radiusNm = min((float)(snapRad * NM_PER_DEGREE_LAT), MAX_RADIUS_NM);

    const bool isAirplanesLive = activeSource == "airplaneslive"; // activeSource, not dataSource: a failover changes which one we actually call
    const String url = isAirplanesLive
        ? "https://api.airplanes.live/v2/point/" + String(snapLat, 6)
              + "/" + String(snapLon, 6)
              + "/" + String(radiusNm, 1)
        : "https://api.adsb.lol/v2/lat/" + String(snapLat, 6)
              + "/lon/" + String(snapLon, 6)
              + "/dist/" + String(radiusNm, 1);

    JsonDocument doc;
    HttpResult result = http.Get(url, doc);

    if (!result.success) {
        Serial.print(isAirplanesLive ? "[WARN] airplanes.live API request failed: " : "[WARN] adsb.lol API request failed: ");
        Serial.println(result.errorMessage);
        return false;
    }

    for (JsonVariant item : doc["ac"].as<JsonArray>())
        outAircraft.push_back(ParseAdsbV2Aircraft(item));

    return true;
}

// hexdb.io answers "which airports does this callsign fly between" - the one thing no ADS-B feed
// carries. Runs on the fetch task; a miss is cached like a hit so a routeless callsign (private
// flights, most military) is never asked about twice.
AircraftManager::AircraftRoute AircraftManager::FetchRoute(const String& callsign)
{
    AircraftRoute route;

    // The JsonDocument is scoped so it is FREED before the airport lookups below run. Each of those
    // opens its own TLS connection, and a handshake needs a ~35-45KB *contiguous* block; holding
    // this document open across them was pushing the largest free block down to ~41KB, right at the
    // edge of what the handshake needs (see the heap notes in HttpRequestManager.cpp).
    String legs;
    {
        JsonDocument doc;
        HttpResult result;
        {
            const NetworkLock lock;
            result = http.Get("https://hexdb.io/api/v1/route/icao/" + callsign, doc);
        }

        // A transport-level failure (TLS handshake, DNS, timeout) tells us nothing about whether
        // this flight has a route, so leave it UNresolved: the caller won't cache it and the detail
        // screen will ask again. Caching it would turn one bad handshake into a permanent "no route".
        if (result.statusCode <= 0) {
            Serial.println("[WARN] hexdb route lookup failed for '" + callsign + "': " + result.errorMessage);
            return route;
        }

        route.resolved = true; // the server answered, so its answer is final - a 404 here really does mean "no route on file"

        // an unknown callsign answers 404 with an error body, which Get() still reports as a
        // completed round-trip - the absence of "route" is what actually means "no route on file"
        if (doc["route"].isNull()) {
            Serial.println("[INFO] hexdb has no route for '" + callsign + "' (HTTP " + String(result.statusCode) + ")");
            return route;
        }

        // "LPPT-KBOS", or "SBGR-SBBR-SBSP" for a multi-leg flight: first leg is where it started,
        // last is where it ends up
        legs = doc["route"].as<String>();
        Serial.println("[INFO] hexdb route for '" + callsign + "': " + legs);
    }

    const int firstDash = legs.indexOf('-');
    const int lastDash = legs.lastIndexOf('-');
    if (firstDash < 0)
        return route;

    route.origin = DescribeAirport(legs.substring(0, firstDash));
    route.destination = DescribeAirport(legs.substring(lastDash + 1));
    return route;
}

String AircraftManager::DescribeAirport(const String& icao)
{
    if (icao.isEmpty()) return "";

    const auto cached = airportCache.find(icao);
    if (cached != airportCache.end()) return cached->second;

    JsonDocument doc;
    HttpResult result;
    {
        const NetworkLock lock;
        result = http.Get("https://hexdb.io/api/v1/airport/icao/" + icao, doc);
    }

    // same rule as FetchRoute: a failed round-trip isn't an answer, so show the raw ICAO for now but
    // don't cache it - the next lookup gets another chance at the proper name
    if (result.statusCode <= 0) {
        Serial.println("[WARN] hexdb airport lookup failed for " + icao + ": " + result.errorMessage);
        return icao;
    }

    String label = icao; // an airport hexdb doesn't know still shows up as its raw ICAO code
    if (!doc["region_name"].isNull()) {
        const String code = doc["iata"].isNull() ? icao : doc["iata"].as<String>();
        label = code + " - " + doc["region_name"].as<String>();
    }

    if (airportCache.size() > 64) airportCache.clear(); // a session's worth of taps can't grow the heap without bound
    airportCache[icao] = label;
    return label;
}

// picks up a request left by ShowAircraftDetail() on the render thread. Called from inside the
// fetch task's idle wait, so a tapped aircraft gets its route in a fraction of a second rather than
// whenever the next aircraft poll happens to come round (which on OpenSky can be minutes away).
void AircraftManager::ServePendingRouteRequest()
{
    xSemaphoreTake(stateMutex, portMAX_DELAY);
    const String callsign = pendingRouteCallsign;
    pendingRouteCallsign = "";
    xSemaphoreGive(stateMutex);

    if (callsign.isEmpty()) return;

    const AircraftRoute route = FetchRoute(callsign);

    // only a real answer goes in the cache: caching a failed lookup would freeze the screen on
    // "no route" forever, since a cached entry is never asked about again
    if (!route.resolved) return;

    xSemaphoreTake(stateMutex, portMAX_DELAY);
    if (routeCache.size() > 64) routeCache.clear();
    routeCache[callsign] = route;

    // The lookup above takes seconds, and the detail screen re-asks on every frame until it sees a
    // cached answer - so by now it has queued this same callsign again. Drop that stale request:
    // it's answered, and serving it would fetch the identical route a second time.
    if (pendingRouteCallsign == callsign) pendingRouteCallsign = "";
    xSemaphoreGive(stateMutex);
}

void AircraftManager::AdjustZoom(float factor)
{
    constexpr double MIN_RAD = 0.01;
    constexpr double MAX_RAD = 2.499999; // matches the config screen's upper bound

    xSemaphoreTake(stateMutex, portMAX_DELAY);
    rad *= factor;
    if (rad < MIN_RAD) rad = MIN_RAD;
    if (rad > MAX_RAD) rad = MAX_RAD;
    xSemaphoreGive(stateMutex);
}

void AircraftManager::FetchTaskTrampoline(void* param)
{
    static_cast<AircraftManager*>(param)->FetchTaskLoop();
}

// Runs on the fetch task. Three failures in a row is the signal that the server is down rather than
// that one request got unlucky - at a 10s poll that's half a minute of silence, which is long past
// the point of blaming a dropped packet.
void AircraftManager::HandleFetchOutcome(bool success)
{
    if (success) {
        consecutiveFailures = 0;
        return;
    }

    consecutiveFailures++;

    // Nothing to fail over to from OpenSky: it's a different API entirely, with its own auth and its
    // own rate limits, so silently moving a user off it would change the poll interval under them.
    if (!UsesAdsbV2() || consecutiveFailures < FAILOVER_AFTER_FAILURES) return;

    const String replacement = OtherAdsbV2Source(activeSource);
    Serial.println("[INFO] " + activeSource + " failed " + String(consecutiveFailures)
                 + " times in a row; switching to " + replacement + ".");

    xSemaphoreTake(stateMutex, portMAX_DELAY);
    activeSource = replacement;
    xSemaphoreGive(stateMutex);

    consecutiveFailures = 0;
    failedOverAt = millis();
}

void AircraftManager::FetchTaskLoop()
{
    for (;;) {
        double snapLat, snapLon, snapRad;
        xSemaphoreTake(stateMutex, portMAX_DELAY);
        snapLat = lat;
        snapLon = lon;
        snapRad = rad;
        xSemaphoreGive(stateMutex);

        // An outage must not demote the user's choice for good, so periodically give it another go.
        // If it's still down, it just fails three more times and flips back - self-correcting, and
        // it costs nothing but a few stale polls once every PRIMARY_RETRY_MS.
        if (activeSource != dataSource && (millis() - failedOverAt) > PRIMARY_RETRY_MS) {
            Serial.println("[INFO] Giving " + dataSource + " another try after the failover window.");
            xSemaphoreTake(stateMutex, portMAX_DELAY);
            activeSource = dataSource;
            xSemaphoreGive(stateMutex);
            consecutiveFailures = 0;
        }

        std::vector<Aircraft> aircraft;
        bool success;
        {
            // covers the HTTP round-trip AND the JSON parse inside Fetch* - both are heap-heavy,
            // so this must not overlap WeatherManager's/CityMapManager's fetches on the main thread
            const NetworkLock lock;
            success = UsesAdsbV2()
                ? FetchFromAdsbV2(snapLat, snapLon, snapRad, aircraft)
                : FetchFromOpenSky(snapLat, snapLon, snapRad, aircraft);
        }

        HandleFetchOutcome(success);

        if (success) {
            xSemaphoreTake(stateMutex, portMAX_DELAY);
            pendingAircraft = std::move(aircraft);
            pendingReady = true;
            xSemaphoreGive(stateMutex);
        }

        // Idle out the fetch interval in slices instead of one long sleep, so a route lookup asked
        // for by the detail screen is served within ~250ms. Sleeping the whole interval would make
        // a tapped aircraft wait for the next aircraft poll - up to several minutes on OpenSky.
        constexpr unsigned long IDLE_SLICE_MS = 250;
        for (unsigned long waited = 0; waited < fetchInterval; waited += IDLE_SLICE_MS) {
            ServePendingRouteRequest();
            vTaskDelay(pdMS_TO_TICKS(IDLE_SLICE_MS));
        }
    }
}

void AircraftManager::Update()
{
    std::vector<Aircraft> aircraft;
    bool hasNewData = false;

    xSemaphoreTake(stateMutex, portMAX_DELAY);
    if (pendingReady) {
        aircraft = std::move(pendingAircraft);
        pendingReady = false;
        hasNewData = true;
    }
    const bool sourceChanged = (activeSource != lastDrawnSource);
    xSemaphoreGive(stateMutex);

    // the fetch task may have failed over to the other ADS-B source; repaint the label so the screen
    // never claims to be polling something it isn't. Outside the mutex - DrawSourceLabels takes it.
    if (sourceChanged) DrawSourceLabels();

    if (!hasNewData) return;

    const unsigned long now = millis();

    // Everything in the sky is "new" on the first poll, so the opening batch lights and sounds
    // nothing: a dozen beeps in a row at boot reads as a fault, not as a dozen aircraft.
    const bool announce = firstBatchSeen;
    firstBatchSeen = true;

    for (auto& ac : aircraft) {
        auto it = trackedAircraft.find(ac.icao24);
        if (it == trackedAircraft.end()) {
            trackedAircraft.emplace(ac.icao24, TrackedAircraft{ ac, now });
            if (!announce) continue;

            if (IsEmergencySquawk(ac.squawk)) {
                led.StartBlink(StatusLed::Color::Red, 3);
                buzzer.Beep(Buzzer::Pattern::Emergency);
            } else {
                led.StartBlink(StatusLed::Color::Green, 2);
                buzzer.Beep(Buzzer::Pattern::NewAircraft);
            }
        } else {
            // blink red on the transition into an emergency squawk, not just on first appearance
            if (!IsEmergencySquawk(it->second.state.squawk) && IsEmergencySquawk(ac.squawk)) {
                led.StartBlink(StatusLed::Color::Red, 3);
                buzzer.Beep(Buzzer::Pattern::Emergency);
            }
            it->second.Update(ac, now);
        }
    }

    // remove any planes that disappeared from the feed
    for (auto it = trackedAircraft.begin(); it != trackedAircraft.end(); ) {
        bool aircraftPresent = std::any_of(aircraft.begin(), aircraft.end(), [&](const Aircraft& ac) { return ac.icao24 == it->first; });
        if (!aircraftPresent)
            it = trackedAircraft.erase(it);
        else
            ++it;
    }
}

void AircraftManager::Draw(LGFX_Sprite& backbuffer)
{
    DrawRadarCircles(backbuffer);

    for (auto& [icao, tracked] : trackedAircraft) {
        if (tracked.state.onGround) continue;

        tracked.Tick();
        auto [predLat, predLon] = tracked.GetDisplayPosition();
        tracked.SampleTrail(millis());
        DrawAircraftTrail(backbuffer, tracked, predLat, predLon);

        auto [x, y] = ProjectCoordinateToScreen(predLat, predLon);

        if (displayInfoText)
            DrawAircraftInfo(backbuffer, x, y, tracked);

        if (displayTriangles)
            DrawAircraftIcon(backbuffer, x, y, tracked);
        else
            backbuffer.fillCircle(x, y, 3, AircraftColor(tracked));
    }
}

// squawk banner: centred, just above QEX (main.cpp), flush with the radar backbuffer's
// bottom edge so it never gets erased by the per-frame backbuffer.pushSprite()
void AircraftManager::DrawEmergencyBanner()
{
    String activeSquawk = "";
    for (auto& [icao, tracked] : trackedAircraft) {
        if (tracked.state.onGround) continue;
        if (IsEmergencySquawk(tracked.state.squawk)) {
            activeSquawk = tracked.state.squawk;
            break;
        }
    }

    if (activeSquawk == lastDrawnEmergencySquawk) return;
    lastDrawnEmergencySquawk = activeSquawk;

    constexpr int BANNER_HEIGHT = 10;

    if (ScreenLayout::IsLandscape(tft)) {
        using namespace ScreenLayout::Land;
        // Landscape gives the squawk its own row in the chrome column, clear of the source labels,
        // so it can clear the whole column width.
        tft.fillRect(COL_X, SQUAWK_Y, COL_W, BANNER_HEIGHT, lgfx::color888(0, 0, 0));
        if (!activeSquawk.isEmpty()) {
            tft.setTextSize(1);
            tft.setTextColor(lgfx::color888(255, 0, 0));
            tft.drawCentreString(activeSquawk, COL_CX, SQUAWK_Y);
        }
        return;
    }

    // The banner shares this row with the source labels, so it must NOT clear the full width - that
    // would erase them every time the squawk changes. It only ever draws a centred 4-digit squawk,
    // so clearing a band around the centre is enough, and that band stays clear of the labels at
    // either end on both panels. On the 2.8" this is x 74..150, exactly where it has always been.
    constexpr int BANNER_CLEAR_W = 76;
    const int bannerClearX = tft.width() / 2 - 46;
    const int rowY = SourceRowY(tft);

    tft.fillRect(bannerClearX, rowY, BANNER_CLEAR_W, BANNER_HEIGHT, lgfx::color888(0, 0, 0));
    if (!activeSquawk.isEmpty()) {
        tft.setTextSize(1);
        tft.setTextColor(lgfx::color888(255, 0, 0));
        tft.drawCentreString(activeSquawk, tft.width() / 2, rowY);
    }
}

void AircraftManager::ForceRedrawEmergencyBanner()
{
    lastDrawnEmergencySquawk = "\x01"; // sentinel forces the next DrawEmergencyBanner() call to redraw unconditionally
}

// colours the aircraft by barometric altitude (metres): low/red climbing or
// descending through to high/blue cruise, mirroring common ADS-B altitude legends
uint32_t AircraftManager::AltitudeColor(float altitudeMeters) const
{
    struct Stop { float altitude; uint8_t r, g, b; };
    static constexpr Stop stops[] = {
        {    0.0f, 255, 100,   0 }, // orange - low altitude (kept clear of pure red, reserved for emergency squawks)
        { 1500.0f, 255, 140,   0 }, // orange
        { 3500.0f, 255, 230,   0 }, // yellow
        { 6000.0f,   0, 255,   0 }, // green  - typical cruise
        { 9000.0f,   0, 200, 255 }, // cyan/blue - high altitude
    };
    constexpr int stopCount = sizeof(stops) / sizeof(stops[0]);

    if (altitudeMeters <= stops[0].altitude)
        return lgfx::color888(stops[0].r, stops[0].g, stops[0].b);
    if (altitudeMeters >= stops[stopCount - 1].altitude)
        return lgfx::color888(stops[stopCount - 1].r, stops[stopCount - 1].g, stops[stopCount - 1].b);

    for (int i = 1; i < stopCount; i++) {
        if (altitudeMeters > stops[i].altitude) continue;

        const Stop& lo = stops[i - 1];
        const Stop& hi = stops[i];
        const float t = (altitudeMeters - lo.altitude) / (hi.altitude - lo.altitude);

        const uint8_t r = static_cast<uint8_t>(lo.r + t * (hi.r - lo.r));
        const uint8_t g = static_cast<uint8_t>(lo.g + t * (hi.g - lo.g));
        const uint8_t b = static_cast<uint8_t>(lo.b + t * (hi.b - lo.b));
        return lgfx::color888(r, g, b);
    }

    return lgfx::color888(stops[stopCount - 1].r, stops[stopCount - 1].g, stops[stopCount - 1].b); // unreachable
}

// emergency/hijack/radio-failure squawk codes (ICAO), rendered in red regardless of altitude
bool AircraftManager::IsEmergencySquawk(const String& squawk) const
{
    return squawk == "7500" || squawk == "7600" || squawk == "7700";
}

bool AircraftManager::IsHelicopter(const TrackedAircraft& tracked) const
{
    // rotorcraft category code: OpenSky numbers it "8", the ADS-B v2 sources use the code "A7"
    const String& c = tracked.state.category;
    return c == "8" || c == "A7";
}

bool AircraftManager::IsMilitary(const TrackedAircraft& tracked) const
{
    // only the ADS-B v2 sources populate this (dbFlags bit 0); always false on OpenSky
    return tracked.state.military;
}

uint32_t AircraftManager::AircraftColor(const TrackedAircraft& tracked) const
{
    if (IsEmergencySquawk(tracked.state.squawk))
        return lgfx::color888(255, 0, 0);
    return AltitudeColor(tracked.state.baroAltitude);
}

void AircraftManager::DrawRadarCircles(LGFX_Sprite& backbuffer) const
{
    const int CENTRE = ScreenLayout::RadarHalf - 1;
    const int OUTER = ScreenLayout::RadarHalf - 1;
    constexpr int RING_THICKNESS = 1; // px, increase for thicker range rings

    auto drawRing = [&](int radius, uint32_t color) {
        const int inner = std::max(0, radius - RING_THICKNESS);
        backbuffer.fillArc(CENTRE, CENTRE, inner, radius, 0, 360, color);
    };

    const int outerRadius = OUTER;
    const int midRadius = (OUTER / 3) * 2;
    const int innerRadius = OUTER / 3;

    drawRing(outerRadius, Theme::Primary(200));
    drawRing(midRadius, Theme::Primary(64));
    drawRing(innerRadius, Theme::Primary(32));

    // ring distance legends: each ring's pixel radius is a fraction of OUTER, which represents the
    // configured `rad` (degrees) - convert using ~111.32km/deg latitude, then let Units render it in
    // whichever system the user picked. Recomputed every frame, so they track AdjustZoom() live.
    constexpr float KM_PER_DEGREE = 111.32f;
    backbuffer.setTextSize(1);
    backbuffer.setTextColor(lgfx::color888(255, 255, 0)); // QEX yellow
    const int kmLabelX = CENTRE + 8; // just right of the vertical crosshair, clear of the N/S letters
    backbuffer.drawString(Units::Distance((outerRadius / (float)OUTER) * rad * KM_PER_DEGREE), kmLabelX, CENTRE - outerRadius);
    backbuffer.drawString(Units::Distance((midRadius / (float)OUTER) * rad * KM_PER_DEGREE), kmLabelX, CENTRE - midRadius);
    backbuffer.drawString(Units::Distance((innerRadius / (float)OUTER) * rad * KM_PER_DEGREE), kmLabelX, CENTRE - innerRadius);

    // N-S and O-L crosshair through the centre
    backbuffer.drawLine(CENTRE, 0, CENTRE, ScreenLayout::Radar - 1, Theme::Primary(96));
    backbuffer.drawLine(0, CENTRE, ScreenLayout::Radar - 1, CENTRE, Theme::Primary(96));

    // cardinal direction labels: enlarged and in QEX yellow. N at top matches the north-up
    // projection in ProjectCoordinateToScreen
    constexpr int LABEL_PADDING = 2;
    backbuffer.setTextSize(1.5f);
    backbuffer.setTextColor(lgfx::color888(255, 255, 0)); // QEX yellow
    const int cardinalLineHeight = backbuffer.fontHeight();
    backbuffer.drawCentreString(T(Str::CardinalNorth), CENTRE, LABEL_PADDING);
    backbuffer.drawCentreString(T(Str::CardinalSouth), CENTRE, ScreenLayout::Radar - LABEL_PADDING - cardinalLineHeight);
    backbuffer.drawString(T(Str::CardinalWest), LABEL_PADDING, CENTRE - cardinalLineHeight / 2);
    backbuffer.drawRightString(T(Str::CardinalEast), ScreenLayout::Radar - LABEL_PADDING, CENTRE - cardinalLineHeight / 2);

    // the source labels used to sit here, in the sprite's bottom corners. They now live one line
    // lower, on the strip below the radar - see DrawSourceLabels().
}

// Flight-data API on the right, weather API on the left, on the strip immediately below the radar.
// They can't be drawn into the radar sprite any more: at the sprite's bottom edge there was no room
// left to move down into, so they are chrome now and go straight to the tft.
void AircraftManager::DrawSourceLabels()
{
    constexpr int LABEL_PADDING = 2;

    xSemaphoreTake(stateMutex, portMAX_DELAY);
    const String source = activeSource;
    xSemaphoreGive(stateMutex);

    lastDrawnSource = source;
    const bool isFallback = (source != dataSource);

    const char* sourceLabel = source == "adsblol" ? "adsb.lol"
                            : source == "airplaneslive" ? "airplanes.live"
                            : "OpenSky";

    tft.setTextSize(1);
    const char* weatherLabel = weatherSource == "open-meteo" ? "Open-Meteo" : "OpenWeather";

    if (ScreenLayout::IsLandscape(tft)) {
        using namespace ScreenLayout::Land;
        // Landscape stacks the two labels on their own rows in the chrome column, so each can clear
        // its whole row without touching the other (or the emergency squawk, which has its own row).
        tft.fillRect(COL_X, SOURCE_ADSB_Y, COL_W, 8, lgfx::color888(0, 0, 0));
        tft.setTextColor(isFallback ? lgfx::color888(255, 255, 0) : Theme::Primary(100));
        tft.drawCentreString(sourceLabel, COL_CX, SOURCE_ADSB_Y);

        tft.fillRect(COL_X, SOURCE_WX_Y, COL_W, 8, lgfx::color888(0, 0, 0));
        tft.setTextColor(Theme::Primary(100));
        tft.drawCentreString(weatherLabel, COL_CX, SOURCE_WX_Y);
        return;
    }

    // Cleared before redrawing, because a failover swaps a long name for a short one and back
    // ("airplanes.live" is 84px, "adsb.lol" only 48px) and the leftovers would otherwise stay on
    // screen. Starts right of centre, NOT at it: the emergency squawk sits centred on this very
    // row, and clearing from the middle would chop it in half. 152 on the 2.8", as before.
    const int labelClearX = tft.width() / 2 + 32;
    const int rowY = SourceRowY(tft);
    tft.fillRect(labelClearX, rowY, tft.width() - labelClearX, 8, lgfx::color888(0, 0, 0));

    // The label always names what is actually being polled. A failover is drawn in yellow instead of
    // the usual dim green - that colour is the only thing telling the user this isn't the source
    // they picked, since "airplanes.live" already fills the row right up to the clear region.
    tft.setTextColor(isFallback ? lgfx::color888(255, 255, 0) : Theme::Primary(100));
    tft.drawRightString(sourceLabel, tft.width() - LABEL_PADDING, rowY);

    tft.setTextColor(Theme::Primary(100));
    tft.drawString(weatherLabel, LABEL_PADDING, rowY);
}

// breadcrumb trail: older samples fade dimmer, newest segment (to the live position) brightest
void AircraftManager::DrawAircraftTrail(LGFX_Sprite& backbuffer, const TrackedAircraft& tracked, float curLat, float curLon) const
{
    const size_t n = tracked.trail.size();
    if (n == 0) return;

    for (size_t i = 1; i < n; i++) {
        const auto& from = tracked.trail[i - 1];
        const auto& to = tracked.trail[i];
        auto [x0, y0] = ProjectCoordinateToScreen(from.lat, from.lon);
        auto [x1, y1] = ProjectCoordinateToScreen(to.lat, to.lon);

        const uint8_t brightness = static_cast<uint8_t>(40 + (160 * i) / n);
        backbuffer.drawLine(x0, y0, x1, y1, Theme::Primary(brightness));
    }

    // final segment: last sample to the current (live, interpolated) position
    const auto& last = tracked.trail.back();
    auto [x0, y0] = ProjectCoordinateToScreen(last.lat, last.lon);
    auto [x1, y1] = ProjectCoordinateToScreen(curLat, curLon);
    backbuffer.drawLine(x0, y0, x1, y1, Theme::Primary(220));
}

std::pair<int, int> AircraftManager::ProjectCoordinateToScreen(float predLat, float predLon) const
{
    return ::ProjectCoordinateToScreen(predLat, predLon, lat, lon, rad, ScreenLayout::Radar);
}

const Aircraft* AircraftManager::FindAircraftAtPoint(int localX, int localY) const
{
    constexpr int HIT_RADIUS = 10; // a bit larger than PLANE_ICON_SIZE/2, forgiving for a fingertip
    constexpr int HIT_RADIUS_SQ = HIT_RADIUS * HIT_RADIUS;

    for (auto& [icao, tracked] : trackedAircraft) {
        if (tracked.state.onGround) continue;

        auto [predLat, predLon] = tracked.GetDisplayPosition();
        auto [x, y] = ProjectCoordinateToScreen(predLat, predLon);

        const int dx = x - localX;
        const int dy = y - localY;
        if (dx * dx + dy * dy <= HIT_RADIUS_SQ)
            return &tracked.state;
    }

    return nullptr;
}

void AircraftManager::DrawAircraftDetailScreen(const Aircraft& aircraft, const AircraftRoute& route) const
{
    tft.fillScreen(lgfx::color888(0, 0, 0));
    tft.setTextColor(Theme::Primary(255));
    tft.setTextSize(2);
    tft.drawCentreString(T(Str::AircraftInfo), tft.width() / 2, 8);

    tft.setTextSize(1);
    tft.setTextColor(Theme::Primary(200));

    const int lineHeight = tft.fontHeight() + 4;
    int y = 36;
    auto drawField = [&](const String& label, const String& value) {
        tft.drawString(label + ": " + value, 10, y);
        y += lineHeight;
        };

    // ICAO24 and Squawk stay put: they're aviation terms, identical in all three languages
    drawField("ICAO24", aircraft.icao24);
    drawField(T(Str::Callsign), aircraft.callsign);
    drawField(T(Str::Country), aircraft.originCountry);

    // "..." while the fetch task is still asking hexdb; "-" once we know there simply is no route
    // on file for this callsign (private and military flights usually have none)
    const String origin = route.resolved ? (route.origin.isEmpty() ? "-" : route.origin) : "...";
    const String destination = route.resolved ? (route.destination.isEmpty() ? "-" : route.destination) : "...";
    drawField(T(Str::Origin), origin);
    drawField(T(Str::Destination), destination);

    drawField("Longitude", String(aircraft.longitude, 6));
    drawField("Latitude", String(aircraft.latitude, 6));
    drawField(T(Str::BaroAlt), Units::Altitude(aircraft.baroAltitude, " "));
    drawField(T(Str::Velocity), Units::Speed(aircraft.velocity, " "));
    drawField(T(Str::Track), String(aircraft.trueTrack) + " deg");
    drawField(T(Str::VertRate), Units::VerticalRate(aircraft.verticalRate, " "));
    drawField("Squawk", aircraft.squawk);
    drawField(T(Str::Category), aircraft.category);

    tft.setTextSize(2);
    tft.setTextColor(Theme::Primary(255));
    tft.drawCentreString(T(Str::Back), tft.width() / 2, BackButtonY());
}

void AircraftManager::DrawAircraftLostScreen(const String& icao24) const
{
    tft.fillScreen(lgfx::color888(0, 0, 0));
    tft.setTextColor(Theme::Primary(255));
    tft.setTextSize(2);
    tft.drawCentreString(T(Str::AircraftInfo), tft.width() / 2, 8);

    tft.setTextSize(1);
    tft.setTextColor(lgfx::color888(255, 140, 0));
    tft.drawCentreString(String(T(Str::SignalLostFor)) + icao24, tft.width() / 2, tft.height() / 2 - 4);

    tft.setTextSize(2);
    tft.setTextColor(Theme::Primary(255));
    tft.drawCentreString(T(Str::Back), tft.width() / 2, BackButtonY());
}

// live detail view: called every frame while the overlay is open; only actually redraws
// (and never flickers) when the tracked aircraft's own telemetry has changed
void AircraftManager::ShowAircraftDetail(const String& icao24)
{
    auto it = trackedAircraft.find(icao24);

    // The route is looked up off-thread, so it may not have arrived yet. Take whatever the fetch
    // task has cached; if this callsign has never been asked about, leave the request for it to
    // pick up. Either way this returns immediately - the render loop never waits on the network.
    AircraftRoute route;
    if (it != trackedAircraft.end()) {
        const String& callsign = it->second.state.callsign;
        if (callsign.isEmpty()) {
            route.resolved = true; // nothing to look a route up by, so stop at "no route" rather than spinning on "..."
        } else {
            xSemaphoreTake(stateMutex, portMAX_DELAY);
            const auto cached = routeCache.find(callsign);
            if (cached != routeCache.end())
                route = cached->second;
            else
                pendingRouteCallsign = callsign; // the fetch task picks this up within ~250ms
            xSemaphoreGive(stateMutex);
        }
    }

    String content;
    if (it != trackedAircraft.end()) {
        const Aircraft& a = it->second.state;
        content = a.icao24 + "|" + a.callsign + "|" + a.originCountry + "|"
                + String(a.longitude, 6) + "|" + String(a.latitude, 6) + "|"
                + String(a.baroAltitude) + "|" + String(a.velocity) + "|"
                + String(a.trueTrack) + "|" + String(a.verticalRate) + "|"
                + a.squawk + "|" + a.category + "|"
                + route.origin + "|" + route.destination + "|" + String(route.resolved); // so the screen repaints itself the moment the route lands
    } else {
        content = "LOST:" + icao24;
    }

    if (content == lastDrawnDetailContent) return;
    lastDrawnDetailContent = content;

    if (it != trackedAircraft.end())
        DrawAircraftDetailScreen(it->second.state, route);
    else
        DrawAircraftLostScreen(icao24);
}

bool AircraftManager::IsBackButtonPressed(int screenY) const
{
    return screenY >= BackButtonY() && screenY <= BackButtonY() + DETAIL_BACK_BUTTON_HEIGHT;
}

void AircraftManager::DrawAircraftInfo(LGFX_Sprite& backbuffer, int x, int y, const TrackedAircraft& tracked) const
{
    const int lineHeight = tft.fontHeight() + 1;

    backbuffer.setTextSize(1);
    backbuffer.setTextColor(AircraftColor(tracked));
    backbuffer.drawString(tracked.state.callsign, x + 5, y + 5);
    backbuffer.drawString(Units::Speed(tracked.state.velocity), x + 5, y + 5 + lineHeight);
    backbuffer.drawString(Units::Altitude(tracked.state.baroAltitude), x + 5, y + 5 + lineHeight * 2);

    if (IsEmergencySquawk(tracked.state.squawk))
        backbuffer.drawString(tracked.state.squawk, x + 5, y + 5 + lineHeight * 3);
}

void AircraftManager::DrawAircraftIcon(LGFX_Sprite& backbuffer, int x, int y, const TrackedAircraft& tracked) const
{
    // normalise heading into [0, 360)
    float heading = fmodf(tracked.state.trueTrack, 360.0f);
    if (heading < 0) heading += 360.0f;

    const uint32_t color = AircraftColor(tracked);

    // military aircraft get a distinct red marker: a filled circle for rotorcraft,
    // otherwise a heading-oriented triangle. Both are drawn as filled primitives
    // (not bitmaps) so the triangle can point in the exact direction of travel.
    if (IsMilitary(tracked)) {
        const uint32_t militaryColor = lgfx::color888(255, 0, 0);

        if (IsHelicopter(tracked)) {
            backbuffer.fillCircle(x, y, 5, militaryColor);
            return;
        }

        const float rad = radians(heading);
        const float ax = sinf(rad),  ay = -cosf(rad); // "ahead" unit vector (north = up)
        const float rx = cosf(rad),  ry = sinf(rad);  // "right" unit vector (90 deg clockwise)

        constexpr float FRONT = 6.0f;  // nose distance from centre
        constexpr float BACK = 4.0f;   // tail distance from centre
        constexpr float HALF_W = 4.0f; // half the tail width

        const int noseX  = x + (int)lroundf(ax * FRONT);
        const int noseY  = y + (int)lroundf(ay * FRONT);
        const int leftX  = x + (int)lroundf(-ax * BACK - rx * HALF_W);
        const int leftY  = y + (int)lroundf(-ay * BACK - ry * HALF_W);
        const int rightX = x + (int)lroundf(-ax * BACK + rx * HALF_W);
        const int rightY = y + (int)lroundf(-ay * BACK + ry * HALF_W);

        backbuffer.fillTriangle(noseX, noseY, leftX, leftY, rightX, rightY, militaryColor);
        return;
    }

    // helicopters use a single non-directional rotor glyph, so heading is irrelevant;
    // fixed-wing icons bucket into one of 4 cardinal directions (90 degree quadrants,
    // centred on N/E/S/W)
    const uint16_t* icon;
    if (IsHelicopter(tracked))
        icon = helicopter;
    else if (heading >= 315.0f || heading < 45.0f)
        icon = planeUp;
    else if (heading < 135.0f)
        icon = planeRight;
    else if (heading < 225.0f)
        icon = planeDown;
    else
        icon = planeLeft;

    constexpr int HALF = PLANE_ICON_SIZE / 2;

    // icon bitmaps only encode shape (on/off per pixel), so recolour on the fly
    // instead of pushing their baked-in fixed green
    for (int row = 0; row < PLANE_ICON_SIZE; row++) {
        for (int col = 0; col < PLANE_ICON_SIZE; col++) {
            if (pgm_read_word(&icon[row * PLANE_ICON_SIZE + col]) == PLANE_ICON_TRANSPARENT) continue;
            backbuffer.drawPixel(x - HALF + col, y - HALF + row, color);
        }
    }
}