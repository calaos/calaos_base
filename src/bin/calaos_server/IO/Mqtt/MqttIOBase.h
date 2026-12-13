/******************************************************************************
 **  Copyright (c) 2006-2026, Calaos. All Rights Reserved.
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
#ifndef __MQTT_IO_BASE_H__
#define __MQTT_IO_BASE_H__

#include <functional>
#include <vector>

#include "ThinIo.h"
#include "MqttCtrl.h"
#include "MqttBrokersList.h"

namespace Calaos
{

//Shared constructor plumbing for the thin Mqtt IO subclasses.
//Every Mqtt IO documents itself the same way (friendly name, description,
//MqttCtrl::commonDoc) and resolves its MqttCtrl from the brokers list.
//
//The subclass constructor must finish its setup by calling
//subscribeTopicSub() (or subscribeStatusTopics() when the topic_sub
//subscription is conditional, see MqttOutputShutter): the callback is only
//invoked later from the event loop, never re-entrantly, so capturing `this`
//from the constructor body is safe once the object members are initialized.
//The subscriptions die with the IO, so a destroyed IO is never called.
//
//T3.10: the friendlyName/description preamble now comes from the shared
//ThinIo template (IO/ThinIo.h); only the Mqtt-specific part stays here.
template<typename IoBaseT>
class MqttIOBase : public ThinIo<IoBaseT>
{
protected:
    MqttCtrl *ctrl;

    MqttIOBase(Params &p, const char *friendlyName, const string &description):
        ThinIo<IoBaseT>(p, friendlyName, description)
    {
        MqttCtrl::commonDoc(this->ioDoc);

        ctrl = MqttBrokersList::Instance().get_ctrl(this->get_params());
    }

    //Subscribe to topic_sub and to the special status topics
    //(battery, online, ...)
    void subscribeTopicSub(std::function<void()> onMessage)
    {
        subscriptions.push_back(ctrl->subscribeTopic(this->get_param("topic_sub"),
                                                     [onMessage](string, string)
                                                     {
            onMessage();
        }));
        subscribeStatusTopics();
    }

    enum class DeviceState
    {
        Unknown,
        On,
        Off
    };

    //On/off state of the last message, read with path_state/on_value/off_value
    DeviceState readDeviceState()
    {
        const Params &params = this->get_params();
        if (!params.Exists("path_state"))
            return DeviceState::Unknown;

        bool err;
        const string st = ctrl->getValue(params, err, "topic_sub", "path_state");
        if (err)
            return DeviceState::Unknown;

        if (st == (params.Exists("off_value") ? params.get_param_const("off_value") : "OFF"))
            return DeviceState::Off;
        if (st == (params.Exists("on_value") ? params.get_param_const("on_value") : "ON"))
            return DeviceState::On;
        return DeviceState::Unknown;
    }

    //false when the param is absent, so the caller can fall back (the RGB sends
    //a black color when data_off is not configured)
    bool publishDataParam(const char *param)
    {
        if (!this->get_params().Exists(param))
            return false;
        ctrl->publishTopic(this->get_param("topic_pub"), this->get_param(param));
        return true;
    }

    void subscribeStatusTopics()
    {
        for (auto &s: ctrl->subscribeStatusTopics(this))
            subscriptions.push_back(std::move(s));
    }

private:
    std::vector<MqttCtrl::Subscription> subscriptions;
};

}

#endif // __MQTT_IO_BASE_H__
