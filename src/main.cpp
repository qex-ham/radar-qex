#include <Arduino.h>
#include <ArduinoJson.h>
#include <WiFiManager.h>

#include "LGFX.h"
#include "ScreenLayout.h"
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
#include "Buzzer.h"
#include "TouchCalibration.h"
#include "UpdateChecker.h"
#include "WiFiNetworkStore.h"
#include "Language.h"
#include "Units.h"
#include "Version.h"
#include "DrawHelpers.h"
#include "models/Aircraft.h"
#include "models/TrackedAircraft.h"
#include "Theme.h"

using Lang::Str; // the on-screen strings are looked up constantly below; T(Str::Save) reads better than Lang::T(Lang::Str::Save)
using Lang::T;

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

// WiFi-reset confirmation dialog: a modal box centred horizontally, with Cancel + OK buttons.
// Laid out against the 240x320 portrait frame (ScreenLayout::MODAL_BASE_*) and shifted as a whole
// on any larger panel - see WifiDialogOffX/Y below.
constexpr int DIALOG_W = 200;
constexpr int DIALOG_H = 122; // was 100; the "forget all networks" row needed a line of its own
constexpr int DIALOG_X = (ScreenLayout::MODAL_BASE_W - DIALOG_W) / 2;
constexpr int DIALOG_Y = 90;
constexpr int DIALOG_BTN_W = 80;
constexpr int DIALOG_BTN_H = 28;
constexpr int DIALOG_BTN_Y = DIALOG_Y + DIALOG_H - DIALOG_BTN_H - 10;
constexpr int DIALOG_CANCEL_X = DIALOG_X + 10;
constexpr int DIALOG_OK_X = DIALOG_X + DIALOG_W - DIALOG_BTN_W - 10;

// "Forget all networks" checkbox, between the message and the buttons. The box itself is 12px, far
// smaller than a fingertip, so the hit target is the whole row - box and label together - and it is
// taller than the box on both sides.
constexpr int DIALOG_CHK_SIZE = 12;
constexpr int DIALOG_CHK_X = DIALOG_X + 12;
constexpr int DIALOG_CHK_Y = DIALOG_Y + 58;
constexpr int DIALOG_CHK_HIT_H = 22;
constexpr int DIALOG_CHK_HIT_Y = DIALOG_CHK_Y + DIALOG_CHK_SIZE / 2 - DIALOG_CHK_HIT_H / 2;
constexpr int DIALOG_CHK_HIT_W = DIALOG_W - 24;

// Data-source settings modal, opened by tapping the QEX label. Lets the user switch the ADS-B and
// weather APIs on-device (no browser needed), saved through the same path as the web config.
constexpr int QEX_HIT_W = 80;   // QEX is drawn centred at (width/2, height-32); this is a generous box around it
constexpr int QEX_HIT_H = 24;   // covers the QEX glyphs without reaching the footer/clock row below
constexpr int QEX_HIT_ABOVE_BOTTOM = 38; // top of the box, measured up from the bottom edge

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

// Corner-button geometry, computed the same way for drawing and for hit-testing so the two can never
// drift. Each returns the portrait position (unchanged from before) or the landscape chrome-column
// position (see ScreenLayout.h) depending on the live rotation.
struct Rect { int x, y, w, h; };
static bool InRect(int px, int py, const Rect& r) { return InRect(px, py, r.x, r.y, r.w, r.h); }

// Landscape on the 3.5" stacks wifi/zoom-in/zoom-out into one strip against the screen's right
// edge (see ScreenLayout::StackedChromeButtons). The chrome column there is wide enough that
// hanging one button off each side left them stranded away from the text they belong with.
constexpr int CHROME_EDGE_MARGIN = 2;
constexpr int CHROME_STACK_GAP = 10;  // between every button in the stacked strip
constexpr int ZOOM_BUTTON_GAP = 2;    // the tight zoom-in/zoom-out pairing everywhere else

static Rect WifiButtonRect()
{
  if (ScreenLayout::IsLandscape(tft)) {
    if (ScreenLayout::StackedChromeButtons)
      return {tft.width() - CHROME_EDGE_MARGIN - WIFI_BUTTON_SIZE, ScreenLayout::Land::WIFI_Y,
              WIFI_BUTTON_SIZE, WIFI_BUTTON_SIZE};
    return {ScreenLayout::Land::COL_L, ScreenLayout::Land::WIFI_Y, WIFI_BUTTON_SIZE, WIFI_BUTTON_SIZE};
  }
  return {WIFI_BUTTON_MARGIN, WIFI_BUTTON_MARGIN, WIFI_BUTTON_SIZE, WIFI_BUTTON_SIZE};
}

