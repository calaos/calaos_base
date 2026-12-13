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
 * MqttOutputLightRGB: on/off state read from `path_state`, payloads published for on/off,
 * and the color kept while the device is off.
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
#include <functional>

#include "CalaosCoreFixture.h"
#include "ExternProc.h"
#include "ExternProcSpawnHarness.h"
#include "MqttBrokersList.h"
#include "MqttCtrl.h"
#include "EventManager.h"
#include "JsonApi.h"
#include "MqttWire.h"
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

// A z2m-like RGB light: xy color, brightness 0-254, state ON/OFF.
Params z2m(const std::string &n, bool withState)
{
    Params p = {
        { "topic_pub", "t/" + n + "/set" },
        { "topic_sub", "t/" + n },
        { "path_x", "color/x" },
        { "path_y", "color/y" },
        { "path_brightness", "brightness" },
        { "data", "{\"color\":{\"hex\":\"__##VALUE_HEX##__\"}}" }
    };
    if (withState)
    {
        p.Add("path_state", "state");
        p.Add("data_on", "{\"state\": \"ON\"}");
        p.Add("data_off", "{\"state\": \"OFF\"}");
    }
    return p;
}

const char *const kRed = "\"color\":{\"x\":0.7,\"y\":0.3},\"brightness\":254";
const char *const kGreen = "\"color\":{\"x\":0.17,\"y\":0.7},\"brightness\":254";

std::string msg(const char *state, const char *color)
{
    return std::string("{\"state\":\"") + state + "\"," + color + "}";
}

//Waits for the IO to report on (or off) after the broker message.
void says(const std::string &n, const std::string &payload, IOBase *o, bool on)
{
    brokerSays("t/" + n, payload, [&]()
               {
        return o->get_value_bool() == on;
    });
}

} //namespace

class MqttRGBTest: public CoreFixture
{
protected:
    void SetUp() override
    {
        CoreFixture::SetUp();
        loadConfig();
        ASSERT_TRUE(session().ok) << "stand-in sidecar not set up";

        //Publishes left unread by an earlier test must not answer this one.
        Params stale;
        while (nextPublish(stale, 50))
        {
        }
    }

