#pragma once

#include <Arduino.h>

// Speaker on the ESP32-2432S028R "CYD": GPIO26, driven through the board's onboard SC8002B
// amplifier and out to the 2-pin JST connector. The board carries the amplifier and the socket, but
// NOT the speaker itself - a small 8-ohm one has to be plugged in for any of this to be audible.
//
// Beeping is non-blocking, exactly like StatusLed: call Update() every loop() iteration; Beep() only
// arms the sequence. Blocking here would stall the radar sweep for the length of the sound.
class Buzzer
{
public:
    enum class Pattern { NewAircraft, Emergency };

private:
    static constexpr int PIN = 26;
    static constexpr int LEDC_CHANNEL = 0; // NOT 7: LGFX drives the backlight on channel 7 (see include/LGFX.h)
    static constexpr int TONE_HZ = 2200;   // a small speaker's peak sensitivity is around here, so it's loud for the power
    static constexpr int LEDC_RESOLUTION_BITS = 8;

    static constexpr unsigned long BEEP_MS = 60; // short and dry, not a chirp
    static constexpr unsigned long GAP_MS = 90;  // silence between the beeps of one sequence

    bool enabled = true;      // muted from the config page; a busy sky would otherwise beep all day
    int beepsRemaining = 0;
    bool emergencySequence = false;
    bool soundOn = false;
    unsigned long lastToggle = 0;

    void Tone() const;
    void Silence() const;

public:
    void Initialise(bool soundEnabled);
    void Beep(Pattern pattern);
    void Update();
};