static Rect ZoomInRect()
{
  if (ScreenLayout::IsLandscape(tft)) {
    if (ScreenLayout::StackedChromeButtons) {
      // centred on the wifi button above it, so the strip reads as one column of controls
      const Rect w = WifiButtonRect();
      return {w.x + (WIFI_BUTTON_SIZE - ZOOM_BUTTON_SIZE) / 2, w.y + WIFI_BUTTON_SIZE + CHROME_STACK_GAP,
              ZOOM_BUTTON_SIZE, ZOOM_BUTTON_SIZE};
    }
    return {ScreenLayout::Land::COL_R - ZOOM_BUTTON_SIZE, ScreenLayout::Land::WIFI_Y, ZOOM_BUTTON_SIZE, ZOOM_BUTTON_SIZE};
  }
  return {tft.width() - ZOOM_BUTTON_MARGIN - ZOOM_BUTTON_SIZE, ZOOM_BUTTON_MARGIN, ZOOM_BUTTON_SIZE, ZOOM_BUTTON_SIZE};
}

static Rect ZoomOutRect()
{
  const Rect z = ZoomInRect();
  // The stacked strip spaces all three buttons evenly; everywhere else zoom-in and zoom-out stay
  // tightly paired, which is the spacing the 2.8" ships with.
  const bool stacked = ScreenLayout::IsLandscape(tft) && ScreenLayout::StackedChromeButtons;
  return {z.x, z.y + ZOOM_BUTTON_SIZE + (stacked ? CHROME_STACK_GAP : ZOOM_BUTTON_GAP),
          ZOOM_BUTTON_SIZE, ZOOM_BUTTON_SIZE};
}

// QEX tap target. Portrait keeps the original generous 80px box around the framed label; landscape
// uses the framed button rect in the chrome column directly (frame == hit target).
static Rect QexHitRect()
{
  if (ScreenLayout::IsLandscape(tft))
    return {ScreenLayout::Land::COL_CX - QEX_BTN_W / 2, ScreenLayout::Land::QEX_Y, QEX_BTN_W, ScreenLayout::Land::QEX_H};
  return {(tft.width() - QEX_HIT_W) / 2, tft.height() - QEX_HIT_ABOVE_BOTTOM, QEX_HIT_W, QEX_HIT_H};
}

// The two modals keep their fixed portrait constants (DIALOG_*/DS_*), which were laid out against a
// 240x320 frame, and are shifted as a whole to suit the panel they land on. Landscape recentres them
// outright. Portrait moves them by half the pixels the panel has over that base frame, which centres
// them on the 3.5" and leaves every coordinate exactly where it was on the 2.8".
static int WifiDialogOffX() { return ScreenLayout::IsLandscape(tft) ? (tft.width() - DIALOG_W) / 2 - DIALOG_X : ScreenLayout::PortraitOffX; }
static int WifiDialogOffY() { return ScreenLayout::IsLandscape(tft) ? (tft.height() - DIALOG_H) / 2 - DIALOG_Y : ScreenLayout::PortraitOffY; }
static int DsDialogOffX()   { return ScreenLayout::IsLandscape(tft) ? (tft.width() - DS_W) / 2 - DS_X : ScreenLayout::PortraitOffX; }
static int DsDialogOffY()   { return ScreenLayout::IsLandscape(tft) ? (tft.height() - DS_H) / 2 - DS_Y : ScreenLayout::PortraitOffY; }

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
Buzzer buzzer;
AircraftManager aircraftManager(configServer, authHandler, aircraftHttp, tft, statusLed, buzzer);
CityMapManager cityMapManager(configServer, http, sdCardManager, aircraftManager);
WeatherManager weatherManager(configServer, http, tft);
TimeManager timeManager(configServer, tft);
UpdateChecker updateChecker(http, tft); // main-thread HTTP: it only ever runs during setup()
WiFiNetworkStore wifiStore;

