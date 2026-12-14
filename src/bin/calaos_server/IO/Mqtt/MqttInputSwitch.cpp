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
#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "MqttInputSwitch.h"
#include "IOFactory.h"

using namespace Calaos;

REGISTER_IO(MqttInputSwitch)

MqttInputSwitch::MqttInputSwitch(Params &p):
    MqttIOBase(p, "MqttInputSwitch", _("Switch value read from a mqtt broker"))
{
    ioDoc->paramAdd("on_value", _("Value to interpret as ON value"), IODoc::TYPE_STRING, true);
    ioDoc->paramAdd("off_value", _("Value to interpret as OFF value"), IODoc::TYPE_STRING, true);

    retainedEventsDoc(ioDoc);
    quietStateSync = !retainedEvents();

    cDebugDom("mqtt") << "register on topic : " << get_param("topic_sub");
    subscribeTopicSub([this]()
    {
        cDebugDom("mqtt") << "New value on topic " << get_param("topic_sub");
        if (learningState)
        {
            //The first state is told even when it equals the default: it makes the value known
            const bool v = readValue();
            if (v != value || !hasValue())
            {
                value = v;
                EmitSignalIO();
            }
        }
        else
            hasChanged();
    });

    cInfoDom("input") << "MqttInputSwitch::MqttInputSwitch()";
}

bool MqttInputSwitch::readValue()
{
    bool err;
    string sv = ctrl->getValue(get_params(), err, "topic_sub");

    if (err)
        return false;

    cDebugDom("mqtt") << "Read value " << sv;

    if (sv == get_param("on_value"))
    {
        cDebugDom("mqtt") << "TRUE : " << get_param("on_value");
        return true;
    }
    else if (sv == get_param("off_value"))
    {
        cDebugDom("mqtt") << "FALSE : " << get_param("off_value");
        return false;
    }

    return false;
}
