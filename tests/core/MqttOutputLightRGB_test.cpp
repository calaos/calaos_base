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

#include "CalaosCoreFixture.h"
#include "ExternProc.h"
#include "ExternProcSpawnHarness.h"
#include "MqttBrokersList.h"
#include "MqttCtrl.h"
#include "EventManager.h"
#include "MqttWire.h"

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

int main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    const int ret = RUN_ALL_TESTS();

    CalaosTest::ExternProcSpawn::teardown();

    fflush(nullptr);
    _exit(ret);
}