enum class ScreenState { Main, AircraftDetail, ConfirmWifiReset, DataSourceSettings };
ScreenState currentScreen = ScreenState::Main;
String selectedIcao24;

// live (unsaved) selections while the QEX data-source modal is open
String pendingDataSource;
String pendingWeatherSource;

// the WiFi-reset dialog's checkbox. Reset to false every time the dialog opens: wiping the whole
// remembered-network list is the wider of the two actions, so it is opted into per use, never sticky.
bool pendingForgetAllNetworks = false;

// set by WiFiManager's save-config callback when the setup portal stores new credentials, so
// setup() can restart afterwards (see the note where autoConnect() is called)
bool wifiPortalSavedConfig = false;

// static chrome: title/QEX/footer/wifi button. Drawn once at boot, and again whenever
// the aircraft detail overlay (which takes over the whole tft) is dismissed.
void DrawMainChrome()
{
  tft.fillScreen(lgfx::color888(0, 0, 0));

  if (ScreenLayout::IsLandscape(tft)) {
    using namespace ScreenLayout::Land;

    // title, version, update badge, IP and city stacked in the right-hand chrome column
    tft.setTextSize(TITLE_TEXT_SIZE);
    tft.setTextColor(Theme::Primary(255));
    tft.drawCentreString("Flight", COL_CX, TITLE_Y);
    tft.drawCentreString("Tracker", COL_CX, TITLE_Y + TITLE_LINE_H);

    tft.setTextColor(Theme::Primary(160));
    tft.drawCentreString("v" + String(FIRMWARE_VERSION), COL_CX, VERSION_Y);
    if (updateChecker.HasUpdate()) {
      tft.setTextColor(lgfx::color888(255, 255, 0));
      tft.drawCentreString("! v" + updateChecker.LatestVersion(), COL_CX, UPDATE_Y);
    }
    tft.setTextColor(Theme::Primary(160));
    tft.drawCentreString(WiFi.localIP().toString(), COL_CX, IP_Y);
    tft.drawCentreString(cityMapManager.GetCityName(), COL_CX, CITY_Y);

    // QEX button, framed in the column. Here the frame IS the tap target (see QexHitRect()).
    const Rect qex = QexHitRect();
    tft.setTextSize(QEX_TEXT_SIZE);
    tft.drawRect(qex.x, qex.y, qex.w, qex.h, lgfx::color888(160, 160, 0));
    tft.setTextColor(lgfx::color888(255, 255, 0));
    tft.drawCentreString("QEX", COL_CX, qex.y + QEX_BTN_PAD_Y);
    tft.setTextColor(Theme::Primary(120));
    tft.setTextSize(FOOTER_TEXT_SIZE);
    tft.drawCentreString(configServer.GetStoredString("footer"), COL_CX, FOOTER_Y);
  } else {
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
  }

  // ADS-B and weather source names. They live on the tft (not the radar sprite): below the square in
  // portrait, and in the chrome column in landscape - AircraftManager::DrawSourceLabels() picks the
  // spot. DrawEmergencyBanner() shares that region and clears only its middle so it can't wipe them.
  aircraftManager.DrawSourceLabels();

  // touch button, top-left in portrait / top of the chrome column in landscape: tap to reset WiFi
  // credentials and restart into the setup hotspot
  const Rect wifiBtn = WifiButtonRect();
  tft.drawRect(wifiBtn.x, wifiBtn.y, wifiBtn.w, wifiBtn.h, Theme::Primary(200));

  // wifi icon: dot + two upward-opening concentric arcs (radiating signal), 270 deg = up
  const int iconCx = wifiBtn.x + wifiBtn.w / 2;
  const int iconCy = wifiBtn.y + wifiBtn.h - 7;
  tft.fillCircle(iconCx, iconCy, 1, Theme::Primary(200));
  tft.fillArc(iconCx, iconCy, 4, 5, 225, 315, Theme::Primary(200));
  tft.fillArc(iconCx, iconCy, 8, 9, 225, 315, Theme::Primary(200));

  // zoom buttons, top-right in portrait / right of the wifi button in landscape: zoom in/out live
  const Rect zin = ZoomInRect();
  const Rect zout = ZoomOutRect();
  const int zoomBtnCx = zin.x + zin.w / 2;

  tft.drawRect(zin.x, zin.y, zin.w, zin.h, Theme::Primary(200));
  tft.drawRect(zout.x, zout.y, zout.w, zout.h, Theme::Primary(200));

  const int plusCy = zin.y + zin.h / 2;
  tft.drawLine(zoomBtnCx - 4, plusCy, zoomBtnCx + 4, plusCy, Theme::Primary(200));
  tft.drawLine(zoomBtnCx, plusCy - 4, zoomBtnCx, plusCy + 4, Theme::Primary(200));

  const int minusCy = zout.y + zout.h / 2;
  tft.drawLine(zoomBtnCx - 4, minusCy, zoomBtnCx + 4, minusCy, Theme::Primary(200));
}

