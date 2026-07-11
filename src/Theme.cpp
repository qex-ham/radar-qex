#include "Theme.h"

namespace Theme {

    Palette active = Palette::Green; // the look the device shipped with, and the fallback for an unset/unknown value

    void Initialise(const String& stored)
    {
        active = stored == "red" ? Palette::Red : Palette::Green;
    }

}
