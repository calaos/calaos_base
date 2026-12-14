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

/*
 * State learnt at startup over MQTT: a retained message replayed by the broker
 * on an event input updates the value without firing rules, and a light with
 * `topic_get` asks the device for its state on every broker connection, the
 * reply updating the state without firing rules either.
 *
 * Same stand-in sidecar as core/MqttOutputLightDimmer_test: frames the server
 * writes are the publishes, frames written here come from the "broker".
 * "Fires rules" is observed through a rule counting the changes of the IO,
 * "tells the devices" through IOChangeHub, "tells the clients" through
 * EventIOChanged: a learnt state reaches the devices and the clients, not the
 * rules.
 */

#include <gtest/gtest.h>

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cstring>
#include <string>
#include <utility>

#include "CalaosCoreFixture.h"
#include "EventManager.h"
#include "ExternProc.h"
#include "ExternProcSpawnHarness.h"
#include "IOChangeHub.h"
#include "MqttBrokersList.h"
#include "MqttCtrl.h"
#include "MqttWire.h"
#include "OutputLightDimmer.h"
#include "OutputLightRGB.h"

using namespace Calaos;
using namespace CalaosTest;

namespace
{

const char *const kHost = "192.0.2.63";
const char *const kPort = "1888";

struct Session
{
    bool ok = false;
    int fd = -1;
    std::string rx;
};

Session &session()
{
    static Session *s = nullptr;
    if (s)
        return *s;

    s = new Session();

    //The sidecar must stay alive, or the server respawns it and drops us.
    if (!ExternProcSpawn::install("calaos_mqtt", 0, 600))
        return *s;

    Params bp;
    bp.Add("host", kHost);
    bp.Add("port", kPort);
    MqttBrokersList::Instance().get_ctrl(bp);

    if (!ExternProcSpawn::runLoopUntil(
            []()
            {
        return !ExternProcSpawn::launches("calaos_mqtt").empty();
            },
            8000))
        return *s;

    const auto argv = ExternProcSpawn::launches("calaos_mqtt")[0];
    if (argv.size() < 3)
        return *s;

    s->fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un remote;
    ::memset(&remote, 0, sizeof(remote));
    remote.sun_family = AF_UNIX;
    ::strncpy(remote.sun_path, argv[2].c_str(), sizeof(remote.sun_path) - 1);
    if (s->fd < 0 || ::connect(s->fd, (struct sockaddr *)&remote, sizeof(remote)) != 0)
        return *s;

    //The config frame is the proof the server accepted us.
    ExternProcMessage frame;
    s->ok = ExternProcSpawn::runLoopUntil([&]()
                                          {
        char buf[4096];
        const ssize_t n = ::recv(s->fd, buf, sizeof(buf), MSG_DONTWAIT);
        if (n > 0)
            s->rx.append(buf, buf + n);
        return frame.processFrameData(s->rx) && frame.isValid();
    },
                                          8000);

    return *s;
}

//Next frame the server wrote that is a publish (the config frame is skipped).
bool nextPublish(Params &out, int timeoutMs = 5000)
{
    Session &s = session();
    ExternProcMessage frame;
    bool got = false;

    ExternProcSpawn::runLoopUntil([&]()
                                  {
        char buf[4096];
        const ssize_t n = ::recv(s.fd, buf, sizeof(buf), MSG_DONTWAIT);
        if (n > 0)
            s.rx.append(buf, buf + n);

        while (frame.processFrameData(s.rx) && frame.isValid())
        {
            Params p;
            const bool decoded = MqttWire::decodeMessage(frame.getPayload(), p);
            frame.clear();
            if (decoded && !p.Exists("action"))
            {
                out = p;
                got = true;
                return true;
            }
        }
        return false;
    },
                                  timeoutMs);

    return got;
}

void sidecarSends(const std::string &json)
{
    const std::string raw = ExternProcMessage(json).getRawData();
    ASSERT_EQ((ssize_t)raw.size(), ::send(session().fd, raw.data(), raw.size(), 0));
}

void brokerSays(const std::string &topic, const std::string &payload, bool retained,
                const std::function<bool()> &settled)
{
    sidecarSends(MqttWire::encodeMessage(topic, payload, retained));
    ASSERT_TRUE(ExternProcSpawn::runLoopUntil(settled, 5000))
        << "the server never acted on the message";

    //EventIOChanged is delivered from the loop, after the value: let it through.
    ExternProcSpawn::runLoopUntil([]()
                                  {
        return false;
    },
                                  300);
}

//Rule runs, device notifications and client notifications of one IO.
struct Watch
{
    IOBase *ruleRuns;
    int hub = 0;
    int changes = 0;
    IOChangeHub::Subscription hubSub;
    sigc::connection events;

