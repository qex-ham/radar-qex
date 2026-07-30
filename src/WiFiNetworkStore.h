#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>
#include <vector>

// Remembers the WiFi networks this device has successfully connected to, so moving between places
// (home, work, back home) never means typing a password again.
//
// The list lives in NVS, NOT on the SD card, for two reasons. The card shares its SPI bus with the
// display and is only reachable in a short window at boot, before tft.init() - so learning a new
// network while the radar is running could not be saved without staging it and restarting the
// device, which is exactly the moment you least want a restart. And a card is removable: plaintext
// passwords on it would leave with anyone who pops it out. Encrypting them would be theatre, since
// the key would sit in a firmware that is published publicly.
//
// Order IS recency: index 0 is the network used most recently. That keeps a timestamp (and a clock,
// which isn't running this early in boot) out of the picture entirely.
class WiFiNetworkStore
{
public:
    struct Network {
        String ssid;
        String password;
    };

    // Capped on purpose. Not for space - a network costs ~130 bytes and NVS has kilobytes free -
    // but because an unbounded list is a slow leak that would eventually fail, and it would fail at
    // the worst possible moment: away from home, unable to connect to anything. When the list is
    // full the least recently used network drops off, which is the one you'd miss least.
    static constexpr size_t MAX_NETWORKS = 10;

    void Load();

    // Moves ssid to the front, adding it if it's new and evicting the oldest if the list is full.
    // Writes to NVS only if something actually changed - booting twice in the same place is free.
    void Remember(const String& ssid, const String& password);
    bool Forget(const String& ssid);

    // Drops every remembered network at once. Exists for the on-screen WiFi reset: wm.resetSettings()
    // clears only the credential the captive portal wrote, so without this the device finds this list
    // intact on the next boot and reconnects instead of coming up in setup mode. Opt-in behind the
    // dialog's checkbox - see DrawWifiResetDialog().
    void ForgetAll();

    [[nodiscard]] const std::vector<Network>& Networks() const { return networks; }
    [[nodiscard]] bool IsEmpty() const { return networks.empty(); }

private:
    std::vector<Network> networks; // most recently used first

    void Save() const; // serialises the whole list into a single NVS blob
};