    IOBase *make(const std::string &id, Params extra)
    {
        Params p = {
            { "type", "MqttOutputLightRGB" },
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

TEST_F(MqttRGBTest, OffStateWithKeptColorReadsAsOff)
{
    IOBase *o = make("r_off", z2m("r_off", true));
    ASSERT_NE(nullptr, o);

    says("r_off", msg("ON", kRed), o, true);
    ASSERT_NE("0", o->get_value_string());
    says("r_off", msg("OFF", kRed), o, false);
    EXPECT_EQ("0", o->get_value_string());
}

TEST_F(MqttRGBTest, OnStateGivesTheColorAndKeepsItWithoutOne)
{
    IOBase *o = make("r_on", z2m("r_on", true));
    ASSERT_NE(nullptr, o);

    says("r_on", msg("ON", kGreen), o, true);
    const std::string green = o->get_value_string();
    ASSERT_NE("0", green);

    says("r_on", msg("OFF", kGreen), o, false);
    says("r_on", "{\"state\":\"ON\"}", o, true);
    EXPECT_EQ(green, o->get_value_string());
}

TEST_F(MqttRGBTest, TrueAfterOffPublishesDataOnThenTheColor)
{
    IOBase *o = make("r_true", z2m("r_true", true));
    ASSERT_NE(nullptr, o);

    says("r_true", msg("ON", kRed), o, true);
    says("r_true", msg("OFF", kRed), o, false);
    o->set_value(true);

    Params pub;
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ("t/r_true/set", pub["topic"]);
    EXPECT_EQ("{\"state\": \"ON\"}", pub["payload"]);
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_NE(std::string::npos, pub["payload"].find("\"hex\""));
}

TEST_F(MqttRGBTest, FalsePublishesDataOff)
{
    IOBase *o = make("r_false", z2m("r_false", true));
    ASSERT_NE(nullptr, o);

    says("r_false", msg("ON", kRed), o, true);
    o->set_value(false);

    Params pub;
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ("{\"state\": \"OFF\"}", pub["payload"]);
}

TEST_F(MqttRGBTest, WithoutTheNewParametersTheColorAloneDecides)
{
    IOBase *o = make("r_legacy", z2m("r_legacy", false));
    ASSERT_NE(nullptr, o);

    //the state field is ignored: this is the behaviour before path_state
    says("r_legacy", msg("OFF", kRed), o, true);
    says("r_legacy", msg("ON", "\"color\":{\"x\":0.3,\"y\":0.3},\"brightness\":0"), o, false);

    o->set_value(true);
    Params pub;
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_NE(std::string::npos, pub["payload"].find("\"hex\""));

    o->set_value(false);
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_NE(std::string::npos, pub["payload"].find("#000000"));
}

//Counts the change events of one IO while alive.
struct ChangeCounter
{
    int changes = 0;
    //an event was announced while the light read OFF
    bool lastOff = false;
    sigc::connection c;

    explicit ChangeCounter(const std::string &id, IOBase *o = nullptr)
    {
        c = EventManager::Instance().newEvent.connect(
            [this, id, o](const CalaosEvent &ev)
            {
            const Json j = ev.toJson();
            if (ev.getType() != CalaosEvent::EventIOChanged || j.at("data").value("id", "") != id)
                return;
            changes++;
            if (o && !o->get_value_bool())
                lastOff = true;
        });
    }
    ~ChangeCounter() { c.disconnect(); }

    //Lets the events arrive
    void settle(int expected)
    {
        ExternProcSpawn::runLoopUntil([&]()
                                      {
            return changes >= expected;
        },
                                      2000);
    }
};

//Keeps the data of every change event of one IO while alive.
struct ChangeLog
{
    std::vector<Json> events;
    sigc::connection c;

    explicit ChangeLog(const std::string &id)
    {
        c = EventManager::Instance().newEvent.connect(
            [this, id](const CalaosEvent &ev)
            {
            const Json j = ev.toJson();
            if (ev.getType() == CalaosEvent::EventIOChanged && j.at("data").value("id", "") == id)
                events.push_back(j.at("data"));
        });
    }
    ~ChangeLog() { c.disconnect(); }

    void settleUntil(const std::function<bool()> &done)
    {
        ExternProcSpawn::runLoopUntil(done, 2000);
    }
};

TEST_F(MqttRGBTest, ACommandIsAnnouncedWhenTheDeviceEchoesIt)
{
    IOBase *o = make("r_echo", z2m("r_echo", true));
    ASSERT_NE(nullptr, o);

    //Events are delivered later than the state changes: count from the start.
    ChangeCounter n("r_echo");
    says("r_echo", msg("ON", kRed), o, true);
    says("r_echo", msg("OFF", kRed), o, false);
    n.settle(2);
    ASSERT_EQ(2, n.changes);

    o->set_value(true);
    says("r_echo", msg("ON", kRed), o, true);
    n.settle(3);
    EXPECT_EQ(3, n.changes);

    o->set_value(false);
    says("r_echo", msg("OFF", kRed), o, false);
    n.settle(4);
    EXPECT_EQ(4, n.changes);
}

TEST_F(MqttRGBTest, AnIdenticalMessageIsNotAnnouncedTwice)
{
    IOBase *o = make("r_dup", z2m("r_dup", true));
    ASSERT_NE(nullptr, o);

    ChangeCounter n("r_dup", o);
    says("r_dup", msg("ON", kRed), o, true);
    for (int i = 0; i < 3; i++)
        says("r_dup", msg("ON", kRed), o, true);

    //Events are emitted in message order: once the witness OFF is announced,
    //a duplicate announced by the messages before it would already be counted.
    says("r_dup", msg("OFF", kRed), o, false);
    ExternProcSpawn::runLoopUntil([&]()
                                  {
        return n.lastOff;
    },
                                  2000);
    EXPECT_EQ(2, n.changes);
}

TEST_F(MqttRGBTest, TheFirstOnWithoutAnyColorIsWhite)
{
    IOBase *o = make("r_white", z2m("r_white", true));
    ASSERT_NE(nullptr, o);

    says("r_white", "{\"state\":\"ON\"}", o, true);
    EXPECT_EQ(ColorValue(255, 255, 255).toString(), o->get_value_string());
}

TEST_F(MqttRGBTest, OnWithoutColorLightsAnOffLightWithItsLastColor)
{
    IOBase *o = make("r_relight", z2m("r_relight", true));
    ASSERT_NE(nullptr, o);

    says("r_relight", msg("ON", kGreen), o, true);
    const std::string green = o->get_value_string();
    says("r_relight", msg("OFF", kGreen), o, false);
    says("r_relight", "{\"state\":\"ON\"}", o, true);
    EXPECT_EQ(green, o->get_value_string());

    //and the light can be switched off again
    o->set_value(false);
    Params pub;
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ("{\"state\": \"OFF\"}", pub["payload"]);
}

TEST_F(MqttRGBTest, ABlackColorOnAnOnDeviceKeepsTheLastColor)
{
    IOBase *o = make("r_black", z2m("r_black", true));
    ASSERT_NE(nullptr, o);

    says("r_black", msg("ON", kRed), o, true);
    const std::string red = o->get_value_string();

    //Messages are handled in order: once OFF is seen, the black ON was handled too.
    says("r_black", msg("ON", "\"color\":{\"x\":0.3,\"y\":0.3},\"brightness\":0"), o, true);
    says("r_black", msg("OFF", kRed), o, false);
    says("r_black", "{\"state\":\"ON\"}", o, true);
    EXPECT_EQ(red, o->get_value_string());
}

TEST_F(MqttRGBTest, TheIODocListsTheNewParameters)
{
    IOBase *o = make("r_doc", z2m("r_doc", true));
    ASSERT_NE(nullptr, o);

    const std::string doc = o->getDoc()->genDocJson().dump();
    for (const char *k: { "path_state", "on_value", "off_value", "data_on", "data_off" })
        EXPECT_NE(std::string::npos, doc.find(std::string("\"") + k + "\"")) << k;
}

namespace
{

Params z2mCt(const std::string &n, bool withState = true)
{
    Params p = z2m(n, withState);
    p.Add("path_color_temp", "color_temp");
    p.Add("data_color_temp", "{\"color_temp\":__##VALUE_COLOR_TEMP##__}");
    return p;
}

OutputLightRGB *rgb(IOBase *o)
{
    return dynamic_cast<OutputLightRGB *>(o);
}

const char *const kCtMsg = "{\"state\":\"ON\",\"color_mode\":\"color_temp\",\"color_temp\":250,"
                           "\"color\":{\"x\":0.38,\"y\":0.38},\"brightness\":254}";

} //namespace

TEST_F(MqttRGBTest, TheIODocListsTheColorTempParameters)
{
    IOBase *o = make("r_ctdoc", z2m("r_ctdoc", true));
    ASSERT_NE(nullptr, o);

    const std::string doc = o->getDoc()->genDocJson().dump();
    for (const char *k: { "path_color_temp", "data_color_temp", "color_temp_unit", "color_temp_min",
                          "color_temp_max", "path_color_mode" })
        EXPECT_NE(std::string::npos, doc.find(std::string("\"") + k + "\"")) << k;
}

TEST_F(MqttRGBTest, NoColorTempWithoutItsPath)
{
    IOBase *o = make("r_noct", z2m("r_noct", true));
    ASSERT_NE(nullptr, rgb(o));
    EXPECT_FALSE(rgb(o)->hasColorTemp());
}

TEST_F(MqttRGBTest, OnlyAColorTempLightWithoutStateWarnsAtLoad)
{
    ASSERT_TRUE(Utils::calaosLogger("mqtt")->isLevelEnabled(Logger::LOG_LEVEL_WARNING))
        << "the mqtt domain is muted, the warning cannot be observed";
    const std::string warning = "a white colour temperature cannot tell on from off";

    Params blind = z2m("r_ctnostate", false);
    blind.Add("path_color_temp", "color_temp");
    testing::internal::CaptureStdout();
    IOBase *o = make("r_ctnostate", blind);
    std::string out = testing::internal::GetCapturedStdout();
    ASSERT_NE(nullptr, rgb(o));
    EXPECT_NE(std::string::npos, out.find("r_ctnostate: no path_state, " + warning)) << out;

    Params stated = z2m("r_ctstate", true);
    stated.Add("path_color_temp", "color_temp");
    testing::internal::CaptureStdout();
    make("r_ctstate", stated);
    make("r_colouronly", z2m("r_colouronly", false));
    out = testing::internal::GetCapturedStdout();
    EXPECT_EQ(std::string::npos, out.find(warning)) << out;
}

TEST_F(MqttRGBTest, TheRangeIsTheBrokerRangeInKelvin)
{
    IOBase *o = make("r_range", z2mCt("r_range"));
    ASSERT_NE(nullptr, rgb(o));
    ASSERT_TRUE(rgb(o)->hasColorTemp());
    EXPECT_EQ(2000, rgb(o)->getColorTempMin());
    EXPECT_EQ(6667, rgb(o)->getColorTempMax());

    Params p = z2mCt("r_range2");
    p.Add("color_temp_min", "250");
    p.Add("color_temp_max", "370");
    IOBase *o2 = make("r_range2", p);
    EXPECT_EQ(2703, rgb(o2)->getColorTempMin());
    EXPECT_EQ(4000, rgb(o2)->getColorTempMax());
}

TEST_F(MqttRGBTest, SetCtPublishesMiredAloneAfterTurningOn)
{
    IOBase *o = make("r_setct", z2mCt("r_setct"));
    ASSERT_NE(nullptr, o);

    //Off: set_ct must light the lamp first, and never send color with color_temp.
    o->set_value(std::string("set_ct 2700"));
    Params pub;
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ("t/r_setct/set", pub["topic"]);
    EXPECT_EQ("{\"state\": \"ON\"}", pub["payload"]);
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ("{\"color_temp\":370}", pub["payload"]);
    EXPECT_FALSE(nextPublish(pub, 200)) << pub["payload"];
}

TEST_F(MqttRGBTest, SetCtIsClampedAndOnlyPublishedOnceOn)
{
    IOBase *o = make("r_clamp", z2mCt("r_clamp"));
    ASSERT_NE(nullptr, o);
    says("r_clamp", msg("ON", kRed), o, true);

    o->set_value(std::string("set_ct 10000"));
    Params pub;
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ("{\"color_temp\":150}", pub["payload"]);
    EXPECT_FALSE(nextPublish(pub, 200)) << pub["payload"];

    o->set_value(std::string("set_ct warm"));
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ("{\"color_temp\":370}", pub["payload"]);
}

TEST_F(MqttRGBTest, SetCtInKelvinUnitPublishesKelvin)
{
    Params p = z2mCt("r_kelvin");
    p.Add("color_temp_unit", "kelvin");
    p.Add("color_temp_min", "2200");
    p.Add("color_temp_max", "6500");
    IOBase *o = make("r_kelvin", p);
    ASSERT_NE(nullptr, rgb(o));
    EXPECT_EQ(2200, rgb(o)->getColorTempMin());
    EXPECT_EQ(6500, rgb(o)->getColorTempMax());
    says("r_kelvin", msg("ON", kRed), o, true);

    o->set_value(std::string("set_ct 1000"));
    Params pub;
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ("{\"color_temp\":2200}", pub["payload"]);

    brokerSays("t/r_kelvin", "{\"state\":\"ON\",\"color_mode\":\"color_temp\",\"color_temp\":3000}",
               [&]()
               {
        return rgb(o)->getColorTemp() == 3000;
    });
}

TEST_F(MqttRGBTest, AColorTempMessageSwitchesToTempModeAndStaysOn)
{
    IOBase *o = make("r_ctmode", z2mCt("r_ctmode"));
    ASSERT_NE(nullptr, rgb(o));
    says("r_ctmode", msg("ON", kRed), o, true);
    EXPECT_FALSE(rgb(o)->isColorTempMode());

    brokerSays("t/r_ctmode", kCtMsg, [&]()
               {
        return rgb(o)->isColorTempMode();
    });
    EXPECT_EQ(4000, rgb(o)->getColorTemp());
    EXPECT_TRUE(o->get_value_bool());
    EXPECT_EQ(ColorValue::fromKelvin(4000).toString(), o->get_value_string());

    //x/y in the message do not mean color mode: only color_mode does.
    brokerSays("t/r_ctmode", "{\"state\":\"ON\",\"color_mode\":\"xy\",\"color\":{\"x\":0.7,\"y\":0.3},"
                             "\"brightness\":254}",
               [&]()
               {
        return !rgb(o)->isColorTempMode();
    });
    EXPECT_TRUE(o->get_value_bool());
    EXPECT_NE(ColorValue::fromKelvin(4000).toString(), o->get_value_string());
}

TEST_F(MqttRGBTest, AColorTempChangeAloneIsAnnounced)
{
    IOBase *o = make("r_ctemit", z2mCt("r_ctemit"));
    ASSERT_NE(nullptr, rgb(o));
    says("r_ctemit", kCtMsg, o, true);

    int changes = 0;
    sigc::connection c = EventManager::Instance().newEvent.connect([&](const CalaosEvent &ev)
                                                                   {
        const Json j = ev.toJson();
        if (ev.getType() == CalaosEvent::EventIOChanged && j.at("data").value("id", "") == "r_ctemit")
            changes++;
    });
    brokerSays("t/r_ctemit", "{\"state\":\"ON\",\"color_mode\":\"color_temp\",\"color_temp\":370}",
               [&]()
               {
        return rgb(o)->getColorTemp() == 2703;
    });
    c.disconnect();
    EXPECT_EQ(1, changes);
    EXPECT_TRUE(o->get_value_bool());
}

TEST_F(MqttRGBTest, SetColorGoesBackToColorMode)
{
    IOBase *o = make("r_back", z2mCt("r_back"));
    ASSERT_NE(nullptr, rgb(o));
    says("r_back", kCtMsg, o, true);
    ASSERT_TRUE(rgb(o)->isColorTempMode());

    o->set_value(std::string("set #FF0000"));
    Params pub;
    ASSERT_TRUE(nextPublish(pub));
    EXPECT_EQ(std::string::npos, pub["payload"].find("color_temp")) << pub["payload"];
    EXPECT_NE(std::string::npos, pub["payload"].find("color")) << pub["payload"];
}

TEST_F(MqttRGBTest, AColorTempChangeWhileOffIsAnnounced)
{
    IOBase *o = make("r_ctoff", z2mCt("r_ctoff"));
    ASSERT_NE(nullptr, rgb(o));

    ChangeLog log("r_ctoff");
    says("r_ctoff", msg("OFF", kRed), o, false);
    //Still off with the same color: only the temperature can announce this one.
    brokerSays("t/r_ctoff", "{\"state\":\"OFF\",\"color_mode\":\"color_temp\",\"color_temp\":370}",
               [&]()
               {
        return rgb(o)->getColorTemp() == 2703;
    });
    EXPECT_FALSE(o->get_value_bool());
    EXPECT_TRUE(rgb(o)->isColorTempMode());

    //Events are emitted in message order: once the witness ON is announced,
    //the off temperature change before it would already be counted.
    says("r_ctoff", msg("ON", kRed), o, true);
    log.settleUntil([&]()
                    {
        return !log.events.empty() && log.events.back().value("state", "") != "0";
    });
    ASSERT_EQ(3u, log.events.size());
    const Json &ct = log.events[1];
    EXPECT_EQ("0", ct.value("state", ""));
    EXPECT_EQ(Json(2703), ct.value("color_temp", Json()));
    EXPECT_EQ(Json("temp"), ct.value("color_mode", Json()));
}

TEST_F(MqttRGBTest, TheChangeEventCarriesTheColorTempAsIntegers)
{
    IOBase *o = make("r_ctev", z2mCt("r_ctev"));
    ASSERT_NE(nullptr, rgb(o));

    ChangeLog log("r_ctev");
    says("r_ctev", kCtMsg, o, true);
    log.settleUntil([&]()
                    {
        return !log.events.empty();
    });
    ASSERT_FALSE(log.events.empty());
    const Json &d = log.events.back();
    EXPECT_EQ(Json(4000), d.value("color_temp", Json()));
    EXPECT_EQ(Json(2000), d.value("color_temp_min", Json()));
    EXPECT_EQ(Json(6667), d.value("color_temp_max", Json()));
    EXPECT_EQ(Json("temp"), d.value("color_mode", Json()));
    EXPECT_EQ(Json(o->get_value_string()), d.value("state", Json()));
}

TEST_F(MqttRGBTest, TheChangeEventHasNoColorTempWithoutItsPath)
{
    IOBase *o = make("r_noctev", z2m("r_noctev", true));
    ASSERT_NE(nullptr, o);

    ChangeLog log("r_noctev");
    says("r_noctev", msg("ON", kRed), o, true);
    log.settleUntil([&]()
                    {
        return !log.events.empty();
    });
    ASSERT_FALSE(log.events.empty());
    for (const char *k: { "color_temp", "color_temp_min", "color_temp_max", "color_mode" })
        EXPECT_FALSE(log.events.back().contains(k)) << k;
}

TEST_F(MqttRGBTest, TheApiItemCarriesTheColorTempAsIntegers)
{
    IOBase *o = make("r_ctapi", z2mCt("r_ctapi"));
    ASSERT_NE(nullptr, rgb(o));

    JsonApi api;
    Json before;
    api.buildJsonIO(o, before);
    //Unknown until the light reports it, the range and mode are known already
    EXPECT_FALSE(before.contains("color_temp"));
    EXPECT_EQ(Json(2000), before.value("color_temp_min", Json()));
    EXPECT_EQ(Json(6667), before.value("color_temp_max", Json()));
    EXPECT_EQ(Json("color"), before.value("color_mode", Json()));

    says("r_ctapi", kCtMsg, o, true);
    Json jio;
    api.buildJsonIO(o, jio);
    EXPECT_EQ(Json(4000), jio.value("color_temp", Json()));
    EXPECT_EQ(Json("temp"), jio.value("color_mode", Json()));
    EXPECT_EQ(Json("r_ctapi"), jio.value("id", Json()));

    //The screen config only gets the bounds: the state has its own message
    Json dev;
    api.buildJsonIO(o, dev, JsonApi::IoProjection::DeviceConfig);
    EXPECT_EQ(Json(2000), dev.value("color_temp_min", Json()));
    EXPECT_EQ(Json(6667), dev.value("color_temp_max", Json()));
    EXPECT_FALSE(dev.contains("color_temp"));
    EXPECT_FALSE(dev.contains("color_mode"));
}

TEST_F(MqttRGBTest, TheApiItemHasNoColorTempWithoutItsPath)
{
    IOBase *o = make("r_noctapi", z2m("r_noctapi", true));
    ASSERT_NE(nullptr, o);
    says("r_noctapi", msg("ON", kRed), o, true);

    JsonApi api;
    Json jio;
    api.buildJsonIO(o, jio);
    EXPECT_EQ(Json("r_noctapi"), jio.value("id", Json()));
    for (const char *k: { "color_temp", "color_temp_min", "color_temp_max", "color_mode" })
        EXPECT_FALSE(jio.contains(k)) << k;
}

TEST_F(MqttRGBTest, SetCtPresetsAndOutOfRangeValuesAreClamped)
{
    //3333..5000 K: warm and cold fall outside, neutral inside
    Params p = z2mCt("r_presets");
    p.Add("color_temp_min", "200");
    p.Add("color_temp_max", "300");
    IOBase *o = make("r_presets", p);
    ASSERT_NE(nullptr, rgb(o));
    EXPECT_EQ(3333, rgb(o)->getColorTempMin());
    EXPECT_EQ(5000, rgb(o)->getColorTempMax());
    says("r_presets", msg("ON", kRed), o, true);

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

TEST_F(MqttRGBTest, ABadColorTempConfigOrPayloadIsTolerated)
{
    Params p = z2m("r_ctbad", true);
    p.Add("path_color_temp", "color_temp");
    p.Add("color_temp_min", "500");
    p.Add("color_temp_max", "150");
    IOBase *o = make("r_ctbad", p);
    ASSERT_NE(nullptr, rgb(o));
    EXPECT_EQ(2000, rgb(o)->getColorTempMin());
    EXPECT_EQ(6667, rgb(o)->getColorTempMax());

    Params zero = z2m("r_ctzero", true);
    zero.Add("path_color_temp", "color_temp");
    zero.Add("color_temp_min", "0");
    zero.Add("color_temp_max", "-5");
    IOBase *z = make("r_ctzero", zero);
    ASSERT_NE(nullptr, rgb(z));
    EXPECT_EQ(2000, rgb(z)->getColorTempMin());
    EXPECT_EQ(6667, rgb(z)->getColorTempMax());

    says("r_ctbad", msg("ON", kRed), o, true);

    //Without data_color_temp, set_ct has nothing to publish
    o->set_value(std::string("set_ct 3000"));
    Params pub;
    EXPECT_FALSE(nextPublish(pub, 200)) << pub["payload"];

    //A color change tells the message was read
    const std::string red = o->get_value_string();
    brokerSays("t/r_ctbad", "{\"state\":\"ON\",\"color_temp\":\"abc\"," + std::string(kGreen) + "}",
               [&]()
               {
        return o->get_value_string() != red;
    });
    brokerSays("t/r_ctbad", "{\"state\":\"ON\",\"color_temp\":0," + std::string(kRed) + "}",
               [&]()
               {
        return o->get_value_string() == red;
    });
    EXPECT_FALSE(rgb(o)->isColorTempKnown());
}

TEST_F(MqttRGBTest, AnIdenticalColorTempIsNotAnnouncedTwice)
{
    IOBase *o = make("r_ctdup", z2mCt("r_ctdup"));
    ASSERT_NE(nullptr, rgb(o));

    ChangeCounter n("r_ctdup", o);
    says("r_ctdup", kCtMsg, o, true);
    ASSERT_EQ(4000, rgb(o)->getColorTemp());
    brokerSays("t/r_ctdup", kCtMsg, []()
               {
        return true;
    });

    //Witness OFF: events come in message order, a duplicate would already be counted
    says("r_ctdup", msg("OFF", kRed), o, false);
    ExternProcSpawn::runLoopUntil([&]()
                                  {
        return n.lastOff;
    },
                                  2000);
    EXPECT_EQ(2, n.changes);
    EXPECT_EQ(4000, rgb(o)->getColorTemp());
}

TEST_F(MqttRGBTest, AnUnknownColorModeKeepsTheCurrentMode)
{
    IOBase *o = make("r_ctmode", z2mCt("r_ctmode"));
    ASSERT_NE(nullptr, rgb(o));
    says("r_ctmode", kCtMsg, o, true);
    ASSERT_TRUE(rgb(o)->isColorTempMode());

    brokerSays("t/r_ctmode",
               "{\"state\":\"ON\",\"color_mode\":\"rgb\",\"color_temp\":370," + std::string(kRed) + "}",
               [&]()
               {
        return rgb(o)->getColorTemp() == 2703;
    });
    EXPECT_TRUE(rgb(o)->isColorTempMode());

    Params bp;
    bp.Add("host", kHost);
    bp.Add("port", kPort);
    MqttCtrl *ctrl = MqttBrokersList::Instance().get_ctrl(bp);
    ASSERT_NE(nullptr, ctrl);
    EXPECT_EQ(MqttCtrl::ColorMode::Unknown, ctrl->getValueColorMode(z2mCt("r_ctmode")));
}

TEST_F(MqttRGBTest, NoColorModeWithoutAMessageToReadItFrom)
{
    Params bp;
    bp.Add("host", kHost);
    bp.Add("port", kPort);
    MqttCtrl *ctrl = MqttBrokersList::Instance().get_ctrl(bp);
    ASSERT_NE(nullptr, ctrl);

    Params noTopic = z2mCt("r_nomsg");
    noTopic.Delete("topic_sub");
    EXPECT_EQ(MqttCtrl::ColorMode::Unknown, ctrl->getValueColorMode(noTopic));
    EXPECT_EQ(MqttCtrl::ColorMode::Unknown, ctrl->getValueColorMode(z2mCt("r_never_received")));
}

namespace
{

Params probeParams(const std::string &id)
{
    return { { "id", id }, { "name", id }, { "type", "Test" }, { "enabled", "true" }, { "visible", "true" } };
}

template <typename T>
T *addProbe(const std::string &id, Room *room)
{
    Params p = probeParams(id);
    T *io = new T(p);
    room->AddIO(io);
    ListeRoom::Instance().addIOHash(io);
    return io;
}

//A light with colour temperature but no driver support for set_ct
class NoCtRGB: public OutputLightRGB
{
public:
    NoCtRGB(Params &p):
        OutputLightRGB(p)
    {
        enableColorTemp(2000, 6500, false);
    }

protected:
    void setColorReal(const ColorValue &, bool) override {}
};

//A light without real state: the base class reports set_ct itself
class OptimisticCtRGB: public OutputLightRGB
{
public:
    int sent = 0;

    OptimisticCtRGB(Params &p):
        OutputLightRGB(p)
    {
        enableColorTemp(2000, 6500, false);
    }

protected:
    void setColorReal(const ColorValue &, bool) override {}
    bool set_ct_real(int kelvin) override
    {
        sent = kelvin;
        return true;
    }
};

} //namespace

TEST_F(MqttRGBTest, SetCtIsRefusedWhenTheDriverCannotSendIt)
{
    NoCtRGB *o = addProbe<NoCtRGB>("r_probe_noct", firstRoom());
    ASSERT_TRUE(o->hasColorTemp());
    EXPECT_FALSE(o->set_value(std::string("set_ct 3000")));
    EXPECT_FALSE(o->isColorTempKnown());
}

//set_ct is declared only where the driver can send it: the base class docs
//must stay free of it, or the installer offers it on KNX, Hue, OLA...
TEST_F(MqttRGBTest, SetCtIsDocumentedOnlyOnTheMqttLight)
{
    NoCtRGB *plain = addProbe<NoCtRGB>("r_probe_doc", firstRoom());
    const std::string plainDoc = plain->getDoc()->genDocJson().dump();
    EXPECT_EQ(std::string::npos, plainDoc.find("set_ct")) << plainDoc;

    IOBase *o = make("r_docct", z2mCt("r_docct"));
    ASSERT_NE(nullptr, o);
    const std::string doc = o->getDoc()->genDocJson().dump();
    EXPECT_NE(std::string::npos, doc.find("\"set_ct 2700\"")) << doc;
    EXPECT_NE(std::string::npos, doc.find("\"set_ct warm\"")) << doc;
}

TEST_F(MqttRGBTest, WithoutRealStateSetCtIsReportedAtOnce)
{
    OptimisticCtRGB *o = addProbe<OptimisticCtRGB>("r_probe_opt", firstRoom());
    ChangeCounter n("r_probe_opt");

    EXPECT_TRUE(o->set_value(std::string("set_ct 3000")));
    EXPECT_EQ(3000, o->sent);
    EXPECT_TRUE(o->isColorTempKnown());
    EXPECT_EQ(3000, o->getColorTemp());
    EXPECT_TRUE(o->isColorTempMode());
    n.settle(1);
    EXPECT_EQ(1, n.changes);

    EXPECT_TRUE(o->set_value(std::string("set_ct 10000")));
    EXPECT_EQ(6500, o->sent);
    EXPECT_EQ(6500, o->getColorTemp());
}

int main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    const int ret = RUN_ALL_TESTS();

    CalaosTest::ExternProcSpawn::teardown();

    fflush(nullptr);
    _exit(ret);
}