// modal confirmation shown when the WiFi-reset button is tapped. Drawn straight to the tft on top
// of the last radar frame; the loop stops repainting the radar while it's up, so it stays put.
void DrawWifiResetDialog()
{
  const int ox = WifiDialogOffX(); // 0 in portrait; recentres the whole dialog in landscape
  const int oy = WifiDialogOffY();

  tft.fillRect(DIALOG_X + ox, DIALOG_Y + oy, DIALOG_W, DIALOG_H, lgfx::color888(0, 0, 0));
  tft.drawRect(DIALOG_X + ox, DIALOG_Y + oy, DIALOG_W, DIALOG_H, Theme::Primary(200));

  const int cx = DIALOG_X + ox + DIALOG_W / 2;
  tft.setTextSize(1);
  tft.setTextColor(Theme::Primary(255));
  tft.drawCentreString(T(Str::ResetWifiTitle), cx, DIALOG_Y + oy + 14);
  tft.setTextColor(Theme::Primary(160));
  tft.drawCentreString(T(Str::ResetWifiLine1), cx, DIALOG_Y + oy + 30);
  tft.drawCentreString(T(Str::ResetWifiLine2), cx, DIALOG_Y + oy + 42);

  // Opt-in to the wider reset. OK alone runs wm.resetSettings(), which clears only the credential
  // the captive portal wrote - the remembered-network list survives, so the device reconnects on the
  // next boot instead of coming up in setup mode. Ticking this clears that list too.
  const int chkY = DIALOG_CHK_Y + oy;
  tft.drawRect(DIALOG_CHK_X + ox, chkY, DIALOG_CHK_SIZE, DIALOG_CHK_SIZE, Theme::Primary(200));
  if (pendingForgetAllNetworks)
    tft.fillRect(DIALOG_CHK_X + ox + 3, chkY + 3, DIALOG_CHK_SIZE - 6, DIALOG_CHK_SIZE - 6, Theme::Primary(200));
  tft.setTextColor(Theme::Primary(160));
  tft.drawString(T(Str::ResetWifiForgetAll), DIALOG_CHK_X + ox + DIALOG_CHK_SIZE + 6,
                 chkY + (DIALOG_CHK_SIZE - tft.fontHeight()) / 2);

  const int btnTextOffsetY = (DIALOG_BTN_H - tft.fontHeight()) / 2;

  // Cancel button (outlined)
  tft.drawRect(DIALOG_CANCEL_X + ox, DIALOG_BTN_Y + oy, DIALOG_BTN_W, DIALOG_BTN_H, Theme::Primary(200));
  tft.setTextColor(Theme::Primary(200));
  tft.drawCentreString(T(Str::Cancel), DIALOG_CANCEL_X + ox + DIALOG_BTN_W / 2, DIALOG_BTN_Y + oy + btnTextOffsetY);

  // OK button (filled, so it reads as the primary action)
  tft.fillRect(DIALOG_OK_X + ox, DIALOG_BTN_Y + oy, DIALOG_BTN_W, DIALOG_BTN_H, Theme::Primary(160));
  tft.setTextColor(lgfx::color888(0, 0, 0));
  tft.drawCentreString("OK", DIALOG_OK_X + ox + DIALOG_BTN_W / 2, DIALOG_BTN_Y + oy + btnTextOffsetY);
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
  const int ox = DsDialogOffX(); // 0 in portrait; recentres the whole modal in landscape
  const int oy = DsDialogOffY();

  tft.fillRect(DS_X + ox, DS_Y + oy, DS_W, DS_H, lgfx::color888(0, 0, 0));
  tft.drawRect(DS_X + ox, DS_Y + oy, DS_W, DS_H, Theme::Primary(200));

  const int cx = DS_X + ox + DS_W / 2;
  tft.setTextSize(1);

  tft.setTextColor(Theme::Primary(255));
  tft.drawCentreString(T(Str::DataSources), cx, DS_Y + oy + 8);

  tft.setTextColor(Theme::Primary(160));
  tft.drawString(T(Str::AircraftAdsb), DS_X + ox + 10, DS_ADSB_ROW_Y + oy - 12);
  DrawSourceOption(DS_SRC_1_X + ox, DS_ADSB_ROW_Y + oy, DS_SRC_W, "OpenSky", pendingDataSource == "opensky");
  DrawSourceOption(DS_SRC_2_X + ox, DS_ADSB_ROW_Y + oy, DS_SRC_W, "adsb.lol", pendingDataSource == "adsblol");
  // the narrow chip can't fit "airplanes.live"; the full name is on the radar's source label
  DrawSourceOption(DS_SRC_3_X + ox, DS_ADSB_ROW_Y + oy, DS_SRC_W, "apl.live", pendingDataSource == "airplaneslive");

  tft.setTextColor(Theme::Primary(160));
  tft.drawString(T(Str::Weather), DS_X + ox + 10, DS_WX_ROW_Y + oy - 12);
  DrawSourceOption(DS_OPT_LEFT_X + ox, DS_WX_ROW_Y + oy, DS_OPT_W, "OpenWeather", pendingWeatherSource == "openweathermap");
  DrawSourceOption(DS_OPT_RIGHT_X + ox, DS_WX_ROW_Y + oy, DS_OPT_W, "Open-Meteo", pendingWeatherSource == "open-meteo");

  const int btnTextOffsetY = (DS_BTN_H - tft.fontHeight()) / 2;

  tft.drawRect(DS_OPT_LEFT_X + ox, DS_BTN_Y + oy, DS_BTN_W, DS_BTN_H, Theme::Primary(200));
  tft.setTextColor(Theme::Primary(200));
  tft.drawCentreString(T(Str::Cancel), DS_OPT_LEFT_X + ox + DS_BTN_W / 2, DS_BTN_Y + oy + btnTextOffsetY);

  tft.fillRect(DS_OPT_RIGHT_X + ox, DS_BTN_Y + oy, DS_BTN_W, DS_BTN_H, Theme::Primary(160));
  tft.setTextColor(lgfx::color888(0, 0, 0));
  tft.drawCentreString(T(Str::Save), DS_OPT_RIGHT_X + ox + DS_BTN_W / 2, DS_BTN_Y + oy + btnTextOffsetY);
}

