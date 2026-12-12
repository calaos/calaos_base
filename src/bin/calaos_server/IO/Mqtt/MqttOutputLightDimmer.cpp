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
#include "MqttOutputLightDimmer.h"
#include "IOFactory.h"
#include <ExpressionEvaluator.h>
#include <algorithm>
#include <cmath>

using namespace Calaos;

REGISTER_IO(MqttOutputLightDimmer)

MqttOutputLightDimmer::MqttOutputLightDimmer(Params &p):
    MqttIOBase(p, "MqttOutputLightDimmer", _("Control lights through mqtt broker"))
{
    // We use real state for this IO: only emit change when the value really changes
    useRealState = true;

    ioDoc->paramAdd("data", _("The data sent when publishing to topic. The __##VALUE##__ contained in data is substituted "
                              "with the state (integer value) to be sent."),
                    IODoc::TYPE_STRING, true);
    ioDoc->paramAdd("in_expr", _("Use a mathematical expression to convert the raw value into a percent between 0 and 100. The variable `x` is replaced with the raw value. For example, if you want to convert a brightness of 0-254 to a percentage, you can use `x / 2.54`."),
                 IODoc::TYPE_STRING, false);
    ioDoc->paramAdd("out_expr", _("Use a mathematical expression to convert the value of the percentage into a raw value. The variable `x` is replaced with the percent value. For example, if you want to convert a percent value of 0-100 to a brightness of 0-254, you can use `x * 2.54`."),
                 IODoc::TYPE_STRING, false);

    ioDoc->paramAdd("path_state", _("Path of the on/off state in the received message (for example `state` with zigbee2mqtt). "
                                    "When the state is `off_value` the dimmer is at 0, whatever the brightness reported."),
                    IODoc::TYPE_STRING, false);
    ioDoc->paramAdd("on_value", _("Value of the state read with `path_state` that means ON. Default: ON"), IODoc::TYPE_STRING, false);
    ioDoc->paramAdd("off_value", _("Value of the state read with `path_state` that means OFF. Default: OFF"), IODoc::TYPE_STRING, false);
    ioDoc->paramAdd("data_on", _("Payload published to switch the light on, for example {\"state\": \"ON\"}. "
                                 "Without it, the last brightness is published."),
                    IODoc::TYPE_STRING, false);
    ioDoc->paramAdd("data_off", _("Payload published to switch the light off, for example {\"state\": \"OFF\"}. "
                                  "Without it, a brightness of 0 is published."),
                    IODoc::TYPE_STRING, false);

    subscribeTopicSub([this]() { readValue(); });

    cInfoDom("output") << "MqttOutputLightDimmer::MqttOutputLightDimmer()";
}

double MqttOutputLightDimmer::convertValue(const Params &params, string direction, double dvalue)
{
    string expr = direction + "_expr";

    if (params.Exists(expr) &&
        ExpressionEvaluator::isExpressionValid(params[expr]))
    {
        bool failed = false;
        double v = ExpressionEvaluator::calculateExpression(params[expr], dvalue, failed);
        if (failed)
        {
            cWarningDom("mqtt") << "Failed to calculate expression: " << params[expr];
            return dvalue; // Return original value on failure
        }

        cDebugDom("mqtt") << "Calculated value from expression (" << dvalue << "): " << v;
        return v;
    }

    return dvalue; // Return original value on failure
}

int MqttOutputLightDimmer::readLevel(bool &ok)
{
    ok = false;
    const Params &params = get_params();
    bool err;

    auto paramOr = [&](const string &k, const string &def)
    {
        return params.Exists(k) ? params.get_param_const(k) : def;
    };

    bool stateOn = false;
    if (params.Exists("path_state"))
    {
        const string state = ctrl->getValue(params, err, "topic_sub", "path_state");
        if (!err && state == paramOr("off_value", "OFF"))
        {
            // The brightness a device keeps while off must not make it look lit
            ok = true;
            return 0;
        }
        stateOn = !err && state == paramOr("on_value", "ON");
    }

    const double raw = ctrl->getValueDouble(params, err);
    if (err)
    {
        // ON without a brightness (an external switch-on): the light is lit, at its last level
        if (!stateOn)
            return 0;
        ok = true;
        return value > 0 ? value : std::max(1, old_value);
    }

    const double pct = convertValue(params, "in", raw);
    if (!std::isfinite(pct))
        return 0;

    int level = (int)std::lround(std::clamp(pct, 0.0, 100.0));

    // A device reporting ON is lit, even if its brightness rounds to 0
    if (stateOn && level < 1)
        level = 1;

    ok = true;
    return level;
}

void MqttOutputLightDimmer::readValue()
{
    bool ok;
    const int level = readLevel(ok);

    if (!ok)
        return;

    // value is also set optimistically by our own commands, so the device's echo of the
    // same level must still be announced once: compare with the last level it reported too.
    if (level == reported && level == value)
        return;

    reported = level;
    value = level;
    if (level > 0 && get_params().Exists("path_state"))
        old_value = level;

    EmitSignalIO();
    emitChange();
}

bool MqttOutputLightDimmer::set_on_real()
{
    if (!get_params().Exists("data_on"))
        return MqttIOBase<OutputLightDimmer>::set_on_real();

    // The device restores its own last brightness on a bare ON
    value = old_value;
    ctrl->publishTopic(get_param("topic_pub"), get_param("data_on"));
    return true;
}

bool MqttOutputLightDimmer::set_off_real()
{
    if (!get_params().Exists("data_off"))
        return MqttIOBase<OutputLightDimmer>::set_off_real();

    old_value = value;
    value = 0;
    ctrl->publishTopic(get_param("topic_pub"), get_param("data_off"));
    return true;
}

bool MqttOutputLightDimmer::set_value_real(int val)
{
    val = convertValue(get_params(), "out", val);
    ctrl->setValueInt(get_params(), val);
    return true;
}
