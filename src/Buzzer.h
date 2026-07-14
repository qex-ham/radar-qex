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

    // Pitch, in Hz, from the config page. The old fixed 2200Hz sat right on a small speaker's peak
    // sensitivity AND on the ear's - loud for the power, but shrill with it. Low hundreds sound like
    // a soft knock; a few thousand is a smoke-alarm chirp.
    static constexpr int MIN_TONE_HZ = 400;
    static constexpr int MAX_TONE_HZ = 4000;

    // Loudness is the PWM duty cycle. ledcWriteTone() switches the channel to 10-bit and slams the
    // duty to 0x1FF - a perfect 50% square wave, which is as loud as this can physically get, and
    // through the CYD's amplifier that is piercing. So we set the frequency with it and then
    // override the duty ourselves: narrower pulses carry less energy, so the beep gets quieter.
    // 10 bits, because that is the resolution ledcWriteTone() forces on the channel anyway. The
    // channel MUST be set up with a real resolution before anything is written to it: with the
    // resolution left at zero, ledcWrite()'s "LEDC FULL ON" guard reads a duty of 0 as "all bits
    // set" and turns the pin fully ON - so asking for silence produced a continuous tone.
    static constexpr int LEDC_RESOLUTION_BITS = 10;
    static constexpr int MAX_DUTY = 511; // 50% of the 10-bit period: the loudest a square wave gets

    static constexpr unsigned long BEEP_MS = 60; // short and dry, not a chirp
    static constexpr unsigned long GAP_MS = 90;  // silence between the beeps of one sequence

    bool enabled = true;      // muted from the config page; a busy sky would otherwise beep all day
    int dutyCycle = 0;        // 0..MAX_DUTY, from the volume setting
    int toneHz = 2200;
    int beepsRemaining = 0;
    bool emergencySequence = false;
    bool soundOn = false;
    unsigned long lastToggle = 0;

    void Tone() const;
    void Silence() const;

public:
    void Initialise(bool soundEnabled, int volumePercent, int tonePitchHz); // volume 0-100; 0 is silent, same as disabling it
    void Beep(Pattern pattern);
    void Update();
};
