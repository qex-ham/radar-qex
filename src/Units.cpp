#include "Units.h"

namespace
{
    Units::System active = Units::System::Metric;

    // Exact definitions, not approximations: the nautical mile and the international foot are both
    // defined in whole metres, and the knot is one nautical mile per hour.
    constexpr float MPS_TO_KMH = 3.6f;
    constexpr float MPS_TO_KNOTS = 3600.0f / 1852.0f;   // 1852 m in a nautical mile
    constexpr float METRES_TO_FEET = 1.0f / 0.3048f;
    constexpr float MPS_TO_FEET_PER_MIN = 60.0f / 0.3048f;
    constexpr float KM_TO_NAUTICAL_MILES = 1.0f / 1.852f;
    constexpr float KMH_TO_KNOTS = 1.0f / 1.852f;

    bool Aviation() { return active == Units::System::Aviation; }
}

void Units::Initialise(const String& stored)
{
    active = (stored == "aviation") ? System::Aviation : System::Metric;
}

Units::System Units::Active()
{
    return active;
}

String Units::Speed(float metresPerSecond, const char* separator)
{
    if (Aviation())
        return String((int)roundf(metresPerSecond * MPS_TO_KNOTS)) + separator + "kt";
    return String(metresPerSecond * MPS_TO_KMH) + separator + "km/h";
}

String Units::Altitude(float metres, const char* separator)
{
    if (Aviation())
        return String((int)roundf(metres * METRES_TO_FEET)) + separator + "ft";
    return String(metres) + separator + "m";
}

String Units::VerticalRate(float metresPerSecond, const char* separator)
{
    if (Aviation())
        return String((int)roundf(metresPerSecond * MPS_TO_FEET_PER_MIN)) + separator + "ft/min";
    return String(metresPerSecond) + separator + "m/s";
}

String Units::Distance(float kilometres, const char* separator)
{
    // One decimal in both systems: these label the radar's range rings, where the useful precision
    // is the same either way and the digits have to fit beside the crosshair.
    if (Aviation())
        return String(kilometres * KM_TO_NAUTICAL_MILES, 1) + separator + "NM";
    return String(kilometres, 1) + separator + "km";
}

String Units::WindSpeed(float kilometresPerHour, const char* separator)
{
    // Already whole numbers in both systems - this shares the footer row with the temperature and
    // there is no room for decimals. Knots because that is what a METAR reports.
    if (Aviation())
        return String((int)roundf(kilometresPerHour * KMH_TO_KNOTS)) + separator + "kt";
    return String((int)roundf(kilometresPerHour)) + separator + "km/h";
}