constexpr unsigned long WIFI_CONNECT_TIMEOUT_MS = 8000; // per network; a healthy AP answers in 2-3s

// one line of progress under the heading, so a slow connect reads as work rather than a hang
void ShowWiFiStatus(const String& message)
{
  const int y = tft.height() / 2 + 16;
  tft.fillRect(0, y, tft.width(), 10, lgfx::color888(0, 0, 0));
  tft.setTextSize(1);
  tft.setTextColor(Theme::Primary(160));
  tft.drawCentreString(message, tft.width() / 2, y);
}

bool WaitForWiFi()
{
  const unsigned long deadline = millis() + WIFI_CONNECT_TIMEOUT_MS;
  while ((long)(millis() - deadline) < 0) {
    if (WiFi.status() == WL_CONNECTED) return true;
    delay(100);
  }
  return false;
}

bool TryNetwork(const WiFiNetworkStore::Network& network)
{
  ShowWiFiStatus("Trying " + network.ssid + "...");
  WiFi.begin(network.ssid.c_str(), network.password.c_str());
  return WaitForWiFi();
}

// Connects without asking the user anything, whenever it possibly can: the last network first, then
// any other remembered network that's actually on the air. The captive portal is the last resort,
// not the first step - which is the whole point, so that moving between home and work stops meaning
// "type the password again".
void ConnectToWiFi()
{
  tft.fillScreen(lgfx::color888(0, 0, 0));
  tft.setTextSize(1);
  tft.setTextColor(Theme::Primary(255));
  tft.drawCentreString("Connecting to WiFi...", tft.width() / 2, tft.height() / 2);

  wifiStore.Load();
  WiFi.mode(WIFI_STA);

  const auto& saved = wifiStore.Networks();

  if (saved.empty()) {
    // First boot on a firmware that keeps this list, so it's empty - but the credentials the captive
    // portal saved still live in the ESP-IDF's own WiFi storage. Use them, and the Remember() at the
    // bottom folds them into the list: an existing user is never sent back through the portal just
    // for having updated the firmware.
    ShowWiFiStatus("Trying the saved network...");
    WiFi.begin();
    WaitForWiFi();
  } else {
    // The most recently used network, tried directly - no scan, so it's the fast path. It's also the
    // only path that can reach a hidden SSID, which by definition never shows up in a scan.
    TryNetwork(saved[0]);
  }

  // Nothing? Then we've moved. Scan, and try the remembered networks that are actually on the air,
  // most recently used first. This is the home -> work -> home case, and it asks the user for
  // nothing at all.
  if (WiFi.status() != WL_CONNECTED && saved.size() > 1) {
    ShowWiFiStatus("Looking for known networks...");
    const int found = WiFi.scanNetworks();

    for (size_t i = 1; i < saved.size() && WiFi.status() != WL_CONNECTED; i++) {
      bool onAir = false;
      for (int j = 0; j < found; j++) {
        if (WiFi.SSID(j) == saved[i].ssid) { onAir = true; break; }
      }
      if (onAir) TryNetwork(saved[i]);
    }

    WiFi.scanDelete();
  }

  // Still nothing: we're somewhere genuinely new. Fall back to the captive portal, exactly as the
  // firmware always did. Listing the saved networks here instead would be useless - not one of them
  // is transmitting, so there'd be nothing to connect to.
  if (WiFi.status() != WL_CONNECTED) {
    ShowWiFiStatus("No known network found.");
    WiFiManagerHelpers::ConfigureWiFiManager(wm, tft);
    wm.setSaveConfigCallback([]() { wifiPortalSavedConfig = true; });
    wm.autoConnect(WiFiManagerHelpers::WiFiManagerName);
  }

  // Whatever got us online - the list, the ESP-IDF's own store, or the portal - is remembered and
  // moved to the front. WiFi.psk() reads back the password the successful connection actually used,
  // which is what lets the portal's networks join the list without touching the portal itself.
  if (WiFi.status() == WL_CONNECTED)
    wifiStore.Remember(WiFi.SSID(), WiFi.psk());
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
  Lang::Initialise(configServer.GetStoredString("language", "en"));
  Units::Initialise(configServer.GetStoredString("units", "metric"));

  // Which CYD is this? Must run before tft.init(), because it bit-bangs the pins the display and
  // touch buses are about to claim, and after sdCardManager.End(), because it borrows the SD card's
  // chip select to park it. "board" overrides the probe for the rare panel it reads wrong.
  {
    const String forced = configServer.GetStoredString("board", "auto");
    const BoardType board = forced == "28" ? BoardType::Cyd28
                          : forced == "35" ? BoardType::Cyd35
                          : BoardDetect::Detect();
    if (forced != "auto") Serial.printf("[setup] board forced to %s by config\n", BoardDetect::Name(board));
    tft.Configure(board);
  }

  // initialise LGFX + screen
  tft.init();
  // portrait "usb" (0) is the default; "opposite" flips it 180 so the footer sits away from the USB
  // connector; "landscape" rotates 90, where the chrome moves to a column on the right (see
  // ScreenLayout.h). All layout code branches on ScreenLayout::IsLandscape(tft) from here on.
  {
    const String orientation = configServer.GetStoredString("orientation", "usb");
    tft.setRotation(orientation == "opposite" ? 2 : orientation == "landscape" ? 1 : 0);
  }

  // Resolves the radar square and every chrome anchor against the panel size the rotation just
  // settled. Must precede anything that draws, and the sprite allocation below.
  ScreenLayout::Initialise(tft);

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

  // The radar sprite is the single biggest allocation the firmware makes: one byte per pixel, so
  // 57KB on the 2.8" and 102KB on the 3.5". It is taken here, before WiFi starts, while the heap is
  // still unfragmented - but that also means it is taken before WiFi has had its share, so an
  // over-large square would strand the radio later rather than fail here. Shrink until it fits and
  // still leaves the radio room; the radar then just renders smaller than the panel allows.
  {
    // What matters is not free heap but the largest CONTIGUOUS block left over, because a TLS
    // handshake needs 35-45KB of one. The sprite is carved out of the same big DRAM region, so
    // every pixel it gains comes straight off the block the radio later needs: a full 320x320
    // square on the 3.5" left only 40KB once the system was warm, and every HTTPS fetch failed
    // with "SSL - Memory allocation failed" while free heap still read a comfortable 90KB.
    //
    // The floor below is measured here, cold; roughly 45KB of it is consumed later by the WiFi
    // stack, the async web server and the fetch task.
    constexpr size_t LARGEST_BLOCK_FLOOR = 100000;

    // Never shrink below the 2.8"'s square. That board asks for exactly 240 and so can never enter
    // the shrink path at all, which is what keeps its rendering bit-identical to what shipped.
    constexpr int MIN_RADAR = 240;

    backbuffer.setColorDepth(8);

    int size = ScreenLayout::Radar;
    while (true) {
      if (backbuffer.createSprite(size, size)) {
        const size_t largest = ESP.getMaxAllocHeap();
        Serial.printf("[setup] sprite %dx%d -> largest free block %u\n", size, size, largest);
        if (size <= MIN_RADAR || largest >= LARGEST_BLOCK_FLOOR) break;
        backbuffer.deleteSprite();
      }
      if (size <= MIN_RADAR) break; // nothing left to give; a too-small square beats no radar
      size -= 16;
    }

    if (size != ScreenLayout::Radar) {
      Serial.printf("[setup] radar square reduced %d -> %d to leave the heap room\n", ScreenLayout::Radar, size);
      // Re-places the square AND the chrome column that abuts it. Moving only the square would
      // leave the column where the full-size one would have ended, opening a gap between them.
      ScreenLayout::SetRadarSize(tft, size);
    }
    Serial.printf("[setup] radar sprite %dx%d, %u free, largest block %u\n",
                  size, size, ESP.getFreeHeap(), ESP.getMaxAllocHeap());
  }

  ConnectToWiFi();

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
  configServer.SetWiFiNetworkStore(wifiStore); // must precede Initialise(), which registers /wifi-forget
  configServer.Initialise();

  // initialise aircraft manager
  statusLed.Initialise();
  buzzer.Initialise(configServer.GetStoredString("sound", "true") == "true",
                    configServer.GetStoredString("volume", "30").toInt(),
                    configServer.GetStoredString("tone", "2200").toInt());
  aircraftManager.Initialise();
  weatherManager.Initialise();
  timeManager.Initialise();

  // static chrome: drawn once, the radar square repaints on top of it each frame
  DrawMainChrome();
}

