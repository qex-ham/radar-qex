#include <Arduino.h>
#include <ArduinoJson.h>
#include <WiFiManager.h>

#include "LGFX.h"
#include "WiFiManagerHelpers.h"
#include "SdCardManager.h"
#include "ConfigurationWebServer.h"
#include "HttpRequestManager.h"
#include "OpenSkyAuthTokenHandler.h"
#include "AircraftManager.h"
#include "CityMapManager.h"
#include "WeatherManager.h"
#include "TimeManager.h"
#include "StatusLed.h"
#include "TouchCalibration.h"
#include "UpdateChecker.h"
#include "Version.h"
#include "DrawHelpers.h"
#include "models/Aircraft.h"
#include "models/TrackedAircraft.h"
#include "Theme.h"

constexpr int SCREEN_SIZE = 240;
constexpr int SCREEN_SIZE_DIV_2 = (SCREEN_SIZE / 2);
constexpr int TITLE_TEXT_SIZE = 1;  // "Flight Tracker" header (decoupled from the others so it can shrink independently)
constexpr int FOOTER_TEXT_SIZE = 1;
constexpr float QEX_TEXT_SIZE = 1.5f; // 12px glyphs (8px base font); size 2 was tall enough to push the frame into the footer
// QEX is framed so it reads as a tappable button. The frame hugs the glyphs, so it fits in the gap
// the bottom row leaves free between the weather corner (x < 90) and the clock corner (x > 150) -
// see WeatherManager/TimeManager's CORNER_REGION_WIDTH - and clears the footer text below it.
constexpr int QEX_BTN_W = 52;
constexpr int QEX_BTN_PAD_Y = 2; // above and below the glyphs; also sets the frame height
constexpr int WIFI_BUTTON_MARGIN = 2;
constexpr int WIFI_BUTTON_SIZE = 24;
constexpr int ZOOM_BUTTON_SIZE = 14;
constexpr int ZOOM_BUTTON_MARGIN = 2;
constexpr float ZOOM_IN_FACTOR = 0.8f;
constexpr float ZOOM_OUT_FACTOR = 1.25f;

// WiFi-reset confirmation dialog: a modal box centred horizontally, with Cancel + OK buttons
constexpr int DIALOG_W = 200;
constexpr int DIALOG_H = 100;
constexpr int DIALOG_X = (SCREEN_SIZE - DIALOG_W) / 2;
constexpr int DIALOG_Y = 90;
constexpr int DIALOG_BTN_W = 80;
constexpr int DIALOG_BTN_H = 28;
constexpr int DIALOG_BTN_Y = DIALOG_Y + DIALOG_H - DIALOG_BTN_H - 10;
constexpr int DIALOG_CANCEL_X = DIALOG_X + 10;
constexpr int DIALOG_OK_X = DIALOG_X + DIALOG_W - DIALOG_BTN_W - 10;

// Data-source settings modal, opened by tapping the QEX label. Lets the user switch the ADS-B and
// weather APIs on-device (no browser needed), saved through the same path as the web config.
constexpr int QEX_HIT_X = 80;   // QEX is drawn centred at (120, height-32); this is a generous box around it
constexpr int QEX_HIT_W = 80;
constexpr int QEX_HIT_Y = 282;
constexpr int QEX_HIT_H = 24;   // covers the QEX glyphs without reaching the footer/clock row below

constexpr int DS_X = 20;
constexpr int DS_Y = 62;
constexpr int DS_W = 200;
constexpr int DS_H = 180;
constexpr int DS_OPT_W = 85;
constexpr int DS_OPT_H = 26;
constexpr int DS_OPT_LEFT_X = DS_X + 10;
constexpr int DS_OPT_RIGHT_X = DS_X + DS_W - DS_OPT_W - 10;
constexpr int DS_ADSB_ROW_Y = DS_Y + 38;

// the ADS-B row carries three sources, so it gets its own narrower chips: three of them plus two
// gaps exactly fill the same 180px the two-up rows use (10px inset on each side of the box).
constexpr int DS_SRC_W = 56;
constexpr int DS_SRC_GAP = 6;
constexpr int DS_SRC_1_X = DS_X + 10;
constexpr int DS_SRC_2_X = DS_SRC_1_X + DS_SRC_W + DS_SRC_GAP;
constexpr int DS_SRC_3_X = DS_SRC_2_X + DS_SRC_W + DS_SRC_GAP;