    Watch(const std::string &id, IOBase *ruleRuns):
        ruleRuns(ruleRuns)
    {
        hubSub = IOChangeHub::Instance().subscribe(id, [this](IOBase &)
                                                   {
            hub++;
        });
        events = EventManager::Instance().newEvent.connect([this, id](const CalaosEvent &ev)
                                                           {
            if (ev.getType() == CalaosEvent::EventIOChanged &&
                ev.toJson().at("data").value("id", "") == id)
                changes++;
        });
    }
    ~Watch() { events.disconnect(); }

    int rules() const { return (int)ruleRuns->get_value_double(); }
};

} //namespace

class MqttStartupStateTest: public CoreFixture
{
protected:
    void SetUp() override
    {
        CoreFixture::SetUp();
        loadConfig();
        ASSERT_TRUE(session().ok) << "stand-in sidecar not set up";
    }

    IOBase *make(const std::string &type, const std::string &id, Params extra)
    {
        Params p = {
            { "type", type },
            { "id", id },
            { "name", id },
            { "host", kHost },
            { "port", kPort },
            { "topic_sub", "t/" + id },
            { "enabled", "true" },
            { "visible", "true" }
        };
        for (int i = 0; i < extra.size(); i++)
        {
            std::string k, v;
            extra.get_item(i, k, v);
            p.Add(k, v);
        }
        return createIO(p);
    }

    IOBase *makeSwitch(const std::string &id, Params extra = {})
    {
        extra.Add("on_value", "ON");
        extra.Add("off_value", "OFF");
        return make("MqttInputSwitch", id, extra);
    }

    IOBase *makeLight(const std::string &id, Params extra = {})
    {
        extra.Add("topic_pub", "t/" + id + "/set");
        extra.Add("path", "state");
        extra.Add("on_value", "ON");
        extra.Add("off_value", "OFF");
        extra.Add("data", "{\"state\": \"__##VALUE##__\"}");
        return make("MqttOutputLight", id, extra);
    }

    //Counter incremented by a rule on every change of `id`.
    static IOBase *ruleRuns(const std::string &id)
    {
        IOBase *runs = createInternalIO("InternalInt", id + "_runs", id + "_runs");
        if (!runs || !addSimpleRule("count_" + id, id, "==", "changed", id + "_runs", "inc 1"))
            return nullptr;
        return runs;
    }
};

TEST_F(MqttStartupStateTest, RetainedSwitchReplayIsSilentLiveMessageFires)
{
    IOBase *o = makeSwitch("s_ret");
    ASSERT_NE(nullptr, o);
    IOBase *runs = ruleRuns("s_ret");
    ASSERT_NE(nullptr, runs);
    Watch w("s_ret", runs);

    brokerSays("t/s_ret", "ON", true, [&]()
               {
        return o->get_value_bool();
    });
    EXPECT_EQ(0, w.rules());
    EXPECT_EQ(1, w.hub);
    EXPECT_EQ(0, w.changes);

    brokerSays("t/s_ret", "OFF", false, [&]()
               {
        return w.rules() > 0;
    });
    EXPECT_FALSE(o->get_value_bool());
    EXPECT_EQ(1, w.rules());
    EXPECT_EQ(2, w.hub);
    EXPECT_EQ(1, w.changes);
}

TEST_F(MqttStartupStateTest, HubSubscriberWritingDuringALearntStateFiresRules)
{
    IOBase *o = makeSwitch("s_wr");
    ASSERT_NE(nullptr, o);
    IOBase *runs = ruleRuns("s_wr");
    ASSERT_NE(nullptr, runs);
    Watch w("s_wr", runs);

    //A device that answers the learnt state by writing the same IO makes a real change.
    bool wrote = false;
    auto writer = IOChangeHub::Instance().subscribe("s_wr", [&wrote](IOBase &io)
                                                    {
        if (!std::exchange(wrote, true))
            io.set_value(false);
    });

    brokerSays("t/s_wr", "ON", true, [&]()
               {
        return wrote;
    });
    EXPECT_FALSE(o->get_value_bool());
    EXPECT_EQ(1, w.rules());
    EXPECT_EQ(2, w.hub);
    EXPECT_EQ(1, w.changes);
}

