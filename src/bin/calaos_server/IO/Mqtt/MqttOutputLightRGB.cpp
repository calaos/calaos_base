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
#include "MqttOutputLightRGB.h"
#include "IOFactory.h"

using namespace Calaos;

REGISTER_IO(MqttOutputLightRGB)

MqttOutputLightRGB::MqttOutputLightRGB(Params &p):
    MqttIOBase(p, "MqttOutputLightRGB", _("Control RGB lights through mqtt broker"))
{
    //Without path_state the payload has no on/off: OFF is inferred from a
    //black color (see stateFromColor()).
    useRealState = true;

    ioDoc->paramAdd("data", _("The data sent when publishing color to topic. The __##VALUE_R##__  __##VALUE_G##__  __##VALUE_B##__ or __##VALUE_HEX##__ or __##VALUE_X##__ __##VALUE_Y##__ __##VALUE_BRIGHTNESS##__ contained in data is substituted "
                              "with the color (integer value or #RRGGBB string value) to be sent."),
                    IODoc::TYPE_STRING, true);
    ioDoc->paramAdd("path_x", _("The path where to found the X (X/Y Color space) value in the mqtt payload. If payload if JSON, informations will be extracted depending on the path. for example color/x, try to read the x value from the color object."), IODoc::TYPE_STRING, true);
    ioDoc->paramAdd("path_y", _("The path where to found the Y (X/Y Color space) value in the mqtt payload. If payload if JSON, informations will be extracted depending on the path. for example color/y, try to read the y value from the color object."), IODoc::TYPE_STRING, true);
    ioDoc->paramAdd("path_brightness", _("The path where to found the brightness value in the mqtt payload. If payload if JSON, informations will be extracted depending on the path. for example 'brightness'"), IODoc::TYPE_STRING, true);

    ioDoc->paramAdd("path_state", _("Path of the on/off state in the received message (for example `state` with zigbee2mqtt). "
                                    "When the state is `off_value` the light is off, whatever the color reported."),
                    IODoc::TYPE_STRING, false);
    ioDoc->paramAdd("on_value", _("Value of the state read with `path_state` that means ON. Default: ON"), IODoc::TYPE_STRING, false);
    ioDoc->paramAdd("off_value", _("Value of the state read with `path_state` that means OFF. Default: OFF"), IODoc::TYPE_STRING, false);
    ioDoc->paramAdd("data_on", _("Payload published to switch the light on, for example {\"state\": \"ON\"}. "
                                 "Published before the color when the light goes from off to on."),
                    IODoc::TYPE_STRING, false);
    ioDoc->paramAdd("data_off", _("Payload published to switch the light off, for example {\"state\": \"OFF\"}. "
                                  "Without it, a black color is published."),
                    IODoc::TYPE_STRING, false);

    MqttCtrl::colorTempDoc(ioDoc);
    ioDoc->paramAdd("path_color_mode", _("Path of the color mode in the received message. With zigbee2mqtt, "
                                         "`color_temp` means the light shows a white temperature, `hs` or `xy` a color. Default: color_mode"),
                    IODoc::TYPE_STRING, false, "color_mode");

    if (p.Exists("path_color_temp"))
    {
        int minK, maxK;
        MqttCtrl::colorTempRange(p, minK, maxK);
        enableColorTemp(minK, maxK, false);
    }

    if (p.Exists("path_color_temp") && !p.Exists("path_state"))
        cWarningDom("mqtt") << p["id"] << ": no path_state, a white colour temperature cannot tell on from off";

    quietStateSync = true;
    stateRequestDoc(ioDoc);
    requestStateOnConnect();
    subscribeTopicSub([this]() { readValue(); });

    cInfoDom("output") << "MqttOutputLightRGB::MqttOutputLightRGB()";
}

void MqttOutputLightRGB::report(const ColorValue &c, bool s)
{
    const bool differsFromCurrent = s != state || c != color;
    const bool differsFromReported = !hasReported || s != reportedState || c != reportedColor;

    hasReported = true;
    reportedState = s;
    reportedColor = c;

    stateUpdated(c, s);

    //stateUpdated() announces only a change from the optimistic value
    if (!differsFromCurrent && differsFromReported)
        emitChange();
}

bool MqttOutputLightRGB::readColorTemp()
{
    if (!hasColorTemp())
        return false;

    const Params &params = get_params();
    bool changed = false;
    bool err;
    int kelvin = ctrl->getValueColorTemp(params, err);
    if (!err)
        changed |= updateColorTemp(kelvin);

    MqttCtrl::ColorMode mode = ctrl->getValueColorMode(params);
    if (mode != MqttCtrl::ColorMode::Unknown)
        changed |= updateColorMode(mode == MqttCtrl::ColorMode::Temp);

    return changed;
}

void MqttOutputLightRGB::reportWithColorTemp(const ColorValue &c, bool s, bool ctChanged)
{
    //In temp mode the x/y of the payload is only an approximation of the white
    ColorValue shown = c;
    if (s && isColorTempMode() && isColorTempKnown())
        shown = ColorValue::fromKelvin(getColorTemp());

    const bool emits = s != state || shown != color || !hasReported || s != reportedState || shown != reportedColor;
    report(shown, s);

    //stateUpdated() already emitted the signal: a second one would run the
    //rules of a learnt state
    if (ctChanged && !emits)
        emitChange();
}

void MqttOutputLightRGB::readValue()
{
    const Params &params = get_params();
    bool err;

    const DeviceState st = readDeviceState();
    const bool ctChanged = readColorTemp();

    if (st == DeviceState::Off)
    {
        //A device keeps its color while off: it must not make it look lit
        deviceOn = false;
        reportWithColorTemp(color, false, ctChanged);
        return;
    }

    if (st == DeviceState::On)
    {
        //A message without a usable color keeps the last known one
        ColorValue c = ctrl->getValueColor(params, err);
        auto [newColor, newState] = stateFromState(err ? color : c, color);
        deviceOn = true;
        reportWithColorTemp(newColor, newState, ctChanged);
        return;
    }

    ColorValue c = ctrl->getValueColor(params, err);

    if (err)
        return;

    auto [newColor, newState] = stateFromColor(c, color);
    deviceOn = newState;
    reportWithColorTemp(newColor, newState, ctChanged);
}

void MqttOutputLightRGB::setColorReal(const ColorValue &c, bool _state)
{
    cDebugDom("mqtt") << "Set value to " << c.toString() << " state " << _state;

    const Params &params = get_params();

    if (!_state) //turn light off directly
    {
        deviceOn = false;
        if (!publishDataParam("data_off"))
            ctrl->setValueColor(params, ColorValue(0, 0, 0));
        return;
    }

    if (!deviceOn)
        publishDataParam("data_on");
    deviceOn = true;
    ctrl->setValueColor(params, c);
}

bool MqttOutputLightRGB::set_ct_real(int kelvin)
{
    //A white temperature lights the lamp, it is never sent with a color
    if (!deviceOn)
        publishDataParam("data_on");
    deviceOn = true;
    ctrl->setValueColorTemp(get_params(), kelvin);
    return true;
}
