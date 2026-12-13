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
#ifndef __MQTT_OUTPUT_LIGHT_DIMMER_H__
#define __MQTT_OUTPUT_LIGHT_DIMMER_H__

#include "OutputLightDimmer.h"
#include "MqttIOBase.h"

namespace Calaos
{

class MqttOutputLightDimmer : public MqttIOBase<OutputLightDimmer>
{
protected:
    // Last level read from the device, -1 before the first message
    int reported = -1;

    void readValue();
    // Dimmer level 0-100 from the last message; ok=false when it carries nothing usable
    int readLevel(bool &ok);
    virtual bool set_value_real(int val) override;
    virtual bool set_on_real() override;
    virtual bool set_off_real() override;
    virtual bool set_ct_real(int kelvin) override;

public:
    MqttOutputLightDimmer(Params &p);
    double convertValue(const Params &params, string direction, double dvalue);
};

}

#endif // __MQTT_OUTPUT_LIGHT_DIMMER_H__
