#include "WiFiNetworkStore.h"

#include <Preferences.h>

namespace {
    constexpr const char* NVS_NAMESPACE = "wifinets";
    constexpr const char* NVS_KEY = "list";
}

void WiFiNetworkStore::Load()
{
    networks.clear();

    Preferences prefs;
    prefs.begin(NVS_NAMESPACE, true); // read-only
    const String raw = prefs.getString(NVS_KEY, "");
    prefs.end();

    if (raw.isEmpty()) return;

    JsonDocument doc;
    if (deserializeJson(doc, raw) != DeserializationError::Ok) {
        Serial.println("[WARN] Saved WiFi network list could not be parsed; starting a fresh one.");
        return;
    }

    for (JsonObjectConst entry : doc.as<JsonArrayConst>()) {
        const String ssid = entry["s"] | "";
        if (ssid.isEmpty()) continue;

        networks.push_back({ ssid, String(entry["p"] | "") });
        if (networks.size() >= MAX_NETWORKS) break;
    }

    Serial.println("[WiFiNetworkStore] " + String(networks.size()) + " saved network(s), most recent first.");
}

void WiFiNetworkStore::Remember(const String& ssid, const String& password)
{
    if (ssid.isEmpty()) return;

    // Already at the front with the same password? Then this boot connected to the same network as
    // the last one, nothing has changed, and there is no reason to spend an NVS write on it.
    if (!networks.empty() && networks[0].ssid == ssid && networks[0].password == password)
        return;

    for (auto it = networks.begin(); it != networks.end(); ++it) {
        if (it->ssid == ssid) {
            networks.erase(it); // re-inserted at the front below, which is what makes order == recency
            break;
        }
    }

    networks.insert(networks.begin(), { ssid, password });

    if (networks.size() > MAX_NETWORKS)
        networks.resize(MAX_NETWORKS); // the tail is the least recently used - the one you'd miss least

    Save();
    Serial.println("[WiFiNetworkStore] Remembered '" + ssid + "' (" + String(networks.size()) + " saved).");
}

bool WiFiNetworkStore::Forget(const String& ssid)
{
    for (auto it = networks.begin(); it != networks.end(); ++it) {
        if (it->ssid == ssid) {
            networks.erase(it);
            Save();
            Serial.println("[WiFiNetworkStore] Forgot '" + ssid + "'.");
            return true;
        }
    }
    return false;
}

void WiFiNetworkStore::ForgetAll()
{
    networks.clear();

    // Removes the blob instead of saving an empty "[]". Load() can't tell the two apart - a missing
    // key and an empty list both leave the vector empty - and dropping the entry means the passwords
    // stop existing in flash rather than being overwritten in place.
    Preferences prefs;
    prefs.begin(NVS_NAMESPACE, false);
    prefs.remove(NVS_KEY);
    prefs.end();

    Serial.println("[WiFiNetworkStore] Forgot every saved network.");
}

void WiFiNetworkStore::Save() const
{
    // One blob, not a key per field. NVS is a log-structured store: rewriting many separate keys
    // churns its pages and wears the flash, whereas a single blob is replaced atomically.
    JsonDocument doc;
    JsonArray list = doc.to<JsonArray>();
    for (const Network& network : networks) {
        JsonObject entry = list.add<JsonObject>();
        entry["s"] = network.ssid;
        entry["p"] = network.password;
    }

    String serialised;
    serializeJson(doc, serialised);

    Preferences prefs;
    prefs.begin(NVS_NAMESPACE, false);
    prefs.putString(NVS_KEY, serialised);
    prefs.end();
}
