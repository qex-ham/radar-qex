#include "SdCardManager.h"
#include <Arduino.h>
#include <SD.h>

constexpr int SD_CS_PIN = 5;

void SdCardManager::Initialise()
{
    available = SD.begin(SD_CS_PIN);
    if (!available) {
        Serial.println("[SdCardManager] No SD card detected.");
    }
}

// Frees the VSPI bus. The display (LGFX) claims that same physical SPI peripheral in
// tft.init() - the ESP32 only has two general-purpose SPI hosts and touch already owns the
// other one, so SD access can only safely happen before the display bus is set up.
void SdCardManager::End()
{
    if (available) {
        SD.end();
    }
}
