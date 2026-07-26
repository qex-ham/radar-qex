#include "BoardType.h"

#include <Arduino.h>

namespace
{
    // Every device that hangs off the shared MISO line, so the probe can park the ones it isn't
    // talking to. Leaving any of them selected lets it drive MISO and corrupt the reading.
    constexpr int LCD_CS = 15;
    constexpr int SD_CS = 5;

    struct Wiring { int sck, miso, mosi, cs; };

    // The 2.8" gives the touch controller its own HSPI bus (sck 25, miso 39, mosi 32); the 3.5"
    // hangs it off the display's. GPIO33 is the chip select on both, which is why the other three
    // pins are what tells them apart.
    constexpr Wiring Wiring35 = {14, 12, 13, 33};

    uint16_t ReadChannel(const Wiring& w, uint8_t control)
    {
        digitalWrite(w.cs, LOW);

        for (int i = 7; i >= 0; i--) { // control byte, MSB first
            digitalWrite(w.mosi, (control >> i) & 1);
            digitalWrite(w.sck, HIGH); delayMicroseconds(2);
            digitalWrite(w.sck, LOW);  delayMicroseconds(2);
        }

        digitalWrite(w.sck, HIGH); delayMicroseconds(2); // conversion (busy) clock
        digitalWrite(w.sck, LOW);  delayMicroseconds(2);

        uint16_t value = 0;
        for (int i = 0; i < 12; i++) { // 12-bit result, MSB first
            digitalWrite(w.sck, HIGH); delayMicroseconds(2);
            value = (uint16_t)((value << 1) | (digitalRead(w.miso) ? 1 : 0));
            digitalWrite(w.sck, LOW);  delayMicroseconds(2);
        }

        digitalWrite(w.cs, HIGH);
        return value;
    }

    // Asks only "is anything answering on this bus?", NOT "does it look untouched?".
    //
    // Z1/Z2 are the controller's pressure channels, so their values move with the panel: idle reads
    // Z1~0 / Z2~4090, a pressed panel reads something like Z1=514 / Z2=2205. An earlier version of
    // this test looked for the idle signature and so misdetected the board whenever a finger was on
    // the screen at boot - which is not a corner case at all, because holding a finger during boot
    // is exactly how the firmware asks you to force a touch recalibration.
    //
    // What does not move with the panel is whether the bus answers at all. MISO is pulled down for
    // the duration so that "nothing there" is a deterministic flat zero: on a 2.8" board this probe
    // reads the LCD's MISO, which is high-impedance while the panel is deselected, and an undriven
    // input left to float could otherwise land anywhere.
    bool Responds(const Wiring& w)
    {
        pinMode(w.cs, OUTPUT);  digitalWrite(w.cs, HIGH);
        pinMode(w.sck, OUTPUT); digitalWrite(w.sck, LOW);
        pinMode(w.mosi, OUTPUT);
        pinMode(w.miso, INPUT_PULLDOWN);

        // Control bytes end in PD1=PD0=0. Those two bits pick the power-down mode, and every value
        // other than 00 switches the XPT2046's PENIRQ output off - which is how the touch is
        // detected in normal operation. Probing with PD=01 leaves the controller alive but with its
        // interrupt line permanently idle, so LovyanGFX waits for a pen-down that never comes and
        // the panel looks dead. The state survives an ESP32 reset, because nothing resets the touch
        // controller itself; only a power cycle would clear it.
        const uint16_t z1 = ReadChannel(w, 0xB0); // Z1
        const uint16_t z2 = ReadChannel(w, 0xC0); // Z2

        const uint16_t x = ReadChannel(w, 0xD0); // also leaves the chip parked in PD=00, PENIRQ armed

        // Individual channels do sit at a rail legitimately - an untouched panel reads Z1 as 0 and X
        // as full scale - so no single channel proves anything. What no live controller ever does is
        // put EVERY channel on the same rail: a flat zero across all three is the pulldown on an
        // empty bus, and all ones is a bus stuck high. Anything else is a real set of conversions,
        // whether the panel is idle (0 / 4090 / 4095) or pressed (514 / 2205 / mid-scale).
        const bool allLow = (z1 == 0x0000 && z2 == 0x0000 && x == 0x0000);
        const bool allHigh = (z1 == 0x0FFF && z2 == 0x0FFF && x == 0x0FFF);
        const bool present = !allLow && !allHigh;

        Serial.printf("[BoardDetect] wiring sck=%d miso=%d mosi=%d cs=%d -> Z1=%u Z2=%u X=%u -> %s\n",
                      w.sck, w.miso, w.mosi, w.cs, z1, z2, x, present ? "PRESENT" : "absent");

        return present;
    }

    // Hand the pins back before LGFX claims them for the real display and touch buses.
    void Release(const Wiring& w)
    {
        pinMode(w.sck, INPUT);
        pinMode(w.mosi, INPUT);
        pinMode(w.miso, INPUT);
        pinMode(w.cs, INPUT);
    }
}

BoardType BoardDetect::Detect()
{
    // Park the LCD and the SD card so neither can answer in the touch controller's place.
    pinMode(LCD_CS, OUTPUT); digitalWrite(LCD_CS, HIGH);
    pinMode(SD_CS, OUTPUT);  digitalWrite(SD_CS, HIGH);

    // Only the 3.5" wiring is tested. The 2.8" bus uses GPIO39, an input-only pin with no internal
    // pull resistors on the ESP32, so on a 3.5" board it floats and cannot be trusted to read as a
    // clean "absent" - which makes "the 2.8" bus stayed quiet" useless as evidence. Asking only
    // "did the 3.5" bus answer?" needs no such guarantee, and it fails safe: anything unexpected
    // leaves the firmware on the 2.8" path it has always taken.
    const bool is35 = Responds(Wiring35);
    Release(Wiring35);

    pinMode(LCD_CS, INPUT);
    pinMode(SD_CS, INPUT);

    const BoardType board = is35 ? BoardType::Cyd35 : BoardType::Cyd28;
    Serial.printf("[BoardDetect] detected %s\n", Name(board));
    return board;
}

const char* BoardDetect::Name(BoardType board)
{
    return board == BoardType::Cyd35 ? "ESP32-3248S035R (3.5\")" : "ESP32-2432S028R (2.8\")";
}