constexpr int DS_WX_ROW_Y = DS_Y + 88;
constexpr int DS_BTN_W = DS_OPT_W;
constexpr int DS_BTN_H = 28;
constexpr int DS_BTN_Y = DS_Y + 128;

static bool InRect(int px, int py, int x, int y, int w, int h)
{
  return px >= x && px <= x + w && py >= y && py <= y + h;
}

LGFX tft;
LGFX_Sprite backbuffer(&tft);

WiFiManager wm;
SdCardManager sdCardManager;
ConfigurationWebServer configServer(wm, sdCardManager);
HttpRequestManager http;

// AircraftManager fetches on its own background task/core (see AircraftManager::FetchTaskLoop) so
// the radar sweep never blocks on the network. HTTPClient isn't thread-safe, so it and its
// auth handler get a dedicated HttpRequestManager instance instead of sharing `http` above,
// which stays main-thread-only (WeatherManager, CityMapManager, ConfigurationWebServer).
HttpRequestManager aircraftHttp;
OpenSkyAuthTokenHandler authHandler(aircraftHttp);

StatusLed statusLed;
AircraftManager aircraftManager(configServer, authHandler, aircraftHttp, tft, statusLed);
CityMapManager cityMapManager(configServer, http, sdCardManager, aircraftManager);
WeatherManager weatherManager(configServer, http, tft);
TimeManager timeManager(configServer, tft);
UpdateChecker updateChecker(http, tft); // main-thread HTTP: it only ever runs during setup()

enum class ScreenState { Main, AircraftDetail, ConfirmWifiReset, DataSourceSettings };
ScreenState currentScreen = ScreenState::Main;
String selectedIcao24;

// live (unsaved) selections while the QEX data-source modal is open
String pendingDataSource;
String pendingWeatherSource;

// set by WiFiManager's save-config callback when the setup portal stores new credentials, so
// setup() can restart afterwards (see the note where autoConnect() is called)
bool wifiPortalSavedConfig = false;