void loop()
{
  statusLed.Update();
  buzzer.Update(); // like the LED: non-blocking, so the beep never stalls the radar sweep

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
    const int ox = WifiDialogOffX(); // matches DrawWifiResetDialog(): 0 in portrait, recentred in landscape
    const int oy = WifiDialogOffY();
    const bool onOk = tapped
        && touchX >= DIALOG_OK_X + ox && touchX <= DIALOG_OK_X + ox + DIALOG_BTN_W
        && touchY >= DIALOG_BTN_Y + oy && touchY <= DIALOG_BTN_Y + oy + DIALOG_BTN_H;
    const bool onCancel = tapped
        && touchX >= DIALOG_CANCEL_X + ox && touchX <= DIALOG_CANCEL_X + ox + DIALOG_BTN_W
        && touchY >= DIALOG_BTN_Y + oy && touchY <= DIALOG_BTN_Y + oy + DIALOG_BTN_H;

    // the checkbox row toggles and repaints the dialog, exactly like the data-source modal's chips
    if (tapped && InRect(touchX, touchY, DIALOG_CHK_X + ox, DIALOG_CHK_HIT_Y + oy,
                         DIALOG_CHK_HIT_W, DIALOG_CHK_HIT_H)) {
      pendingForgetAllNetworks = !pendingForgetAllNetworks;
      DrawWifiResetDialog();
      return;
    }

    if (onOk) {
      // order matters only in that both must happen before the restart; neither depends on the other
      if (pendingForgetAllNetworks) wifiStore.ForgetAll();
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
      const int ox = DsDialogOffX(); // matches DrawDataSourceDialog(): 0 in portrait, recentred in landscape
      const int oy = DsDialogOffY();
      bool changed = false;
      if (InRect(touchX, touchY, DS_SRC_1_X + ox, DS_ADSB_ROW_Y + oy, DS_SRC_W, DS_OPT_H)) { pendingDataSource = "opensky"; changed = true; }
      else if (InRect(touchX, touchY, DS_SRC_2_X + ox, DS_ADSB_ROW_Y + oy, DS_SRC_W, DS_OPT_H)) { pendingDataSource = "adsblol"; changed = true; }
      else if (InRect(touchX, touchY, DS_SRC_3_X + ox, DS_ADSB_ROW_Y + oy, DS_SRC_W, DS_OPT_H)) { pendingDataSource = "airplaneslive"; changed = true; }
      else if (InRect(touchX, touchY, DS_OPT_LEFT_X + ox, DS_WX_ROW_Y + oy, DS_OPT_W, DS_OPT_H)) { pendingWeatherSource = "openweathermap"; changed = true; }
      else if (InRect(touchX, touchY, DS_OPT_RIGHT_X + ox, DS_WX_ROW_Y + oy, DS_OPT_W, DS_OPT_H)) { pendingWeatherSource = "open-meteo"; changed = true; }
      else if (InRect(touchX, touchY, DS_OPT_LEFT_X + ox, DS_BTN_Y + oy, DS_BTN_W, DS_BTN_H)) { // Cancelar
        currentScreen = ScreenState::Main;
        DrawMainChrome();
        weatherManager.ForceRedraw();
        aircraftManager.ForceRedrawEmergencyBanner();
        return;
      }
      else if (InRect(touchX, touchY, DS_OPT_RIGHT_X + ox, DS_BTN_Y + oy, DS_BTN_W, DS_BTN_H)) { // Salvar
        configServer.SaveSourceSelection(pendingDataSource, pendingWeatherSource);
        delay(300);
        ESP.restart(); // apply the new sources, same as the web /save
      }

      if (changed) DrawDataSourceDialog(); // reflect the new selection
    }
    return; // modal: nothing else runs while the dialog is up
  }

  // WiFi reset button -> ask for confirmation before wiping the saved network
  if (tapped && InRect(touchX, touchY, WifiButtonRect())) {
    pendingForgetAllNetworks = false; // starts unticked every time; see the declaration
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
  if (tapped && InRect(touchX, touchY, QexHitRect())) {
    pendingDataSource = configServer.GetStoredString("data-source", "opensky");
    pendingWeatherSource = configServer.GetStoredString("weather-source", "openweathermap");
    currentScreen = ScreenState::DataSourceSettings;
    DrawDataSourceDialog();
    return;
  }

  // zoom buttons
  if (tapped) {
    if (InRect(touchX, touchY, ZoomInRect()))
      aircraftManager.AdjustZoom(ZOOM_IN_FACTOR);
    else if (InRect(touchX, touchY, ZoomOutRect()))
      aircraftManager.AdjustZoom(ZOOM_OUT_FACTOR);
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
    const int half = ScreenLayout::RadarHalf;
    DrawScanLines(backbuffer,
      half - 1,
      half - 1,
      half - 1 + (std::cos(millis() / 3000.0f) * half),
      half - 1 + (std::sin(millis() / 3000.0f) * half),
      20, 128, 5, 1, half - 1 // last arg clamps the trail to the outer ring's radius
    );
  }

  aircraftManager.Draw(backbuffer);

  // Portrait: radar square centred horizontally, below the title strip. Landscape: flush to the
  // top-left, filling the full height, with the chrome in the column to its right. The chrome is
  // drawn once (setup/DrawMainChrome) and lives outside this sprite, so it isn't overwritten.
  const int xOffset = ScreenLayout::RadarX;
  const int yOffset = ScreenLayout::RadarY;
  backbuffer.pushSprite(xOffset, yOffset);

  // tap on an aircraft icon -> open the detail overlay
  if (tapped) {
    const int localX = touchX - xOffset;
    const int localY = touchY - yOffset;
    if (localX >= 0 && localX < ScreenLayout::Radar && localY >= 0 && localY < ScreenLayout::Radar) {
      const Aircraft* hit = aircraftManager.FindAircraftAtPoint(localX, localY);
      if (hit != nullptr) {
        selectedIcao24 = hit->icao24;
        currentScreen = ScreenState::AircraftDetail;
        aircraftManager.ShowAircraftDetail(selectedIcao24);
      }
    }
  }
}

