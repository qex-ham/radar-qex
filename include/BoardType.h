#pragma once

// Which "Cheap Yellow Display" this firmware is running on. Both boards carry a bare ESP32-WROOM
// with 4MB of flash and no PSRAM, and both drive the LCD over the same SPI pins - what differs is
// the panel, the backlight pin and where the touch controller is wired.
enum class BoardType
{
    Cyd28, // ESP32-2432S028R: 2.8", ILI9341 240x320, backlight GPIO21, XPT2046 on its own HSPI bus
    Cyd35, // ESP32-3248S035R: 3.5", ST7796  320x480, backlight GPIO27, XPT2046 sharing the LCD bus
};

namespace BoardDetect
{
    // Identifies the board by probing where the XPT2046 answers. Must be called BEFORE
    // LGFX::Configure()/init(), because it bit-bangs the very pins the display bus will claim.
    //
    // The LCD's own ID register is not readable on the 3.5" board (its MISO is not wired), so the
    // touch controller is the only thing that can tell the two apart in software.
    //
    // Deliberately biased towards Cyd28: only a positive 3.5"-wiring response returns Cyd35, so a
    // probe that fails for any reason leaves existing 2.8" users on exactly the path they have now.
    BoardType Detect();

    const char* Name(BoardType board);
}