// static chrome: title/QEX/footer/wifi button. Drawn once at boot, and again whenever
// the aircraft detail overlay (which takes over the whole tft) is dismissed.
void DrawMainChrome()
{
  tft.fillScreen(lgfx::color888(0, 0, 0));

  // title flush to the top, with the IP and then the city name stacked below it, all centred at
  // the same (title) font size
  tft.setTextSize(TITLE_TEXT_SIZE);
  const int titleLineHeight = tft.fontHeight() + 2;
  int infoY = 2; // flush to the top edge
  tft.setTextColor(Theme::Primary(255));
  tft.drawCentreString("Flight Tracker", tft.width() / 2, infoY);
  infoY += titleLineHeight;
  tft.setTextColor(Theme::Primary(160));
  tft.drawCentreString(WiFi.localIP().toString(), tft.width() / 2, infoY);
  infoY += titleLineHeight;
  tft.drawCentreString(cityMapManager.GetCityName(), tft.width() / 2, infoY);

  // Version markers, both on the title line and both at the title font size. The one on the left is
  // the version actually running, tucked in beside the WiFi button (which ends at x=26); the one on
  // the right is the "there's a newer firmware" badge, and it outlives the one-off boot notice so
  // the reminder stays visible until the user updates. They fit because the title block's lines are
  // centred and short: "Flight Tracker" spans roughly x=78..162, the WiFi button ends at x=26 and
  // the zoom buttons start at x=224. Static chrome - drawn once, so neither costs anything per frame.
  tft.setTextColor(Theme::Primary(160));
  tft.drawString("v" + String(FIRMWARE_VERSION), WIFI_BUTTON_MARGIN + WIFI_BUTTON_SIZE + 4, 2);

  if (updateChecker.HasUpdate()) {
    tft.setTextColor(lgfx::color888(255, 255, 0));
    tft.drawRightString("! v" + updateChecker.LatestVersion(), 220, 2);
  }

  // ADS-B and weather source names. They used to live inside the radar sprite, flush against its
  // bottom edge; now they sit one line lower, on the strip below it, which means they are chrome
  // and have to be drawn here. DrawEmergencyBanner() shares that strip and clears only its middle
  // so it can't wipe them - see the note there.
  aircraftManager.DrawSourceLabels();

  // QEX, framed as a button: opens the data-source modal (see the QEX_HIT_* touch box, which is
  // deliberately larger than the frame so the tap target stays forgiving)
  tft.setTextSize(QEX_TEXT_SIZE);
  const int qexTextY = tft.height() - 32; // above the TimeManager clock row (10px) and the footer row (14px); leaves room above for the emergency squawk banner
  const int qexBtnH = tft.fontHeight() + 2 * QEX_BTN_PAD_Y;
  tft.drawRect(tft.width() / 2 - QEX_BTN_W / 2, qexTextY - QEX_BTN_PAD_Y, QEX_BTN_W, qexBtnH, lgfx::color888(160, 160, 0)); // dimmer than the glyphs, so the label still leads
  tft.setTextColor(lgfx::color888(255, 255, 0));
  tft.drawCentreString("QEX", tft.width() / 2, qexTextY);
  tft.setTextColor(Theme::Primary(120));
  tft.setTextSize(FOOTER_TEXT_SIZE);
  tft.drawCentreString(configServer.GetStoredString("footer"), tft.width() / 2, tft.height() - 14);

  // touch button, top-left: tap to reset WiFi credentials and restart into the setup hotspot
  tft.drawRect(WIFI_BUTTON_MARGIN, WIFI_BUTTON_MARGIN, WIFI_BUTTON_SIZE, WIFI_BUTTON_SIZE, Theme::Primary(200));

  // wifi icon: dot + two upward-opening concentric arcs (radiating signal), 270 deg = up
  const int iconCx = WIFI_BUTTON_MARGIN + WIFI_BUTTON_SIZE / 2;
  const int iconCy = WIFI_BUTTON_MARGIN + WIFI_BUTTON_SIZE - 7;
  tft.fillCircle(iconCx, iconCy, 1, Theme::Primary(200));
  tft.fillArc(iconCx, iconCy, 4, 5, 225, 315, Theme::Primary(200));
  tft.fillArc(iconCx, iconCy, 8, 9, 225, 315, Theme::Primary(200));

  // zoom buttons, top-right: tap to zoom in/out live (session-only, not persisted)
  const int zoomBtnX = tft.width() - ZOOM_BUTTON_MARGIN - ZOOM_BUTTON_SIZE;
  const int zoomInY = ZOOM_BUTTON_MARGIN;
  const int zoomOutY = zoomInY + ZOOM_BUTTON_SIZE + 2;
  const int zoomBtnCx = zoomBtnX + ZOOM_BUTTON_SIZE / 2;

  tft.drawRect(zoomBtnX, zoomInY, ZOOM_BUTTON_SIZE, ZOOM_BUTTON_SIZE, Theme::Primary(200));
  tft.drawRect(zoomBtnX, zoomOutY, ZOOM_BUTTON_SIZE, ZOOM_BUTTON_SIZE, Theme::Primary(200));

  const int plusCy = zoomInY + ZOOM_BUTTON_SIZE / 2;
  tft.drawLine(zoomBtnCx - 4, plusCy, zoomBtnCx + 4, plusCy, Theme::Primary(200));
  tft.drawLine(zoomBtnCx, plusCy - 4, zoomBtnCx, plusCy + 4, Theme::Primary(200));

  const int minusCy = zoomOutY + ZOOM_BUTTON_SIZE / 2;
  tft.drawLine(zoomBtnCx - 4, minusCy, zoomBtnCx + 4, minusCy, Theme::Primary(200));
}

