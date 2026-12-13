/******************************************************************************
 **  Copyright (c) 2006-2025, Calaos. All Rights Reserved.
 **
 **  This file is part of Calaos.
 **
 **  Calaos is free software; you can redistribute it and/or modify
 **  it under the terms of the GNU General Public License as published by
 **  the Free Software Foundation; either version 3 of the License, or
 **  (at your option) any later version.
 **
 **  Calaos is distributed in the hope that it will be useful,
 **  but WITHOUT ANY WARRANTY; without even the implied warranty of
 **  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 **  GNU General Public License for more details.
 **
 **  You should have received a copy of the GNU General Public License
 **  along with Foobar; if not, write to the Free Software
 **  Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
 **
 ******************************************************************************/
#ifndef S_ColorTempSupport_H
#define S_ColorTempSupport_H

#include "Utils.h"
#include <algorithm>

namespace Calaos
{

//Colour temperature state shared by the dimmer and RGB lights. Header only:
//every test program that links a light object would otherwise need one more.
class ColorTempSupport
{
public:
    static constexpr int WarmKelvin = 2700;
    static constexpr int NeutralKelvin = 4000;
    static constexpr int ColdKelvin = 6500;

    virtual ~ColorTempSupport() = default;

    bool hasColorTemp() const { return ctEnabled; }
    int getColorTemp() const { return ctKelvin; }
    bool isColorTempKnown() const { return ctKnown; }
    int getColorTempMin() const { return ctMin; }
    int getColorTempMax() const { return ctMax; }
    bool isColorTempMode() const { return ctMode; }

    //Empty when the light has no colour temperature, so callers can merge it
    //unconditionally and IOs without one keep their exact bytes.
    //No named local on purpose: gcov charges its unwind cleanup to the closing
    //brace, a line no test can reach.
    Json colorTempJson() const
    {
        if (!ctEnabled)
            return Json::object();
        const char *mode = ctMode ? "temp" : "color";
        if (!ctKnown)
            return { { "color_temp_min", ctMin }, { "color_temp_max", ctMax }, { "color_mode", mode } };
        return { { "color_temp", ctKelvin },
                 { "color_temp_min", ctMin },
                 { "color_temp_max", ctMax },
                 { "color_mode", mode } };
    }

    //Accepts a kelvin integer or a preset name
    static bool parseColorTempCommand(const string &arg, int &kelvin)
    {
        string a = Utils::trim(arg);
        if (a == "warm")
            kelvin = WarmKelvin;
        else if (a == "neutral")
            kelvin = NeutralKelvin;
        else if (a == "cold")
            kelvin = ColdKelvin;
        else if (!a.empty() && a.find_first_not_of("0123456789") == string::npos && a.size() < 7)
            kelvin = std::stoi(a);
        else
            return false;
        return true;
    }

protected:
    void enableColorTemp(int minKelvin, int maxKelvin, bool tempModeOnly)
    {
        ctEnabled = true;
        ctMin = std::min(minKelvin, maxKelvin);
        ctMax = std::max(minKelvin, maxKelvin);
        if (tempModeOnly)
            ctMode = true;
    }

    int clampColorTemp(int kelvin) const { return std::clamp(kelvin, ctMin, ctMax); }

    //Both return whether the observable state changed
    bool updateColorTemp(int kelvin)
    {
        if (ctKnown && ctKelvin == kelvin)
            return false;
        ctKnown = true;
        ctKelvin = kelvin;
        return true;
    }

    bool updateColorMode(bool tempMode)
    {
        if (ctMode == tempMode)
            return false;
        ctMode = tempMode;
        return true;
    }

private:
    bool ctEnabled = false;
    bool ctKnown = false;
    bool ctMode = false;
    int ctKelvin = 0;
    int ctMin = 0;
    int ctMax = 0;
};

} //namespace Calaos

#endif
