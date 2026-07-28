#include "SdCardManager.h"
#include <Arduino.h>
#include <SD.h>
#include <SPI.h>

constexpr int SD_CS_PIN = 5;

void SdCardManager::Initialise()
{
    available = SD.begin(SD_CS_PIN);
    if (!available) {
        Serial.println("[SdCardManager] No SD card detected.");
    }
}

// Frees the VSPI bus, which the display (LGFX) claims in tft.init() straight afterwards.
//
// SPI.end() is here because the SD library never undoes its own SPI.begin(). SDFS::begin() brings
// the bus up (on the card's pins, 18/19/23) before it knows whether there is a card at all, and no
// path gives it back: the mount-failure branch unwinds only the card (sdcard_unmount/uninit), and
// even a successful SD.end() does the same two calls and stops there. So this runs unconditionally
// - the bus is left claimed whether or not a card was ever found.
//
// This is housekeeping, not a fix for any observed fault. It was written while chasing the 3.5"
// touch bug and then cleared as a suspect: the real cause was a detection probe leaving the
// XPT2046's PENIRQ disabled (see BoardDetect). It is kept because on the 3.5" the display, the
// touch controller and the SD card all share VSPI, and leaving a second owner believing it holds
// the bus is worth avoiding there even without a symptom to point at.
void SdCardManager::End()
{
    SD.end();
    SPI.end();
}