TEST_F(MqttStartupStateTest, SwitchTellsTheDevicesOnlyANewLearntState)
{
    IOBase *o = makeSwitch("s_same");
    ASSERT_NE(nullptr, o);
    IOBase *runs = ruleRuns("s_same");
    ASSERT_NE(nullptr, runs);
    Watch w("s_same", runs);

    //Equal to the default value, the first learnt state is still told: it makes the value known.
    brokerSays("t/s_same", "OFF", true, [&]()
               {
        return w.hub > 0;
    });
    EXPECT_TRUE(o->hasValue());
    EXPECT_EQ(1, w.hub);

    //The same state replayed again tells nothing; the live message after it is sequenced behind it.
    sidecarSends(MqttWire::encodeMessage("t/s_same", "OFF", true));
    brokerSays("t/s_same", "ON", false, [&]()
               {
        return w.rules() > 0;
    });
    EXPECT_TRUE(o->get_value_bool());
    EXPECT_EQ(1, w.rules());
    EXPECT_EQ(2, w.hub);
    EXPECT_EQ(1, w.changes);
}

TEST_F(MqttStartupStateTest, RetainedEventsOptInKeepsTheReplayAsAnEvent)
{
    IOBase *o = makeSwitch("s_opt", { { "retained_events", "true" } });
    ASSERT_NE(nullptr, o);
    IOBase *runs = ruleRuns("s_opt");
    ASSERT_NE(nullptr, runs);
    Watch w("s_opt", runs);

    brokerSays("t/s_opt", "ON", true, [&]()
               {
        return w.rules() > 0;
    });
    EXPECT_TRUE(o->get_value_bool());
    EXPECT_EQ(1, w.hub);
    EXPECT_EQ(1, w.changes);
}

TEST_F(MqttStartupStateTest, RetainedStringReplayIsSilentLiveMessageFires)
{
    IOBase *o = make("MqttInputString", "str_ret", {});
    ASSERT_NE(nullptr, o);
    IOBase *runs = ruleRuns("str_ret");
    ASSERT_NE(nullptr, runs);
    Watch w("str_ret", runs);

    brokerSays("t/str_ret", "hello", true, [&]()
               {
        return o->get_value_string() == "hello";
    });
    EXPECT_EQ(0, w.rules());
    EXPECT_EQ(1, w.hub);
    EXPECT_EQ(0, w.changes);

    brokerSays("t/str_ret", "world", false, [&]()
               {
        return w.rules() > 0;
    });
    EXPECT_EQ("world", o->get_value_string());
    EXPECT_EQ(1, w.rules());
    EXPECT_EQ(2, w.hub);
    EXPECT_EQ(1, w.changes);
}

TEST_F(MqttStartupStateTest, RetainedLightReplayTellsDevicesAndClientsButNotRules)
{
    IOBase *o = makeLight("l_ret");
    ASSERT_NE(nullptr, o);
    IOBase *runs = ruleRuns("l_ret");
    ASSERT_NE(nullptr, runs);
    Watch w("l_ret", runs);

    brokerSays("t/l_ret", "{\"state\":\"ON\"}", true, [&]()
               {
        return w.changes > 0;
    });
    EXPECT_TRUE(o->get_value_bool());
    EXPECT_EQ(0, w.rules());
    EXPECT_EQ(1, w.hub);
}

TEST_F(MqttStartupStateTest, LightsWithTopicGetAreAskedOnEveryConnection)
{
    ASSERT_NE(nullptr, makeLight("l_a", { { "topic_get", "t/l_a/get" } }));
    ASSERT_NE(nullptr, makeLight("l_none"));
    ASSERT_NE(nullptr, makeLight("l_b", { { "topic_get", "t/l_b/get" },
                                          { "data_get", "{\"state\":\"\",\"brightness\":\"\"}" } }));

    for (int connection = 0; connection < 2; connection++)
    {
        SCOPED_TRACE(connection);
        sidecarSends(MqttWire::encodeBrokerConnected());

        Params pub;
        ASSERT_TRUE(nextPublish(pub));
        EXPECT_EQ("t/l_a/get", pub["topic"]);
        EXPECT_EQ("{\"state\": \"\"}", pub["payload"]);

        ASSERT_TRUE(nextPublish(pub));
        EXPECT_EQ("t/l_b/get", pub["topic"]);
        EXPECT_EQ("{\"state\":\"\",\"brightness\":\"\"}", pub["payload"]);

        EXPECT_FALSE(nextPublish(pub, 500)) << "unexpected publish on " << pub["topic"];
    }
}

