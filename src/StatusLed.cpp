#include "StatusLed.h"

void StatusLed::Initialise()
{
    pinMode(PIN_R, OUTPUT);
    pinMode(PIN_G, OUTPUT);
    pinMode(PIN_B, OUTPUT);
    SetRaw(false, false, false);
}

void StatusLed::SetRaw(bool r, bool g, bool b) const
{
    // active-low: HIGH = off, LOW = on
    digitalWrite(PIN_R, r ? LOW : HIGH);
    digitalWrite(PIN_G, g ? LOW : HIGH);
    digitalWrite(PIN_B, b ? LOW : HIGH);
}

void StatusLed::ApplyColor(bool on) const
{
    if (!on) {
        SetRaw(false, false, false);
        return;
    }

    switch (currentColor) {
        case Color::Red:   SetRaw(true, false, false); break;
        case Color::Green: SetRaw(false, true, false); break;
        case Color::Blue:  SetRaw(false, false, true); break;
        case Color::White: SetRaw(true, true, true); break;
    }
}

void StatusLed::StartBlink(Color color, int times)
{
    // an in-progress emergency (red) sequence can't be interrupted by a lower-priority blink
    if (blinksRemaining > 0 && currentColor == Color::Red && color != Color::Red)
        return;

    currentColor = color;
    blinksRemaining = times;
    ledOn = false;
    lastToggle = millis();
    ApplyColor(false);
}

void StatusLed::Update()
{
    if (blinksRemaining <= 0) return;
    if (millis() - lastToggle < BLINK_INTERVAL_MS) return;

    lastToggle = millis();
    ledOn = !ledOn;
    ApplyColor(ledOn);

    if (!ledOn) // completed one full on->off blink
        blinksRemaining--;
}