// modal confirmation shown when the WiFi-reset button is tapped. Drawn straight to the tft on top
// of the last radar frame; the loop stops repainting the radar while it's up, so it stays put.
void DrawWifiResetDialog()
{
  tft.fillRect(DIALOG_X, DIALOG_Y, DIALOG_W, DIALOG_H, lgfx::color888(0, 0, 0));
  tft.drawRect(DIALOG_X, DIALOG_Y, DIALOG_W, DIALOG_H, Theme::Primary(200));

  const int cx = DIALOG_X + DIALOG_W / 2;
  tft.setTextSize(1);
  tft.setTextColor(Theme::Primary(255));
  tft.drawCentreString("Resetar rede WiFi?", cx, DIALOG_Y + 14);
  tft.setTextColor(Theme::Primary(160));
  tft.drawCentreString("Apaga a rede salva e", cx, DIALOG_Y + 30);
  tft.drawCentreString("reinicia o dispositivo.", cx, DIALOG_Y + 42);

  const int btnTextOffsetY = (DIALOG_BTN_H - tft.fontHeight()) / 2;

  // Cancel button (outlined)
  tft.drawRect(DIALOG_CANCEL_X, DIALOG_BTN_Y, DIALOG_BTN_W, DIALOG_BTN_H, Theme::Primary(200));
  tft.setTextColor(Theme::Primary(200));
  tft.drawCentreString("Cancelar", DIALOG_CANCEL_X + DIALOG_BTN_W / 2, DIALOG_BTN_Y + btnTextOffsetY);

  // OK button (filled, so it reads as the primary action)
  tft.fillRect(DIALOG_OK_X, DIALOG_BTN_Y, DIALOG_BTN_W, DIALOG_BTN_H, Theme::Primary(160));
  tft.setTextColor(lgfx::color888(0, 0, 0));
  tft.drawCentreString("OK", DIALOG_OK_X + DIALOG_BTN_W / 2, DIALOG_BTN_Y + btnTextOffsetY);
}

// one selectable option chip in the data-source modal: filled when selected, outlined otherwise
void DrawSourceOption(int x, int y, int w, const char* label, bool selected)
{
  const int textOffsetY = (DS_OPT_H - tft.fontHeight()) / 2;
  if (selected) {
    tft.fillRect(x, y, w, DS_OPT_H, Theme::Primary(160));
    tft.setTextColor(lgfx::color888(0, 0, 0));
  } else {
    tft.fillRect(x, y, w, DS_OPT_H, lgfx::color888(0, 0, 0));
    tft.drawRect(x, y, w, DS_OPT_H, Theme::Primary(120));
    tft.setTextColor(Theme::Primary(160));
  }
  tft.drawCentreString(label, x + w / 2, y + textOffsetY);
}

// modal opened by tapping QEX: pick the ADS-B and weather APIs on-device. Reads the current
// (unsaved) choice from pendingDataSource / pendingWeatherSource, so it can be redrawn as the user
// toggles before saving.
void DrawDataSourceDialog()
{
  tft.fillRect(DS_X, DS_Y, DS_W, DS_H, lgfx::color888(0, 0, 0));
  tft.drawRect(DS_X, DS_Y, DS_W, DS_H, Theme::Primary(200));

  const int cx = DS_X + DS_W / 2;
  tft.setTextSize(1);

  tft.setTextColor(Theme::Primary(255));
  tft.drawCentreString("Fontes de dados", cx, DS_Y + 8);

  tft.setTextColor(Theme::Primary(160));
  tft.drawString("Avioes (ADS-B):", DS_X + 10, DS_ADSB_ROW_Y - 12);
  DrawSourceOption(DS_SRC_1_X, DS_ADSB_ROW_Y, DS_SRC_W, "OpenSky", pendingDataSource == "opensky");
  DrawSourceOption(DS_SRC_2_X, DS_ADSB_ROW_Y, DS_SRC_W, "adsb.lol", pendingDataSource == "adsblol");
  // the narrow chip can't fit "airplanes.live"; the full name is on the radar's source label
  DrawSourceOption(DS_SRC_3_X, DS_ADSB_ROW_Y, DS_SRC_W, "apl.live", pendingDataSource == "airplaneslive");

  tft.setTextColor(Theme::Primary(160));
  tft.drawString("Tempo:", DS_X + 10, DS_WX_ROW_Y - 12);
  DrawSourceOption(DS_OPT_LEFT_X, DS_WX_ROW_Y, DS_OPT_W, "OpenWeather", pendingWeatherSource == "openweathermap");
  DrawSourceOption(DS_OPT_RIGHT_X, DS_WX_ROW_Y, DS_OPT_W, "Open-Meteo", pendingWeatherSource == "open-meteo");

  const int btnTextOffsetY = (DS_BTN_H - tft.fontHeight()) / 2;

  tft.drawRect(DS_OPT_LEFT_X, DS_BTN_Y, DS_BTN_W, DS_BTN_H, Theme::Primary(200));
  tft.setTextColor(Theme::Primary(200));
  tft.drawCentreString("Cancelar", DS_OPT_LEFT_X + DS_BTN_W / 2, DS_BTN_Y + btnTextOffsetY);

  tft.fillRect(DS_OPT_RIGHT_X, DS_BTN_Y, DS_BTN_W, DS_BTN_H, Theme::Primary(160));
  tft.setTextColor(lgfx::color888(0, 0, 0));
  tft.drawCentreString("Salvar", DS_OPT_RIGHT_X + DS_BTN_W / 2, DS_BTN_Y + btnTextOffsetY);
}

