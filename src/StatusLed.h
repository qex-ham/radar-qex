#pragma once

#include <Arduino.h>

// Onboard RGB LED on the ESP32-2432S028R "CYD" (R=GPIO4, G=GPIO16, B=GPIO17, active-low).
// Blinking is non-blocking: call Update() every loop() iteration, StartBlink() just arms it.
class StatusLed
{
public:
    enum class Color { Red, Green, Blue, White };

private:
    static constexpr int PIN_R = 4;
    static constexpr int PIN_G = 16;
    static constexpr int PIN_B = 17;
    static constexpr unsigned long BLINK_INTERVAL_MS = 1000; // on/off half-period: 1s lit, 1s dark per blink (same for every colour)

    Color currentColor = Color::Green;
    int blinksRemaining = 0;
    bool ledOn = false;
    unsigned long lastToggle = 0;

    void SetRaw(bool r, bool g, bool b) const;
    void ApplyColor(bool on) const;

public:
    void Initialise();
    void StartBlink(Color color, int times);
    void Update();
};
