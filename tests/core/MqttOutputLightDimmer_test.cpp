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
 * MqttOutputLightDimmer: state read from `path_state`, payloads published for on/off,
 * and the level it settles on.
 *
 * The IOs are real (IOFactory, real MqttCtrl). The sidecar is a stand-in: a
 * recorder script that sleeps, and this test connecting to the server's socket
 * in its place - frames the server writes are the publishes, frames written
 * here are broker messages. No broker, no network.
 */

#include <gtest/gtest.h>

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cstring>
#include <vector>
#include <string>

#include "CalaosCoreFixture.h"
#include "ExternProc.h"
#include "ExternProcSpawnHarness.h"
#include "MqttBrokersList.h"
#include "MqttCtrl.h"
#include "EventManager.h"
#include "MqttWire.h"
#include "OutputLightDimmer.h"

using namespace Calaos;
using namespace CalaosTest;

namespace
{

const char *const kHost = "192.0.2.62";
const char *const kPort = "1887";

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

    //The server only has a client once it has accepted us, and what it sends
    //before that is dropped: the config frame is the proof it did.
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

//A message from the broker, as the sidecar would hand it over.
void brokerSays(const std::string &topic, const std::string &payload,
                const std::function<bool()> &settled)
{
    const std::string raw =
        ExternProcMessage(MqttWire::encodeMessage(topic, payload)).getRawData();
    ASSERT_EQ((ssize_t)raw.size(), ::send(session().fd, raw.data(), raw.size(), 0));
    ASSERT_TRUE(ExternProcSpawn::runLoopUntil(settled, 5000))
        << "the server never acted on the message";
}

// A z2m-like light: brightness 0-254 converted to a percent, state ON/OFF.
Params z2m(const std::string &n, bool withState)
{
    Params p = {
        { "topic_pub", "t/" + n + "/set" },
        { "topic_sub", "t/" + n },
        { "path", "brightness" },
        { "data", "{\"brightness\": \"__##VALUE##__\"}" },
        { "in_expr", "x / 2.54" },
        { "out_expr", "x * 2.54" }
    };
    if (withState)
    {
        p.Add("path_state", "state");
        p.Add("on_value", "ON");
        p.Add("off_value", "OFF");
        p.Add("data_on", "{\"state\": \"ON\"}");
        p.Add("data_off", "{\"state\": \"OFF\"}");
    }
    return p;
}

void says(const std::string &n, const std::string &payload, IOBase *o, const std::string &expected)
{
    brokerSays("t/" + n, payload, [&]()
               {
        return o->get_value_string() == expected;
    });
}

} //namespace

class MqttDimmerTest: public CoreFixture
{
protected:
    void SetUp() override
    {
        CoreFixture::SetUp();
        loadConfig();
        ASSERT_TRUE(session().ok) << "stand-in sidecar not set up";
    }