void setup()
{
  Serial.begin(115200);
  // delay(1000); // avoids immediate serial output being cut off - uncomment if needed

  // wires the "refresh city map" button's HTTP route to CityMapManager - must happen before
  // configServer.Initialise() registers that route
  configServer.SetCityMapManager(cityMapManager);

  // All SD card I/O must happen here, before tft.init(): the display and the SD card can only
  // use the same single free SPI peripheral (touch already owns the other one), so once the
  // display claims it the card becomes unreachable until reboot.
  sdCardManager.Initialise();
  configServer.LoadActiveStorageCache();
  cityMapManager.LoadFromSd();
  sdCardManager.End();

  // pick the chrome palette before anything reaches the screen: the touch calibration routine below
  // is the first thing drawn, and it already paints in themed colours
  Theme::Initialise(configServer.GetStoredString("theme", "green"));

  // initialise LGFX + screen
  tft.init();
  // portrait; "opposite" flips it 180 so the footer sits away from the USB connector
  tft.setRotation(configServer.GetStoredString("orientation", "usb") == "opposite" ? 2 : 0);

  // backlight brightness (stored as a 10-100 percentage; floor at 10 so the screen never goes black)
  int brightnessPct = constrain(configServer.GetStoredString("brightness", "100").toInt(), 10, 100);
  tft.setBrightness((uint8_t)((brightnessPct * 255) / 100));

  // touch calibration: apply this panel's stored values, or run the on-screen corner-tap routine
  // on first boot (no values stored yet). Holding a finger on the screen during boot forces a
  // redo - raw touch detection works even while the current calibration is off, so this escape
  // hatch is reachable even when taps are landing in the wrong place.
  int32_t bootTouchX = 0, bootTouchY = 0;
  const bool touchingAtBoot = tft.getTouch(&bootTouchX, &bootTouchY);
  TouchCalibration::LoadOrCalibrate(tft, touchingAtBoot);

  backbuffer.setColorDepth(8);
  backbuffer.createSprite(SCREEN_SIZE, SCREEN_SIZE);

  // establish WiFi connection
  tft.fillScreen(lgfx::color888(0, 0, 0));
  tft.setTextColor(Theme::Primary(255));
  tft.drawCentreString("Connecting to WiFi...", tft.width() / 2, tft.height() / 2);

  WiFiManagerHelpers::ConfigureWiFiManager(wm, tft);
  wm.setSaveConfigCallback([]() { wifiPortalSavedConfig = true; });
  wm.autoConnect(WiFiManagerHelpers::WiFiManagerName);

  // The WiFi setup portal runs its own web server on port 80. When it saves new credentials it
  // doesn't release that port before our AsyncWebServer tries to bind it later in this same boot,
  // so configServer would fail with "bind error: -8" and never start listening (IP and
  // microradar.local both dead until a reboot). Restart once right after a fresh portal save; the
  // next boot has WiFi already saved, skips the portal, and binds port 80 cleanly.
  if (wifiPortalSavedConfig) {
    Serial.println("[setup] WiFi credentials saved via portal; restarting for a clean web server bind...");
    delay(1000);
    ESP.restart();
  }

  // keep the WiFi radio fully awake: the default modem-sleep adds latency and makes the async web
  // server flaky/unreachable. The device is USB-powered, so the extra draw doesn't matter.
  WiFi.setSleep(false);

  // fetch a fresh city outline if the coordinates changed since the last one cached on SD -
  // restarts the device if it stages a refresh (see CityMapManager for why)
  cityMapManager.RefreshIfNeeded();

  // "there's a newer firmware" check. Runs here, before the managers start, for two reasons: the
  // fetch task doesn't exist yet (so its TLS can't collide with ours), and the heap is at its
  // least fragmented - the largest contiguous block is ~86KB at this point versus ~51KB once the
  // system is warm, and a TLS handshake needs 35-45KB of it.
  updateChecker.CheckOnBoot();

  // begin background server for configuration
  configServer.Initialise();

  // initialise aircraft manager
  statusLed.Initialise();
  aircraftManager.Initialise();
  weatherManager.Initialise();
  timeManager.Initialise();

  // static chrome: drawn once, the radar square repaints on top of it each frame
  DrawMainChrome();
}

