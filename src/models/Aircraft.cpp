#include "models/Aircraft.h"

namespace JsonParser {
    template<>
    Aircraft Parse<Aircraft>(const JsonVariant& state) {
        Aircraft a;

        a.icao24 = state[0].isNull() ? "" : state[0].as<String>();
        a.callsign = state[1].isNull() ? "" : state[1].as<String>();
        a.callsign.trim(); // OpenSky pads the callsign to 8 chars with spaces, same as the ADS-B v2 feeds
        a.originCountry = state[2].isNull() ? "" : state[2].as<String>();
        a.timePosition = state[3].isNull() ? 0 : state[3].as<long>();
        a.lastContact = state[4].isNull() ? 0 : state[4].as<long>();
        a.longitude = state[5].isNull() ? 0.0f : state[5].as<float>();
        a.latitude = state[6].isNull() ? 0.0f : state[6].as<float>();
        a.baroAltitude = state[7].isNull() ? 0.0f : state[7].as<float>();
        a.onGround = state[8].as<bool>();
        a.velocity = state[9].isNull() ? 0.0f : state[9].as<float>();
        a.trueTrack = state[10].isNull() ? 0.0f : state[10].as<float>();
        a.verticalRate = state[11].isNull() ? 0.0f : state[11].as<float>();
        // state[12] = sensors, skipped
        a.geoAltitude = state[13].isNull() ? 0.0f : state[13].as<float>();
        a.squawk = state[14].isNull() ? "" : state[14].as<String>();
        a.spi = state[15].isNull() ? false : state[15].as<bool>();
        a.positionSource = state[16].isNull() ? 0 : state[16].as<int>();
        a.category = state[17].isNull() ? "" : String(state[17].as<int>());
        a.military = false; // OpenSky /states/all does not expose a military flag

        return a;
    }

}

Aircraft ParseAdsbV2Aircraft(const JsonVariant& obj)
{
    constexpr float FEET_TO_METRES = 0.3048f;
    constexpr float KNOTS_TO_MPS = 0.514444f;
    constexpr float FPM_TO_MPS = 0.00508f; // feet/minute -> metres/second

    Aircraft a;

    a.icao24 = obj["hex"].isNull() ? "" : obj["hex"].as<String>();
    a.callsign = obj["flight"].isNull() ? "" : obj["flight"].as<String>();
    a.callsign.trim(); // the feed pads flight to 8 chars with spaces
    a.originCountry = ""; // not provided by this format

    // the format gives "seen_pos" (seconds since the position was last updated) rather than
    // absolute timestamps; encode it the same way TrackedAircraft::PredictPosition() expects
    // (dataAgeOnArrival = lastContact - timePosition)
    a.timePosition = 0;
    a.lastContact = obj["seen_pos"].isNull() ? 0 : (long)obj["seen_pos"].as<float>();

    a.longitude = obj["lon"].isNull() ? 0.0f : obj["lon"].as<float>();
    a.latitude = obj["lat"].isNull() ? 0.0f : obj["lat"].as<float>();

    // alt_baro is either a number (feet) or the literal string "ground"
    JsonVariant altBaro = obj["alt_baro"];
    a.onGround = altBaro.is<const char*>();
    a.baroAltitude = a.onGround ? 0.0f : (altBaro.isNull() ? 0.0f : altBaro.as<float>() * FEET_TO_METRES);

    a.velocity = obj["gs"].isNull() ? 0.0f : obj["gs"].as<float>() * KNOTS_TO_MPS;
    a.trueTrack = obj["track"].isNull() ? 0.0f : obj["track"].as<float>();
    a.verticalRate = obj["baro_rate"].isNull() ? 0.0f : obj["baro_rate"].as<float>() * FPM_TO_MPS;
    a.geoAltitude = obj["alt_geom"].isNull() ? 0.0f : obj["alt_geom"].as<float>() * FEET_TO_METRES;
    a.squawk = obj["squawk"].isNull() ? "" : obj["squawk"].as<String>();
    a.spi = obj["spi"].isNull() ? false : (obj["spi"].as<int>() != 0);

    const String type = obj["type"].isNull() ? "" : obj["type"].as<String>();
    a.positionSource = type.indexOf("mlat") >= 0 ? 2 : (type.indexOf("tisb") >= 0 ? 3 : 0);

    a.category = obj["category"].isNull() ? "" : obj["category"].as<String>();

    // dbFlags is a readsb/tar1090 bitmask: bit 0 (value 1) = military, 2=interesting, 4=PIA, 8=LADD
    a.military = obj["dbFlags"].isNull() ? false : (obj["dbFlags"].as<int>() & 1) != 0;

    return a;
}