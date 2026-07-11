#pragma once

// Detects the microSD card on the CYD's SD slot (CS = GPIO5, shares the VSPI bus wiring
// with the display) so other components can decide whether SD-backed storage is usable.
class SdCardManager {
public:
    void Initialise();
    void End();
    [[nodiscard]] bool IsAvailable() const { return available; }

private:
    bool available = false;
};