void loop()
{
  statusLed.Update();

  int32_t touchX = 0, touchY = 0;
  const bool touched = tft.getTouch(&touchX, &touchY);

  // rising-edge only: fires once per press, so buttons don't repeat-fire while held
  static bool touchWasDown = false;
  const bool tapped = touched && !touchWasDown;
  touchWasDown = touched;

  if (currentScreen == ScreenState::AircraftDetail) {
    if (tapped && aircraftManager.IsBackButtonPressed(touchY)) {
      currentScreen = ScreenState::Main;
      DrawMainChrome();
      weatherManager.ForceRedraw(); // repaint the last known reading, wiped by the overlay's fillScreen()
      aircraftManager.ForceRedrawEmergencyBanner();
    } else {
      // keep fetching in the background so the overlay's data stays live
      aircraftManager.Update();
      aircraftManager.ShowAircraftDetail(selectedIcao24);
    }
    return;
  }

  if (currentScreen == ScreenState::ConfirmWifiReset) {
    const bool onOk = tapped
        && touchX >= DIALOG_OK_X && touchX <= DIALOG_OK_X + DIALOG_BTN_W
        && touchY >= DIALOG_BTN_Y && touchY <= DIALOG_BTN_Y + DIALOG_BTN_H;
    const bool onCancel = tapped
        && touchX >= DIALOG_CANCEL_X && touchX <= DIALOG_CANCEL_X + DIALOG_BTN_W
        && touchY >= DIALOG_BTN_Y && touchY <= DIALOG_BTN_Y + DIALOG_BTN_H;

    if (onOk) {
      wm.resetSettings();
      ESP.restart();
    } else if (onCancel) {
      currentScreen = ScreenState::Main;
      DrawMainChrome();
      weatherManager.ForceRedraw(); // repaint the last known reading, wiped by the dialog
      aircraftManager.ForceRedrawEmergencyBanner();
    }
    return; // modal: nothing else runs while the dialog is up
  }

  if (currentScreen == ScreenState::DataSourceSettings) {
    if (tapped) {
      bool changed = false;
      if (InRect(touchX, touchY, DS_SRC_1_X, DS_ADSB_ROW_Y, DS_SRC_W, DS_OPT_H)) { pendingDataSource = "opensky"; changed = true; }
      else if (InRect(touchX, touchY, DS_SRC_2_X, DS_ADSB_ROW_Y, DS_SRC_W, DS_OPT_H)) { pendingDataSource = "adsblol"; changed = true; }
      else if (InRect(touchX, touchY, DS_SRC_3_X, DS_ADSB_ROW_Y, DS_SRC_W, DS_OPT_H)) { pendingDataSource = "airplaneslive"; changed = true; }
      else if (InRect(touchX, touchY, DS_OPT_LEFT_X, DS_WX_ROW_Y, DS_OPT_W, DS_OPT_H)) { pendingWeatherSource = "openweathermap"; changed = true; }
      else if (InRect(touchX, touchY, DS_OPT_RIGHT_X, DS_WX_ROW_Y, DS_OPT_W, DS_OPT_H)) { pendingWeatherSource = "open-meteo"; changed = true; }
      else if (InRect(touchX, touchY, DS_OPT_LEFT_X, DS_BTN_Y, DS_BTN_W, DS_BTN_H)) { // Cancelar
        currentScreen = ScreenState::Main;
        DrawMainChrome();
        weatherManager.ForceRedraw();
        aircraftManager.ForceRedrawEmergencyBanner();
        return;
      }
      else if (InRect(touchX, touchY, DS_OPT_RIGHT_X, DS_BTN_Y, DS_BTN_W, DS_BTN_H)) { // Salvar
        configServer.SaveSourceSelection(pendingDataSource, pendingWeatherSource);
        delay(300);
        ESP.restart(); // apply the new sources, same as the web /save
      }

      if (changed) DrawDataSourceDialog(); // reflect the new selection
    }
    return; // modal: nothing else runs while the dialog is up
  }

  // top-left WiFi reset button -> ask for confirmation before wiping the saved network
  if (tapped
      && touchX >= WIFI_BUTTON_MARGIN && touchX <= WIFI_BUTTON_MARGIN + WIFI_BUTTON_SIZE
      && touchY >= WIFI_BUTTON_MARGIN && touchY <= WIFI_BUTTON_MARGIN + WIFI_BUTTON_SIZE) {
    currentScreen = ScreenState::ConfirmWifiReset;
    DrawWifiResetDialog();
    return;
  }

  // bottom-left refresh button, beside the temperature -> fetch temperature and wind right now
  // instead of waiting out the 10-minute poll. Blocks for a second or two, like the poll does; the
  // button paints itself yellow before the fetch so the pause is explained rather than mysterious.
  if (tapped && weatherManager.IsRefreshButtonPressed(touchX, touchY)) {
    weatherManager.ForceRefresh();
    return;
  }

  // tap on the QEX label -> on-device data-source settings modal (ADS-B + weather API)
  if (tapped && InRect(touchX, touchY, QEX_HIT_X, QEX_HIT_Y, QEX_HIT_W, QEX_HIT_H)) {
    pendingDataSource = configServer.GetStoredString("data-source", "opensky");
    pendingWeatherSource = configServer.GetStoredString("weather-source", "openweathermap");
    currentScreen = ScreenState::DataSourceSettings;
    DrawDataSourceDialog();
    return;
  }

  // top-right zoom buttons
  if (tapped) {
    const int zoomBtnX = tft.width() - ZOOM_BUTTON_MARGIN - ZOOM_BUTTON_SIZE;
    const int zoomInY = ZOOM_BUTTON_MARGIN;
    const int zoomOutY = zoomInY + ZOOM_BUTTON_SIZE + 2;

    if (touchX >= zoomBtnX && touchX <= zoomBtnX + ZOOM_BUTTON_SIZE) {
      if (touchY >= zoomInY && touchY <= zoomInY + ZOOM_BUTTON_SIZE)
        aircraftManager.AdjustZoom(ZOOM_IN_FACTOR);
      else if (touchY >= zoomOutY && touchY <= zoomOutY + ZOOM_BUTTON_SIZE)
        aircraftManager.AdjustZoom(ZOOM_OUT_FACTOR);
    }
  }

  aircraftManager.Update();
  aircraftManager.DrawEmergencyBanner();
  weatherManager.Update();
  weatherManager.Draw();
  timeManager.Update();
  timeManager.Draw();

  // draw cycle
  backbuffer.fillScreen(lgfx::color888(0, 0, 0));

  String showCityMap = configServer.GetStoredString("citymap");
  if (showCityMap.isEmpty() || showCityMap == "true") {
    cityMapManager.Draw(backbuffer); // city outline sits behind everything else
  }

  String renderScanlines = configServer.GetStoredString("scanline");
  if (renderScanlines.isEmpty() || renderScanlines == "true") {
        DrawScanLines(backbuffer,
      SCREEN_SIZE_DIV_2 - 1,
      SCREEN_SIZE_DIV_2 - 1,
      SCREEN_SIZE_DIV_2 - 1 + (std::cos(millis() / 3000.0f) * SCREEN_SIZE_DIV_2),
      SCREEN_SIZE_DIV_2 - 1 + (std::sin(millis() / 3000.0f) * SCREEN_SIZE_DIV_2),
      20, 128, 5, 1, SCREEN_SIZE_DIV_2 - 1 // last arg clamps the trail to the outer ring's radius
    );
  }

  aircraftManager.Draw(backbuffer);

  // radar square is centred horizontally; sits below the title (Flight Tracker / Credit
  // text are drawn once in setup() and live outside this sprite, so they aren't overwritten)
  const int xOffset = (tft.width() - SCREEN_SIZE) / 2;
  const int yOffset = 34;
  backbuffer.pushSprite(xOffset, yOffset);

  // tap on an aircraft icon -> open the detail overlay
  if (tapped) {
    const int localX = touchX - xOffset;
    const int localY = touchY - yOffset;
    if (localX >= 0 && localX < SCREEN_SIZE && localY >= 0 && localY < SCREEN_SIZE) {
      const Aircraft* hit = aircraftManager.FindAircraftAtPoint(localX, localY);
      if (hit != nullptr) {
        selectedIcao24 = hit->icao24;
        currentScreen = ScreenState::AircraftDetail;
        aircraftManager.ShowAircraftDetail(selectedIcao24);
      }
    }
  }
}