TEST_F(MqttStartupStateTest, QuickReconnectionAsksEachLightOnce)
{
    ASSERT_NE(nullptr, makeLight("l_q1", { { "topic_get", "t/l_q1/get" } }));
    ASSERT_NE(nullptr, makeLight("l_q2", { { "topic_get", "t/l_q2/get" } }));

    //The second connection cancels the round the first one started.
    sidecarSends(MqttWire::encodeBrokerConnected());
    sidecarSends(MqttWire::encodeBrokerConnected());

    Params pub;
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ("t/l_q1/get", pub["topic"]);
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ("t/l_q2/get", pub["topic"]);
    EXPECT_FALSE(nextPublish(pub, 500)) << "unexpected publish on " << pub["topic"];
}

TEST_F(MqttStartupStateTest, ReplyToTheStateRequestIsSilentForRules)
{
    IOBase *o = makeLight("l_rep", { { "topic_get", "t/l_rep/get" } });
    ASSERT_NE(nullptr, o);
    IOBase *runs = ruleRuns("l_rep");
    ASSERT_NE(nullptr, runs);
    Watch w("l_rep", runs);

    sidecarSends(MqttWire::encodeBrokerConnected());
    Params pub;
    ASSERT_TRUE(nextPublish(pub));
    ASSERT_EQ("t/l_rep/get", pub["topic"]);

    brokerSays("t/l_rep", "{\"state\":\"ON\"}", false, [&]()
               {
        return w.changes > 0;
    });
    EXPECT_TRUE(o->get_value_bool());
    EXPECT_EQ(0, w.rules());
    EXPECT_EQ(1, w.hub);

    //Only the first message answers the request: the next one is a real change.
    brokerSays("t/l_rep", "{\"state\":\"OFF\"}", false, [&]()
               {
        return w.rules() > 0;
    });
    EXPECT_FALSE(o->get_value_bool());
    EXPECT_EQ(1, w.rules());
    EXPECT_EQ(2, w.hub);
    EXPECT_EQ(2, w.changes);
}

TEST_F(MqttStartupStateTest, ColorTempLightLearnsItsStateOnEachReconnection)
{
    IOBase *o = make("MqttOutputLightDimmer", "ct_rec", {
                                                            { "topic_pub", "t/ct_rec/set" },
                                                            { "path", "brightness" },
                                                            { "data", "{\"brightness\": \"__##VALUE##__\"}" },
                                                            { "in_expr", "x / 2.54" },
                                                            { "out_expr", "x * 2.54" },
                                                            { "path_state", "state" },
                                                            { "on_value", "ON" },
                                                            { "off_value", "OFF" },
                                                            { "path_color_temp", "color_temp" },
                                                            { "topic_get", "t/ct_rec/get" },
                                                        });
    auto *light = dynamic_cast<OutputLightDimmer *>(o);
    ASSERT_NE(nullptr, light);
    IOBase *runs = ruleRuns("ct_rec");
    ASSERT_NE(nullptr, runs);
    Watch w("ct_rec", runs);

    const struct
    {
        int mired;
        int kelvin;
    } replies[] = { { 370, 2703 }, { 250, 4000 } };
    for (const auto &reply: replies)
    {
        SCOPED_TRACE(reply.kelvin);
        sidecarSends(MqttWire::encodeBrokerConnected());
        Params pub;
        ASSERT_TRUE(nextPublish(pub));
        ASSERT_EQ("t/ct_rec/get", pub["topic"]);
        EXPECT_EQ("{\"state\": \"\"}", pub["payload"]);

        const int changes = w.changes;
        const int hub = w.hub;
        brokerSays("t/ct_rec",
                   "{\"brightness\":127,\"state\":\"ON\",\"color_temp\":" + std::to_string(reply.mired) + "}",
                   false, [&]()
                   {
            return light->getColorTemp() == reply.kelvin;
        });
        EXPECT_EQ(changes + 1, w.changes);
        EXPECT_EQ(hub + 1, w.hub);
        EXPECT_EQ(0, w.rules());
    }
}

