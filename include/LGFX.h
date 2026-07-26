#pragma once

#include <LovyanGFX.hpp>

#include "BoardType.h"

// LGFX config for both "Cheap Yellow Display" boards, selected at runtime by BoardDetect:
//
//   ESP32-2432S028R  2.8"  ILI9341 240x320  backlight GPIO21  XPT2046 on its own HSPI bus
//   ESP32-3248S035R  3.5"  ST7796  320x480  backlight GPIO27  XPT2046 sharing the display's bus
//
// The display's own SPI pins (sclk 14, mosi 13, miso 12, dc 2, cs 15) are identical on both, so
// only the panel driver, the backlight pin and the touch bus actually move.
//
// Configure() must be called before init(). Both panel drivers are held as members rather than
// allocated, which costs a few hundred bytes of BSS and buys not having to manage their lifetime.
class LGFX : public lgfx::LGFX_Device
{
    lgfx::Panel_ILI9341_2 _panel28;
    lgfx::Panel_ST7796 _panel35;
    lgfx::Bus_SPI _bus;
    lgfx::Light_PWM _light;
    lgfx::Touch_XPT2046 _touch;

    BoardType _board = BoardType::Cyd28;

public:
    // Deliberately does NOT configure anything: Configure() must be called before init(). Setting
    // the bus/panel/touch up for one board and then reconfiguring for the other leaves the touch
    // controller unreadable on the 3.5" - see the note in Configure().
    LGFX(void) = default;

    BoardType Board() const { return _board; }

    void Configure(BoardType board)
    {
        _board = board;
        const bool is35 = (board == BoardType::Cyd35);

        lgfx::Panel_LCD* panel = is35 ? static_cast<lgfx::Panel_LCD*>(&_panel35)
                                      : static_cast<lgfx::Panel_LCD*>(&_panel28);

        {
            auto cfg = _bus.config();
            cfg.spi_host = VSPI_HOST;
            cfg.spi_mode = 0;
            cfg.freq_write = 40000000;
            cfg.freq_read = 16000000;
            cfg.spi_3wire = false;
            cfg.use_lock = true;
            cfg.dma_channel = SPI_DMA_CH_AUTO;
            cfg.pin_sclk = 14;
            cfg.pin_mosi = 13;
            cfg.pin_miso = 12;
            cfg.pin_dc = 2;
            _bus.config(cfg);
            panel->setBus(&_bus);
        }
        {
            auto cfg = panel->config();
            cfg.pin_cs = 15;
            cfg.pin_rst = -1;
            cfg.pin_busy = -1;
            cfg.panel_width = is35 ? 320 : 240;
            cfg.panel_height = is35 ? 480 : 320;
            // The ILI9341_2 variant on the 2.8" needs its orientation offset and has inverted colour
            // polarity (without which green/black show up as magenta/white). The ST7796 on the 3.5"
            // needs neither - verified on the bench, where the test card rendered correctly with
            // both left at their defaults.
            cfg.offset_rotation = is35 ? 0 : 6;
            cfg.invert = !is35;
            cfg.rgb_order = false;
            panel->config(cfg);
        }
        {
            auto cfg = _light.config();
            cfg.pin_bl = is35 ? 27 : 21;
            cfg.invert = false;
            cfg.freq = 44100;
            cfg.pwm_channel = 7;
            _light.config(cfg);
            panel->setLight(&_light);
        }
        {
            // 2.8": the touch controller has a bus to itself (HSPI), so it never contends with the
            // display. 3.5": it shares the display's VSPI bus, which is what bus_shared is for -
            // LovyanGFX then serialises its transactions against the panel's.
            auto cfg = _touch.config();
            cfg.x_min = 300;
            cfg.x_max = 3900;
            cfg.y_min = 300;
            cfg.y_max = 3900;
            cfg.pin_int = 36;
            cfg.bus_shared = is35;
            cfg.offset_rotation = 0;
            cfg.freq = 1000000;
            cfg.spi_host = is35 ? VSPI_HOST : HSPI_HOST;
            cfg.pin_sclk = is35 ? 14 : 25;
            cfg.pin_mosi = is35 ? 13 : 32;
            cfg.pin_miso = is35 ? 12 : 39;
            cfg.pin_cs = 33;
            _touch.config(cfg);
            panel->setTouch(&_touch);
        }

        setPanel(panel);
    }
};
