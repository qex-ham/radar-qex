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
// This runs unconditionally, including when no card was found. SD.begin() brings the VSPI bus up
// (on its own pins, 18/19/23) BEFORE it discovers there is nothing to mount, and a failed begin()
// still leaves it up - so gating the release on `available` leaks the bus in exactly the case
// where nothing was gained by claiming it.
//
// On the 2.8" that leak was invisible: its touch controller has HSPI to itself, so a stale VSPI
// configuration could not reach it, and the display only ever writes. On the 3.5" the touch shares
// VSPI with the display, and the leak left the bus's MISO input still routed to GPIO19 instead of
// GPIO12 - the panel drew perfectly and every touch read came back from a floating pin.
void SdCardManager::End()
{
    SD.end();
    SPI.end(); // SD.end() only tears the bus down when it believes it owns it
}
