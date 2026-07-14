#include "Buzzer.h"

void Buzzer::Initialise(bool soundEnabled, int volumePercent, int tonePitchHz)
{
    enabled = soundEnabled;
    dutyCycle = (constrain(volumePercent, 0, 100) * MAX_DUTY) / 100;
    toneHz = constrain(tonePitchHz, MIN_TONE_HZ, MAX_TONE_HZ);

    // Set the channel up BEFORE attaching or writing to it. Skipping this leaves its resolution at
    // zero, which makes ledcWrite(0) mean "full on" rather than "off" - see the note in the header.
    ledcSetup(LEDC_CHANNEL, toneHz, LEDC_RESOLUTION_BITS);
    ledcAttachPin(PIN, LEDC_CHANNEL);
    Silence(); // the amplifier is live from boot; leaving the channel undriven can sit as a hiss
}

void Buzzer::Tone() const
{
    // Order matters. ledcWriteTone() sets the frequency but also forces the duty to 50% - the
    // loudest a square wave can be - so the volume has to be written straight after it, not before.
    ledcWriteTone(LEDC_CHANNEL, toneHz);
    ledcWrite(LEDC_CHANNEL, dutyCycle);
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
