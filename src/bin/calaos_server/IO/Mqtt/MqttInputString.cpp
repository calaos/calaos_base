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

#include "MqttInputString.h"
#include "IOFactory.h"

using namespace Calaos;

REGISTER_IO(MqttInputString)

MqttInputString::MqttInputString(Params &p):
    MqttIOBase(p, "MqttInputString", _("String value read from a mqtt broker"))
{
    retainedEventsDoc(ioDoc);
    quietStateSync = !retainedEvents();

    subscribeTopicSub([this]()
    {
        cDebugDom("mqtt") << "Read Value";
        readValue();
    });

    cInfoDom("input") << "MqttInputString::MqttInputString()";
}

void MqttInputString::readValue()
{
    bool err;
    string v = ctrl->getValue(get_params(), err, "topic_sub");
    if (!err && v != value)
    {
        value = v;
        if (learningState)
            setValueKnown();
        else
            emitChange();
    }
}
