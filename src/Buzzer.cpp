#include "Buzzer.h"

void Buzzer::Initialise(bool soundEnabled)
{
    enabled = soundEnabled;

    ledcSetup(LEDC_CHANNEL, TONE_HZ, LEDC_RESOLUTION_BITS);
    ledcAttachPin(PIN, LEDC_CHANNEL);
    Silence(); // the amplifier is live from boot; leaving the channel undriven can sit as a hiss
}

void Buzzer::Tone() const
{
    ledcWriteTone(LEDC_CHANNEL, TONE_HZ); // square wave at 50% duty
}

void Buzzer::Silence() const
{
    ledcWrite(LEDC_CHANNEL, 0);
}

void Buzzer::Beep(Pattern pattern)
{
    if (!enabled) return;

    const bool emergency = (pattern == Pattern::Emergency);

    // An emergency sequence can't be cut short by an ordinary new-aircraft beep - the same rule
    // StatusLed applies to its red blink, and for the same reason: the alarm must not be shortened
    // into something that sounds routine.
    if (beepsRemaining > 0 && emergencySequence && !emergency)
        return;

    emergencySequence = emergency;
    beepsRemaining = emergency ? 3 : 1;

    // start sounding immediately: a beep that lags the aircraft appearing by a tenth of a second
    // stops feeling connected to it
    soundOn = true;
    lastToggle = millis();
    Tone();
}

void Buzzer::Update()
{
    if (beepsRemaining <= 0) return;

    const unsigned long now = millis();

    if (soundOn) {
        if (now - lastToggle < BEEP_MS) return;

        Silence();
        soundOn = false;
        lastToggle = now;
        beepsRemaining--; // one complete beep
        return;
    }

    // in the gap between the beeps of a sequence
    if (now - lastToggle < GAP_MS) return;

    Tone();
    soundOn = true;
    lastToggle = now;
}