    IOBase *make(const std::string &id, Params extra)
    {
        Params p = {
            { "type", "MqttOutputLightDimmer" },
            { "id", id },
            { "name", id },
            { "host", kHost },
            { "port", kPort },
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
};

TEST_F(MqttDimmerTest, OffStateWithKeptBrightnessReadsAsZero)
{
    IOBase *o = make("d_off", z2m("d_off", true));
    ASSERT_NE(nullptr, o);

    says("d_off", "{\"brightness\":127,\"state\":\"ON\"}", o, "50");
    says("d_off", "{\"brightness\":3,\"state\":\"OFF\"}", o, "0");
}

TEST_F(MqttDimmerTest, OnStateGivesTheConvertedBrightness)
{
    IOBase *o = make("d_on", z2m("d_on", true));
    ASSERT_NE(nullptr, o);

    says("d_on", "{\"brightness\":254,\"state\":\"ON\"}", o, "100");
    says("d_on", "{\"brightness\":127,\"state\":\"ON\"}", o, "50");
    //a device that says ON is lit even when its brightness rounds to 0
    says("d_on", "{\"brightness\":1,\"state\":\"ON\"}", o, "1");
}

TEST_F(MqttDimmerTest, AnOnStateWithoutBrightnessRestoresTheLastLevel)
{
    IOBase *o = make("d_nob", z2m("d_nob", true));
    ASSERT_NE(nullptr, o);

    says("d_nob", "{\"brightness\":127,\"state\":\"ON\"}", o, "50");
    says("d_nob", "{\"brightness\":3,\"state\":\"OFF\"}", o, "0");
    //an external switch-on published without brightness: lit again at the level before
    says("d_nob", "{\"state\":\"ON\"}", o, "50");

    o->set_value(false);
    Params pub;
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ("{\"state\": \"OFF\"}", pub["payload"]);
}

TEST_F(MqttDimmerTest, AMessageWithoutStateNorBrightnessKeepsTheLevel)
{
    IOBase *o = make("d_none", z2m("d_none", true));
    ASSERT_NE(nullptr, o);

    int changes = 0;
    sigc::connection c = EventManager::Instance().newEvent.connect(
        [&](const CalaosEvent &ev)
        {
        const Json j = ev.toJson();
        if (ev.getType() == CalaosEvent::EventIOChanged && j.at("data").value("id", "") == "d_none")
            changes++;
    });

    //the event comes after the value: wait for it
    brokerSays("t/d_none", "{\"brightness\":127,\"state\":\"ON\"}", [&]()
               {
        return changes >= 1;
    });
    EXPECT_EQ("50", o->get_value_string());
    //not waited for (it announces nothing): the next message is handled after it
    brokerSays("t/d_none", "{\"linkquality\":10}", []()
               {
        return true;
    });
    brokerSays("t/d_none", "{\"brightness\":254,\"state\":\"ON\"}", [&]()
               {
        return o->get_value_string() == "100" && changes >= 2;
    });
    //exactly 50 then 100: a level read from the linkquality message would add an event
    EXPECT_EQ(2, changes);
    c.disconnect();
}

TEST_F(MqttDimmerTest, AnUnknownStateFallsBackOnTheBrightness)
{
    IOBase *o = make("d_unk", z2m("d_unk", true));
    ASSERT_NE(nullptr, o);

    says("d_unk", "{\"brightness\":127,\"state\":\"WHATEVER\"}", o, "50");
}

TEST_F(MqttDimmerTest, CustomOnAndOffValues)
{
    Params p = z2m("d_cust", true);
    p.Add("on_value", "1");
    p.Add("off_value", "0");
    IOBase *o = make("d_cust", p);
    ASSERT_NE(nullptr, o);

    says("d_cust", "{\"brightness\":127,\"state\":1}", o, "50");
    says("d_cust", "{\"brightness\":127,\"state\":0}", o, "0");
}

TEST_F(MqttDimmerTest, DefaultOnAndOffValues)
{
    Params p = z2m("d_def", true);
    p.Delete("on_value");
    p.Delete("off_value");
    IOBase *o = make("d_def", p);
    ASSERT_NE(nullptr, o);

    says("d_def", "{\"brightness\":127,\"state\":\"ON\"}", o, "50");
    says("d_def", "{\"brightness\":127,\"state\":\"OFF\"}", o, "0");
}

TEST_F(MqttDimmerTest, TheConvertedLevelIsClamped)
{
    IOBase *o = make("d_clamp", z2m("d_clamp", false));
    ASSERT_NE(nullptr, o);

    says("d_clamp", "{\"brightness\":500}", o, "100");
    says("d_clamp", "{\"brightness\":-20}", o, "0");
}

TEST_F(MqttDimmerTest, ANonFiniteConversionReadsAsNothing)
{
    Params p = z2m("d_nan", false);
    p.Add("in_expr", "x > 200 ? x / 0 - x / 0 : x / 2.54");
    IOBase *o = make("d_nan", p);
    ASSERT_NE(nullptr, o);

    int changes = 0;
    sigc::connection c = EventManager::Instance().newEvent.connect(
        [&](const CalaosEvent &ev)
        {
        const Json j = ev.toJson();
        if (ev.getType() == CalaosEvent::EventIOChanged && j.at("data").value("id", "") == "d_nan")
            changes++;
    });

    brokerSays("t/d_nan", "{\"brightness\":127}", [&]()
               {
        return changes >= 1;
    });
    EXPECT_EQ("50", o->get_value_string());
    //not a number: ignored, not read as 0
    brokerSays("t/d_nan", "{\"brightness\":250}", []()
               {
        return true;
    });
    brokerSays("t/d_nan", "{\"brightness\":51}", [&]()
               {
        return changes >= 2;
    });
    EXPECT_EQ("20", o->get_value_string());
    //exactly 50 then 20: the ignored message would add an event
    EXPECT_EQ(2, changes);
    c.disconnect();
}

//set/true/false assign value before the device answers: the answer is still an event.
TEST_F(MqttDimmerTest, ACommandEchoedByTheDeviceIsAnnounced)
{
    for (const bool withState: { true, false })
    {
        const std::string n = withState ? "d_echo_s" : "d_echo";
        IOBase *o = make(n, z2m(n, withState));
        ASSERT_NE(nullptr, o);

        int changes = 0;
        sigc::connection c = EventManager::Instance().newEvent.connect(
            [&](const CalaosEvent &ev)
            {
            const Json j = ev.toJson();
            if (ev.getType() == CalaosEvent::EventIOChanged && j.at("data").value("id", "") == n)
                changes++;
        });

        //the value starts at 0 already: only the event proves the message was handled
        brokerSays("t/" + n, "{\"brightness\":0}", [&]()
                   {
            return changes >= 1;
        });
        const int base = changes;

        o->set_value(std::string("set 50"));
        Params pub;
        ASSERT_TRUE(nextPublish(pub));
        brokerSays("t/" + n, "{\"brightness\":127,\"state\":\"ON\"}", [&]()
                   {
            return changes >= base + 1;
        });
        EXPECT_EQ("50", o->get_value_string());
        EXPECT_EQ(base + 1, changes) << "set 50";

        o->set_value(false);
        ASSERT_TRUE(nextPublish(pub));
        brokerSays("t/" + n, withState ? "{\"brightness\":3,\"state\":\"OFF\"}" : "{\"brightness\":0}", [&]()
                   {
            return changes >= base + 2;
        });
        EXPECT_EQ("0", o->get_value_string());
        EXPECT_EQ(base + 2, changes) << "false";

        o->set_value(true);
        ASSERT_TRUE(nextPublish(pub));
        brokerSays("t/" + n, "{\"brightness\":127,\"state\":\"ON\"}", [&]()
                   {
            return changes >= base + 3;
        });
        EXPECT_EQ("50", o->get_value_string());
        EXPECT_EQ(base + 3, changes) << "true";

        c.disconnect();
    }
}

TEST_F(MqttDimmerTest, TrueAfterAnOffStateRepublishesDataOn)
{
    IOBase *o = make("d_true", z2m("d_true", true));
    ASSERT_NE(nullptr, o);

    says("d_true", "{\"brightness\":3,\"state\":\"OFF\"}", o, "0");
    o->set_value(true);

    Params pub;
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ("t/d_true/set", pub["topic"]);
    EXPECT_EQ("{\"state\": \"ON\"}", pub["payload"]);
}

TEST_F(MqttDimmerTest, FalsePublishesDataOff)
{
    IOBase *o = make("d_false", z2m("d_false", true));
    ASSERT_NE(nullptr, o);

    says("d_false", "{\"brightness\":127,\"state\":\"ON\"}", o, "50");
    o->set_value(false);

    Params pub;
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ("{\"state\": \"OFF\"}", pub["payload"]);
}

TEST_F(MqttDimmerTest, WithoutTheNewParametersTheBrightnessAloneDecides)
{
    IOBase *o = make("d_legacy", z2m("d_legacy", false));
    ASSERT_NE(nullptr, o);

    //the state field is ignored: this is the behaviour before path_state
    says("d_legacy", "{\"brightness\":127,\"state\":\"OFF\"}", o, "50");
    says("d_legacy", "{\"brightness\":0,\"state\":\"ON\"}", o, "0");

    o->set_value(true);
    Params pub;
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ("{\"brightness\": \"254\"}", pub["payload"]);

    o->set_value(false);
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ("{\"brightness\": \"0\"}", pub["payload"]);
}

TEST_F(MqttDimmerTest, AnIdenticalMessageIsNotAnnouncedTwice)
{
    IOBase *o = make("d_dup", z2m("d_dup", true));
    ASSERT_NE(nullptr, o);

    int changes = 0;
    sigc::connection c = EventManager::Instance().newEvent.connect(
        [&](const CalaosEvent &ev)
        {
        const Json j = ev.toJson();
        if (ev.getType() == CalaosEvent::EventIOChanged && j.at("data").value("id", "") == "d_dup")
            changes++;
    });

    says("d_dup", "{\"brightness\":127,\"state\":\"ON\"}", o, "50");
    for (int i = 0; i < 3; i++)
        says("d_dup", "{\"brightness\":127,\"state\":\"ON\"}", o, "50");
    ExternProcSpawn::runLoopUntil([]()
                                  {
        return false;
    },
                                  300);
    c.disconnect();

    EXPECT_EQ(1, changes);
}

TEST_F(MqttDimmerTest, TheIODocListsTheNewParameters)
{
    IOBase *o = make("d_doc", z2m("d_doc", true));
    ASSERT_NE(nullptr, o);

    const std::string doc = o->getDoc()->genDocJson().dump();
    for (const char *k: { "path_state", "on_value", "off_value", "data_on", "data_off" })
        EXPECT_NE(std::string::npos, doc.find(std::string("\"") + k + "\"")) << k;
}

namespace
{

Params z2mCt(const std::string &n)
{
    Params p = z2m(n, true);
    p.Add("path_color_temp", "color_temp");
    p.Add("data_color_temp", "{\"color_temp\":__##VALUE_COLOR_TEMP##__}");
    return p;
}

OutputLightDimmer *dimmer(IOBase *o)
{
    return dynamic_cast<OutputLightDimmer *>(o);
}

void drain()
{
    Params stale;
    while (nextPublish(stale, 50))
    {
    }
}

} //namespace

TEST_F(MqttDimmerTest, TheIODocListsTheColorTempParameters)
{
    IOBase *o = make("d_ctdoc", z2m("d_ctdoc", true));
    ASSERT_NE(nullptr, dimmer(o));
    EXPECT_FALSE(dimmer(o)->hasColorTemp());

    const std::string doc = o->getDoc()->genDocJson().dump();
    for (const char *k: { "path_color_temp", "data_color_temp", "color_temp_unit", "color_temp_min",
                          "color_temp_max" })
        EXPECT_NE(std::string::npos, doc.find(std::string("\"") + k + "\"")) << k;
}

TEST_F(MqttDimmerTest, SetCtPublishesTheClampedMiredAlone)
{
    IOBase *o = make("d_setct", z2mCt("d_setct"));
    ASSERT_NE(nullptr, dimmer(o));
    ASSERT_TRUE(dimmer(o)->hasColorTemp());
    EXPECT_TRUE(dimmer(o)->isColorTempMode());
    EXPECT_EQ(2000, dimmer(o)->getColorTempMin());
    EXPECT_EQ(6667, dimmer(o)->getColorTempMax());
    drain();

    //Off: data_on first, in its own message, then the temperature alone
    o->set_value(std::string("set_ct 2700"));
    Params pub;
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ("t/d_setct/set", pub["topic"]);
    EXPECT_EQ("{\"state\": \"ON\"}", pub["payload"]);
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ("t/d_setct/set", pub["topic"]);
    EXPECT_EQ("{\"color_temp\":370}", pub["payload"]);
    EXPECT_FALSE(nextPublish(pub, 200)) << pub["payload"];

    o->set_value(std::string("set_ct 1000"));
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ("{\"color_temp\":500}", pub["payload"]);

    //Real state: the value only changes when the broker echoes it.
    EXPECT_FALSE(dimmer(o)->isColorTempKnown());
}

TEST_F(MqttDimmerTest, AColorTempMessageIsReadAndAnnounced)
{
    IOBase *o = make("d_ctread", z2mCt("d_ctread"));
    ASSERT_NE(nullptr, dimmer(o));
    says("d_ctread", "{\"brightness\":127,\"state\":\"ON\",\"color_temp\":250}", o, "50");
    EXPECT_EQ(4000, dimmer(o)->getColorTemp());

    int changes = 0;
    sigc::connection c = EventManager::Instance().newEvent.connect(
        [&](const CalaosEvent &ev)
        {
        const Json j = ev.toJson();
        if (ev.getType() == CalaosEvent::EventIOChanged && j.at("data").value("id", "") == "d_ctread")
            changes++;
    });
    //Same brightness: only the temperature changed, and it must still be announced.
    brokerSays("t/d_ctread", "{\"brightness\":127,\"state\":\"ON\",\"color_temp\":370}", [&]()
               {
        return dimmer(o)->getColorTemp() == 2703;
    });
    c.disconnect();
    EXPECT_EQ(1, changes);
    EXPECT_EQ("50", o->get_value_string());
}

TEST_F(MqttDimmerTest, AColorTempOnlyMessageIsRead)
{
    Params p = z2mCt("d_ctonly");
    p.Add("color_temp_unit", "kelvin");
    IOBase *o = make("d_ctonly", p);
    ASSERT_NE(nullptr, dimmer(o));
    brokerSays("t/d_ctonly", "{\"color_temp\":3000}", [&]()
               {
        return dimmer(o)->getColorTemp() == 3000;
    });
}

TEST_F(MqttDimmerTest, SetCtPresetsAndOutOfRangeValuesAreClamped)
{
    //3333..5000 K: warm and cold fall outside, neutral inside
    Params p = z2mCt("d_presets");
    p.Add("color_temp_min", "200");
    p.Add("color_temp_max", "300");
    IOBase *o = make("d_presets", p);
    ASSERT_NE(nullptr, dimmer(o));
    EXPECT_EQ(3333, dimmer(o)->getColorTempMin());
    EXPECT_EQ(5000, dimmer(o)->getColorTempMax());
    says("d_presets", "{\"brightness\":127,\"state\":\"ON\"}", o, "50");
    drain();

    const std::pair<const char *, const char *> cases[] = {
        { "warm", "300" }, { "neutral", "250" }, { "cold", "200" }, { "1000", "300" }, { "10000", "200" }, { "3500", "286" }
    };
    for (const auto &[arg, mired]: cases)
    {
        o->set_value(std::string("set_ct ") + arg);
        Params pub;
        ASSERT_TRUE(nextPublish(pub)) << arg;
        EXPECT_EQ(std::string("{\"color_temp\":") + mired + "}", pub["payload"]) << arg;
    }

    for (const char *arg: { "hot", "1234567", "-100" })
    {
        EXPECT_FALSE(o->set_value(std::string("set_ct ") + arg)) << arg;
        Params pub;
        EXPECT_FALSE(nextPublish(pub, 200)) << arg << " " << pub["payload"];
    }
}

//A colour temperature light without data_on: it is switched on by its brightness
Params z2mCtNoDataOn(const std::string &n)
{
    Params p = z2m(n, false);
    p.Add("path_state", "state");
    p.Add("path_color_temp", "color_temp");
    p.Add("data_color_temp", "{\"color_temp\":__##VALUE_COLOR_TEMP##__}");
    return p;
}

TEST_F(MqttDimmerTest, SetCtOnAnOffDimmerRestoresItsLastLevel)
{
    IOBase *o = make("d_ctlast", z2mCtNoDataOn("d_ctlast"));
    ASSERT_NE(nullptr, dimmer(o));
    says("d_ctlast", "{\"brightness\":127,\"state\":\"ON\"}", o, "50");
    says("d_ctlast", "{\"brightness\":127,\"state\":\"OFF\"}", o, "0");
    drain();

    o->set_value(std::string("set_ct 2700"));
    Params pub;
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ("{\"brightness\": \"127\"}", pub["payload"]);
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ("{\"color_temp\":370}", pub["payload"]);
    EXPECT_FALSE(nextPublish(pub, 200)) << pub["payload"];
}

TEST_F(MqttDimmerTest, SetCtOnAnOffDimmerWithoutKnownLevelGoesToFull)
{
    IOBase *o = make("d_ctfull", z2mCtNoDataOn("d_ctfull"));
    ASSERT_NE(nullptr, dimmer(o));
    //Switched off while already off: the saved level is 0, which must not be restored
    says("d_ctfull", "{\"brightness\":0,\"state\":\"OFF\"}", o, "0");
    o->set_value(std::string("set_state false"));
    drain();

    o->set_value(std::string("set_ct 4000"));
    Params pub;
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ("{\"brightness\": \"254\"}", pub["payload"]);
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ("{\"color_temp\":250}", pub["payload"]);
    EXPECT_FALSE(nextPublish(pub, 200)) << pub["payload"];
}

TEST_F(MqttDimmerTest, SetCtOnANewDimmerGoesToFull)
{
    IOBase *o = make("d_ctnew", z2mCtNoDataOn("d_ctnew"));
    ASSERT_NE(nullptr, dimmer(o));
    drain();

    o->set_value(std::string("set_ct 4000"));
    Params pub;
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ("{\"brightness\": \"254\"}", pub["payload"]);
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ("{\"color_temp\":250}", pub["payload"]);
}

TEST_F(MqttDimmerTest, SetCtOnALitDimmerSendsTheTemperatureOnly)
{
    IOBase *o = make("d_ctlit", z2mCtNoDataOn("d_ctlit"));
    ASSERT_NE(nullptr, dimmer(o));
    says("d_ctlit", "{\"brightness\":127,\"state\":\"ON\"}", o, "50");
    drain();

    o->set_value(std::string("set_ct 2700"));
    Params pub;
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ("{\"color_temp\":370}", pub["payload"]);
    EXPECT_FALSE(nextPublish(pub, 200)) << pub["payload"];
}

namespace
{

template <typename T>
T *addProbe(const std::string &id, Room *room)
{
    Params p = { { "id", id }, { "name", id }, { "type", "Test" }, { "enabled", "true" }, { "visible", "true" } };
    T *io = new T(p);
    room->AddIO(io);
    ListeRoom::Instance().addIOHash(io);
    return io;
}

//A dimmer with colour temperature but no driver support for set_ct
class NoCtDimmer: public OutputLightDimmer
{
public:
    NoCtDimmer(Params &p):
        OutputLightDimmer(p)
    {
        enableColorTemp(2000, 6500, true);
    }

protected:
    bool set_value_real(int) override { return true; }
};

//A dimmer without real state: the base class records set_ct itself
class OptimisticCtDimmer: public OutputLightDimmer
{
public:
    int sent = 0;

    OptimisticCtDimmer(Params &p):
        OutputLightDimmer(p)
    {
        enableColorTemp(2000, 6500, true);
    }

protected:
    bool set_value_real(int) override { return true; }
    bool set_ct_real(int kelvin) override
    {
        sent = kelvin;
        return true;
    }
};

} //namespace

TEST_F(MqttDimmerTest, SetCtIsRefusedWhenTheDriverCannotSendIt)
{
    NoCtDimmer *o = addProbe<NoCtDimmer>("d_probe_noct", firstRoom());
    ASSERT_TRUE(o->hasColorTemp());
    EXPECT_FALSE(o->set_value(std::string("set_ct 3000")));
    EXPECT_FALSE(o->isColorTempKnown());
}

//set_ct is declared only where the driver can send it: the base class docs
//must stay free of it, or the installer offers it on KNX, Hue, OLA...
TEST_F(MqttDimmerTest, SetCtIsDocumentedOnlyOnTheMqttLight)
{
    NoCtDimmer *plain = addProbe<NoCtDimmer>("d_probe_doc", firstRoom());
    const std::string plainDoc = plain->getDoc()->genDocJson().dump();
    EXPECT_EQ(std::string::npos, plainDoc.find("set_ct")) << plainDoc;

    IOBase *o = make("d_docct", z2m("d_docct", true));
    ASSERT_NE(nullptr, o);
    const std::string doc = o->getDoc()->genDocJson().dump();
    EXPECT_NE(std::string::npos, doc.find("\"set_ct 2700\"")) << doc;
    EXPECT_NE(std::string::npos, doc.find("\"set_ct warm\"")) << doc;
}

TEST_F(MqttDimmerTest, WithoutRealStateSetCtIsRecordedAtOnce)
{
    OptimisticCtDimmer *o = addProbe<OptimisticCtDimmer>("d_probe_opt", firstRoom());

    EXPECT_TRUE(o->set_value(std::string("set_ct 3000")));
    EXPECT_EQ(3000, o->sent);
    EXPECT_TRUE(o->isColorTempKnown());
    EXPECT_EQ(3000, o->getColorTemp());

    EXPECT_TRUE(o->set_value(std::string("set_ct 1000")));
    EXPECT_EQ(2000, o->sent);
    EXPECT_EQ(2000, o->getColorTemp());
}

int main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    const int ret = RUN_ALL_TESTS();

    CalaosTest::ExternProcSpawn::teardown();

    fflush(nullptr);
    _exit(ret);
}
