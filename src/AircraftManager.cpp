#include "AircraftManager.h"
#include "DrawHelpers.h"
#include "NetworkLock.h"

constexpr int SCREEN_SIZE = 240;
constexpr int SCREEN_SIZE_DIV_2 = (SCREEN_SIZE / 2);

#include <ArduinoJson.h>

void AircraftManager::Initialise()
{
    // get centre point + radius
    lat = configServer.GetStoredString("latitude").toDouble();
    lon = configServer.GetStoredString("longitude").toDouble();
    rad = configServer.GetStoredString("radius").toDouble();

    // configuration
    const String renderText = configServer.GetStoredString("infotext");
    const String renderTris = configServer.GetStoredString("triangle");
    if (!renderText.isEmpty()) displayInfoText = renderText == "true" ? true : false;
    if (!renderTris.isEmpty()) displayTriangles = renderTris == "true" ? true : false;

    const String source = configServer.GetStoredString("data-source");
    if (!source.isEmpty()) dataSource = source;

    const String wSource = configServer.GetStoredString("weather-source");
    if (!wSource.isEmpty()) weatherSource = wSource;

    if (dataSource != "adsblol") {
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
        fetchInterval = 10000; // adsb.lol documents no rate limit; 10s is a reasonable, responsive default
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

bool AircraftManager::FetchFromAdsbLol(double snapLat, double snapLon, double snapRad, std::vector<Aircraft>& outAircraft)
{
    constexpr float NM_PER_DEGREE_LAT = 60.0f; // 1 degree latitude ~= 60 nautical miles
    constexpr float MAX_RADIUS_NM = 250.0f;    // API-documented cap
    const float radiusNm = min((float)(snapRad * NM_PER_DEGREE_LAT), MAX_RADIUS_NM);

    const String url = "https://api.adsb.lol/v2/lat/" + String(snapLat, 6)
                      + "/lon/" + String(snapLon, 6)
                      + "/dist/" + String(radiusNm, 1);

    JsonDocument doc;
    HttpResult result = http.Get(url, doc);

    if (!result.success) {
        Serial.print("[WARN] adsb.lol API request failed: ");
        Serial.println(result.errorMessage);
        return false;
    }

    for (JsonVariant item : doc["ac"].as<JsonArray>())
        outAircraft.push_back(ParseAdsbLolAircraft(item));

    return true;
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

void AircraftManager::FetchTaskLoop()
{
    for (;;) {
        double snapLat, snapLon, snapRad;
        xSemaphoreTake(stateMutex, portMAX_DELAY);
        snapLat = lat;
        snapLon = lon;
        snapRad = rad;
        xSemaphoreGive(stateMutex);

        std::vector<Aircraft> aircraft;
        bool success;
        {
            // covers the HTTP round-trip AND the JSON parse inside Fetch* - both are heap-heavy,
            // so this must not overlap WeatherManager's/CityMapManager's fetches on the main thread
            const NetworkLock lock;
            success = (dataSource == "adsblol")
                ? FetchFromAdsbLol(snapLat, snapLon, snapRad, aircraft)
                : FetchFromOpenSky(snapLat, snapLon, snapRad, aircraft);
        }

        if (success) {
            xSemaphoreTake(stateMutex, portMAX_DELAY);
            pendingAircraft = std::move(aircraft);
            pendingReady = true;
            xSemaphoreGive(stateMutex);
        }

        vTaskDelay(pdMS_TO_TICKS(fetchInterval));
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
    xSemaphoreGive(stateMutex);

    if (!hasNewData) return;

    const unsigned long now = millis();

    for (auto& ac : aircraft) {
        auto it = trackedAircraft.find(ac.icao24);
        if (it == trackedAircraft.end()) {
            trackedAircraft.emplace(ac.icao24, TrackedAircraft{ ac, now });
            if (IsEmergencySquawk(ac.squawk))
                led.StartBlink(StatusLed::Color::Red, 3);
            else
                led.StartBlink(StatusLed::Color::Green, 2);
        } else {
            // blink red on the transition into an emergency squawk, not just on first appearance
            if (!IsEmergencySquawk(it->second.state.squawk) && IsEmergencySquawk(ac.squawk))
                led.StartBlink(StatusLed::Color::Red, 3);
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

    constexpr int BANNER_Y = 274; // matches yOffset(34) + SCREEN_SIZE(240) in main.cpp
    constexpr int BANNER_HEIGHT = 10;

    tft.fillRect(0, BANNER_Y, tft.width(), BANNER_HEIGHT, lgfx::color888(0, 0, 0));
    if (!activeSquawk.isEmpty()) {
        tft.setTextSize(1);
        tft.setTextColor(lgfx::color888(255, 0, 0));
        tft.drawCentreString(activeSquawk, tft.width() / 2, BANNER_Y);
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
    // rotorcraft category code: OpenSky numbers it "8", adsb.lol uses the ADS-B code "A7"
    const String& c = tracked.state.category;
    return c == "8" || c == "A7";
}

bool AircraftManager::IsMilitary(const TrackedAircraft& tracked) const
{
    // only adsb.lol populates this (dbFlags bit 0); always false on OpenSky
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
    constexpr int CENTRE = SCREEN_SIZE_DIV_2 - 1;
    constexpr int OUTER = SCREEN_SIZE_DIV_2 - 1;
    constexpr int RING_THICKNESS = 1; // px, increase for thicker range rings

    auto drawRing = [&](int radius, uint32_t color) {
        const int inner = std::max(0, radius - RING_THICKNESS);
        backbuffer.fillArc(CENTRE, CENTRE, inner, radius, 0, 360, color);
    };

    const int outerRadius = OUTER;
    const int midRadius = (OUTER / 3) * 2;
    const int innerRadius = OUTER / 3;

    drawRing(outerRadius, lgfx::color888(0, 200, 0));
    drawRing(midRadius, lgfx::color888(0, 64, 0));
    drawRing(innerRadius, lgfx::color888(0, 32, 0));

    // ring distance legends (km): each ring's pixel radius is a fraction of OUTER,
    // which represents the configured `rad` (degrees) - convert using ~111.32km/deg latitude.
    // Recomputed every frame, so they track AdjustZoom() live.
    constexpr float KM_PER_DEGREE = 111.32f;
    backbuffer.setTextSize(1);
    backbuffer.setTextColor(lgfx::color888(255, 255, 0)); // QEX yellow
    const int kmLabelX = CENTRE + 8; // just right of the vertical crosshair, clear of the N/S letters
    backbuffer.drawString(String((outerRadius / (float)OUTER) * rad * KM_PER_DEGREE, 1) + "km", kmLabelX, CENTRE - outerRadius);
    backbuffer.drawString(String((midRadius / (float)OUTER) * rad * KM_PER_DEGREE, 1) + "km", kmLabelX, CENTRE - midRadius);
    backbuffer.drawString(String((innerRadius / (float)OUTER) * rad * KM_PER_DEGREE, 1) + "km", kmLabelX, CENTRE - innerRadius);

    // N-S and O-L crosshair through the centre
    backbuffer.drawLine(CENTRE, 0, CENTRE, SCREEN_SIZE - 1, lgfx::color888(0, 96, 0));
    backbuffer.drawLine(0, CENTRE, SCREEN_SIZE - 1, CENTRE, lgfx::color888(0, 96, 0));

    // cardinal direction labels: enlarged and in QEX yellow. N at top matches the north-up
    // projection in ProjectCoordinateToScreen
    constexpr int LABEL_PADDING = 2;
    backbuffer.setTextSize(1.5f);
    backbuffer.setTextColor(lgfx::color888(255, 255, 0)); // QEX yellow
    const int cardinalLineHeight = backbuffer.fontHeight();
    backbuffer.drawCentreString("N", CENTRE, LABEL_PADDING);
    backbuffer.drawCentreString("S", CENTRE, SCREEN_SIZE - LABEL_PADDING - cardinalLineHeight);
    backbuffer.drawString("O", LABEL_PADDING, CENTRE - cardinalLineHeight / 2);
    backbuffer.drawRightString("L", SCREEN_SIZE - LABEL_PADDING, CENTRE - cardinalLineHeight / 2);

    // source labels, bottom corners (empty space outside the outer ring): flight-data API on the
    // right, weather API on the left at the same baseline, so the user can see both at a glance.
    // Back to the small font - the cardinal block above left it at size 2.
    backbuffer.setTextSize(1);
    backbuffer.setTextColor(lgfx::color888(0, 100, 0));
    const int sourceLabelY = SCREEN_SIZE - LABEL_PADDING - backbuffer.fontHeight();
    backbuffer.drawRightString(dataSource == "adsblol" ? "adsb.lol" : "OpenSky", SCREEN_SIZE - LABEL_PADDING, sourceLabelY);
    backbuffer.drawString(weatherSource == "open-meteo" ? "Open-Meteo" : "OpenWeather", LABEL_PADDING, sourceLabelY);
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
        backbuffer.drawLine(x0, y0, x1, y1, lgfx::color888(0, brightness, 0));
    }

    // final segment: last sample to the current (live, interpolated) position
    const auto& last = tracked.trail.back();
    auto [x0, y0] = ProjectCoordinateToScreen(last.lat, last.lon);
    auto [x1, y1] = ProjectCoordinateToScreen(curLat, curLon);
    backbuffer.drawLine(x0, y0, x1, y1, lgfx::color888(0, 220, 0));
}

std::pair<int, int> AircraftManager::ProjectCoordinateToScreen(float predLat, float predLon) const
{
    return ::ProjectCoordinateToScreen(predLat, predLon, lat, lon, rad, SCREEN_SIZE);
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

void AircraftManager::DrawAircraftDetailScreen(const Aircraft& aircraft) const
{
    tft.fillScreen(lgfx::color888(0, 0, 0));
    tft.setTextColor(lgfx::color888(0, 255, 0));
    tft.setTextSize(2);
    tft.drawCentreString("Aircraft Info", tft.width() / 2, 8);

    tft.setTextSize(1);
    tft.setTextColor(lgfx::color888(0, 200, 0));

    const int lineHeight = tft.fontHeight() + 4;
    int y = 36;
    auto drawField = [&](const String& label, const String& value) {
        tft.drawString(label + ": " + value, 10, y);
        y += lineHeight;
        };

    drawField("ICAO24", aircraft.icao24);
    drawField("Callsign", aircraft.callsign);
    drawField("Country", aircraft.originCountry);
    drawField("Longitude", String(aircraft.longitude, 6));
    drawField("Latitude", String(aircraft.latitude, 6));
    drawField("Baro Alt", String(aircraft.baroAltitude) + " m");
    drawField("Velocity", String(aircraft.velocity * 3.6f) + " km/h");
    drawField("Track", String(aircraft.trueTrack) + " deg");
    drawField("Vert Rate", String(aircraft.verticalRate) + " m/s");
    drawField("Squawk", aircraft.squawk);
    drawField("Category", aircraft.category);

    tft.setTextSize(2);
    tft.setTextColor(lgfx::color888(0, 255, 0));
    tft.drawCentreString("< Voltar", tft.width() / 2, DETAIL_BACK_BUTTON_Y);
}

void AircraftManager::DrawAircraftLostScreen(const String& icao24) const
{
    tft.fillScreen(lgfx::color888(0, 0, 0));
    tft.setTextColor(lgfx::color888(0, 255, 0));
    tft.setTextSize(2);
    tft.drawCentreString("Aircraft Info", tft.width() / 2, 8);

    tft.setTextSize(1);
    tft.setTextColor(lgfx::color888(255, 140, 0));
    tft.drawCentreString("Sinal perdido para " + icao24, tft.width() / 2, tft.height() / 2 - 4);

    tft.setTextSize(2);
    tft.setTextColor(lgfx::color888(0, 255, 0));
    tft.drawCentreString("< Voltar", tft.width() / 2, DETAIL_BACK_BUTTON_Y);
}

// live detail view: called every frame while the overlay is open; only actually redraws
// (and never flickers) when the tracked aircraft's own telemetry has changed
void AircraftManager::ShowAircraftDetail(const String& icao24)
{
    auto it = trackedAircraft.find(icao24);

    String content;
    if (it != trackedAircraft.end()) {
        const Aircraft& a = it->second.state;
        content = a.icao24 + "|" + a.callsign + "|" + a.originCountry + "|"
                + String(a.longitude, 6) + "|" + String(a.latitude, 6) + "|"
                + String(a.baroAltitude) + "|" + String(a.velocity) + "|"
                + String(a.trueTrack) + "|" + String(a.verticalRate) + "|"
                + a.squawk + "|" + a.category;
    } else {
        content = "LOST:" + icao24;
    }

    if (content == lastDrawnDetailContent) return;
    lastDrawnDetailContent = content;

    if (it != trackedAircraft.end())
        DrawAircraftDetailScreen(it->second.state);
    else
        DrawAircraftLostScreen(icao24);
}

bool AircraftManager::IsBackButtonPressed(int screenY) const
{
    return screenY >= DETAIL_BACK_BUTTON_Y && screenY <= DETAIL_BACK_BUTTON_Y + DETAIL_BACK_BUTTON_HEIGHT;
}

void AircraftManager::DrawAircraftInfo(LGFX_Sprite& backbuffer, int x, int y, const TrackedAircraft& tracked) const
{
    const int lineHeight = tft.fontHeight() + 1;

    backbuffer.setTextSize(1);
    backbuffer.setTextColor(AircraftColor(tracked));
    backbuffer.drawString(tracked.state.callsign, x + 5, y + 5);
    backbuffer.drawString(String(tracked.state.velocity * 3.6f) + "km/h", x + 5, y + 5 + lineHeight);
    backbuffer.drawString(String(tracked.state.baroAltitude) + "m", x + 5, y + 5 + lineHeight * 2);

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