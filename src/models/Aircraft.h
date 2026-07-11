#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>
#include <vector>

#include "JsonParser.h"

// Unified aircraft model. Populated either from OpenSky's /states/all positional array
// (JsonParser::Parse<Aircraft>) or from adsb.lol's named-field JSON (ParseAdsbLolAircraft).
// All units are normalised to metric (metres, m/s) regardless of source.
struct Aircraft {
    String icao24;          // unique ICAO 24-bit transponder address
    String callsign;        // flight callsign, may be blank
    String originCountry;   // country inferred from ICAO address; blank on adsb.lol (not provided)
    long   timePosition;    // unix timestamp of last position update (OpenSky only, 0 otherwise)
    long   lastContact;     // unix timestamp of last message received from transponder
    float  longitude;       // WGS-84 longitude in decimal degrees
    float  latitude;        // WGS-84 latitude in decimal degrees
    float  baroAltitude;    // barometric altitude in metres
    bool   onGround;        // true if surface position report
    float  velocity;        // ground speed in m/s
    float  trueTrack;       // heading in degrees clockwise from north
    float  verticalRate;    // climb/descent rate in m/s (positive = climbing)
    float  geoAltitude;     // geometric altitude in metres
    String squawk;          // transponder squawk code
    bool   spi;             // special purpose indicator flag
    int    positionSource;  // 0=ADS-B, 1=ASTERIX, 2=MLAT, 3=FLARM (best-effort on adsb.lol)
    String category;        // aircraft category: OpenSky gives a number ("3"), adsb.lol a code ("A5")
    bool   military;        // military aircraft flag; only adsb.lol reports it (dbFlags bit 0), false on OpenSky
};

namespace JsonParser {

    template<>
    Aircraft Parse<Aircraft>(const JsonVariant& state); // OpenSky positional array

}

Aircraft ParseAdsbLolAircraft(const JsonVariant& obj); // adsb.lol named-field object