//Off lamp whose white temperature alone changed during the outage.
TEST_F(MqttStartupStateTest, RgbLightLearnsAColorTempOnlyChangeSilently)
{
    IOBase *o = make("MqttOutputLightRGB", "rgb_ct", {
                                                         { "topic_pub", "t/rgb_ct/set" },
                                                         { "data", "{\"color\": {\"hex\": \"__##VALUE_HEX##__\"}}" },
                                                         { "path_state", "state" },
                                                         { "on_value", "ON" },
                                                         { "off_value", "OFF" },
                                                         { "path_color_temp", "color_temp" },
                                                         { "topic_get", "t/rgb_ct/get" },
                                                     });
    auto *light = dynamic_cast<OutputLightRGB *>(o);
    ASSERT_NE(nullptr, light);
    IOBase *runs = ruleRuns("rgb_ct");
    ASSERT_NE(nullptr, runs);
    Watch w("rgb_ct", runs);

    const struct
    {
        int mired;
        int kelvin;
    } replies[] = { { 370, 2703 }, { 250, 4000 } };
    for (const auto &reply: replies)
    {
        SCOPED_TRACE(reply.kelvin);
        sidecarSends(MqttWire::encodeBrokerConnected());
        Params pub;
        ASSERT_TRUE(nextPublish(pub));
        ASSERT_EQ("t/rgb_ct/get", pub["topic"]);

        const int changes = w.changes;
        const int hub = w.hub;
        brokerSays("t/rgb_ct", "{\"state\":\"OFF\",\"color_temp\":" + std::to_string(reply.mired) + "}",
                   false, [&]()
                   {
            return light->getColorTemp() == reply.kelvin;
        });
        EXPECT_FALSE(o->get_value_bool());
        EXPECT_EQ(changes + 1, w.changes);
        EXPECT_EQ(hub + 1, w.hub);
        EXPECT_EQ(0, w.rules());
    }

    //The same change, unrequested, is a real one.
    const int changes = w.changes;
    const int hub = w.hub;
    brokerSays("t/rgb_ct", "{\"state\":\"OFF\",\"color_temp\":300}", false, [&]()
               {
        return w.rules() > 0;
    });
    EXPECT_EQ(3333, light->getColorTemp());
    EXPECT_EQ(1, w.rules());
    EXPECT_EQ(changes + 1, w.changes);
    EXPECT_EQ(hub + 1, w.hub);
}

TEST_F(MqttStartupStateTest, LiveLightMessageWithoutRequestFiresRules)
{
    IOBase *o = makeLight("l_live", { { "topic_get", "t/l_live/get" } });
    ASSERT_NE(nullptr, o);
    IOBase *runs = ruleRuns("l_live");
    ASSERT_NE(nullptr, runs);
    Watch w("l_live", runs);

    brokerSays("t/l_live", "{\"state\":\"ON\"}", false, [&]()
               {
        return w.rules() > 0;
    });
    EXPECT_TRUE(o->get_value_bool());
    EXPECT_EQ(1, w.rules());
    EXPECT_EQ(1, w.hub);
    EXPECT_EQ(1, w.changes);
}

TEST_F(MqttStartupStateTest, EmptyTopicGetAsksNothing)
{
    ASSERT_NE(nullptr, makeLight("l_empty", { { "topic_get", "" } }));

    sidecarSends(MqttWire::encodeBrokerConnected());
    Params pub;
    EXPECT_FALSE(nextPublish(pub, 500)) << "unexpected publish on " << pub["topic"];
}

TEST_F(MqttStartupStateTest, UnansweredStateRequestExpires)
{
    IOBase *o = makeLight("l_late", { { "topic_get", "t/l_late/get" } });
    ASSERT_NE(nullptr, o);
    IOBase *runs = ruleRuns("l_late");
    ASSERT_NE(nullptr, runs);
    Watch w("l_late", runs);

    sidecarSends(MqttWire::encodeBrokerConnected());
    Params pub;
    ASSERT_TRUE(nextPublish(pub));
    ASSERT_EQ("t/l_late/get", pub["topic"]);

    //No answer within the window: a later message is a real change again.
    ExternProcSpawn::runLoopUntil([]()
                                  {
        return false;
    },
                                  5500);

    brokerSays("t/l_late", "{\"state\":\"ON\"}", false, [&]()
               {
        return w.rules() > 0;
    });
    EXPECT_TRUE(o->get_value_bool());
    EXPECT_EQ(1, w.rules());
    EXPECT_EQ(1, w.hub);
}
