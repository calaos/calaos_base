#include <json.hpp>
#include <utility>
#include <algorithm>
#include <cmath>

#include "Utils.h"
#include "IOFactory.h"
#include "MqttCtrl.h"
#include "MqttWire.h"
#include "JsonPath.h"
#include "Prefix.h"
#include "Params.h"
#include "ExpressionEvaluator.h"

using namespace Calaos;

MqttCtrl::MqttCtrl(const Params &params)
{
    string host, port, keepalive;

    //use default parameters if not set from config
    MqttWire::resolveBroker(params, host, port, keepalive);

    cDebugDom("mqtt") << "New MQTT external process " << host << ":" << port;
    process = new ExternProcServer("mqtt");
    exe = Prefix::Instance().binDirectoryGet() + "/calaos_mqtt";

    /* NO ARGUMENT AT ALL. The broker configuration carries the password and
     * /proc/<pid>/cmdline is mode 444, so it goes over the socket as the first
     * message - the channel ReolinkCtrl already uses for its camera
     * credentials. It is written again on every connection because a
     * relaunched sidecar starts out knowing nothing. */
    const Params cfg = params;

    process->processConnected.connect([=]()
    {
        process->sendMessage(MqttWire::encodeConfig(cfg));
    });

    process->processExited.connect([=]()
    {
        //restart process when stopped
        cWarningDom("process") << "process exited, restarting...";
        process->startProcess(exe, "mqtt");
    });

    process->messageReceived.connect([=](const string &msg)
    {
        Params p;

        if (!MqttWire::decodeMessage(msg, p))
        {
            //A frame this end could not read was written by the same sender as
            //one it can, and an mqtt payload is whatever a third party device
            //published. WARNING prints on a stock install, so only the size
            //crosses: it is what separates a sidecar talking nonsense from one
            //that has gone quiet.
            cWarningDom("mqtt") << "Error parsing json message from sub process ("
                                << msg.size() << " bytes)";
            return;
        }

        if (p["action"] == MqttWire::brokerConnectedAction())
        {
            brokerConnected();
            return;
        }

        cDebugDom("mqtt") << "Topic :  " << p["topic"] << " payload : " << p["payload"];

        // Set or replace the message
        storeMessage(p["topic"], p["payload"]);

        vector<uint64_t> matching;
        for (const auto &it: subscribers)
        {
            if (topicMatchesSubscription(it.second.topic, p["topic"]))
                matching.push_back(it.first);
        }

        //A callback may delete an IO, its own included: each one is looked up
        //again, and called through a copy that outlives its entry.
        replaying = p["retain"] == "true";
        for (uint64_t id: matching)
        {
            auto it = subscribers.find(id);
            if (it == subscribers.end())
                continue;
            cDebugDom("mqtt") << "New message received on topic " << msg;
            MsgReceivedSignal callback = it->second.callback;
            callback(p["topic"], p["payload"]);
        }
        replaying = false;
    });

    process->startProcess(exe, "mqtt");
}

MqttCtrl::~MqttCtrl()
{
    //Its handlers capture `this`.
    delete process;
}

void MqttCtrl::storeMessage(const string &topic, const string &payload)
{
    //T3.35b. Extracted so that the only way a message enters this object has a
    //name, and so that the error-flag suite can drive getValue() without a
    //broker. Behaviour identical to the assignment it replaces.
    messages[topic] = payload;
}

MqttCtrl::Subscription::Subscription(MqttCtrl *c, uint64_t i):
    ctrl(c),
    ctrlAlive(c->alive),
    id(i)
{
}

MqttCtrl::Subscription::Subscription(Subscription &&other) noexcept:
    ctrl(std::exchange(other.ctrl, nullptr)),
    ctrlAlive(std::move(other.ctrlAlive)),
    id(std::exchange(other.id, 0))
{
}

MqttCtrl::Subscription &MqttCtrl::Subscription::operator=(Subscription &&other) noexcept
{
    if (this != &other)
    {
        reset();
        ctrl = std::exchange(other.ctrl, nullptr);
        ctrlAlive = std::move(other.ctrlAlive);
        id = std::exchange(other.id, 0);
    }
    return *this;
}

void MqttCtrl::Subscription::reset()
{
    if (active())
    {
        ctrl->subscribers.erase(id);
        ctrl->stateRequests.erase(id);
    }
    ctrl = nullptr;
    ctrlAlive.reset();
    id = 0;
}

bool MqttCtrl::Subscription::active() const
{
    return ctrl && !ctrlAlive.expired();
}

MqttCtrl::Subscription MqttCtrl::subscribeTopic(const string &topic, MsgReceivedSignal callback)
{
    cDebugDom("mqtt") << "subscribeTopic : " << topic;
    if (topic == "")
    {
        cErrorDom("mqtt") << "Topic is empty !";
        return Subscription();
    }

    //The broker side keeps its subscription: the sidecar subscribes to "#".
    const uint64_t id = nextSubscriptionId++;
    subscribers[id] = { topic, callback };
    return Subscription(this, id);
}

size_t MqttCtrl::subscriptionCount(const string &topic) const
{
    size_t n = 0;
    for (const auto &it: subscribers)
    {
        if (it.second.topic == topic)
            n++;
    }
    return n;
}

void MqttCtrl::publishTopic(const string topic, const string payload)
{
    process->sendMessage(MqttWire::encodeMessage(topic, payload));
}

MqttCtrl::Subscription MqttCtrl::addStateRequest(const string &topic, const string &payload,
                                                 std::function<void()> sent)
{
    if (topic.empty())
        return Subscription();

    const uint64_t id = nextSubscriptionId++;
    stateRequests[id] = { topic, payload, sent };
    return Subscription(this, id);
}

void MqttCtrl::brokerConnected()
{
    cInfoDom("mqtt") << "Connected to the broker, requesting the state of "
                     << stateRequests.size() << " devices";
    const uint64_t round = ++stateRequestRound;
    //The first one also waits: the broker is replaying its retained messages
    lifetime.singleShot(stateRequestSpacing, [this, round]()
                        {
        sendStateRequest(round, 0);
    });
}

void MqttCtrl::sendStateRequest(uint64_t round, uint64_t after)
{
    if (round != stateRequestRound)
        return;

    //Requests dropped meanwhile are skipped, ids only grow
    auto it = stateRequests.upper_bound(after);
    if (it == stateRequests.end())
        return;

    const uint64_t id = it->first;
    publishTopic(it->second.topic, it->second.payload);
    std::function<void()> sent = it->second.sent;
    if (sent)
        sent();

    lifetime.singleShot(stateRequestSpacing, [this, round, id]()
                        {
        sendStateRequest(round, id);
    });
}

string MqttCtrl::getValueJson(const Params &params, string path, string payload)
{
    bool err = false;
    return getValueJson(params, path, payload, err);
}

string MqttCtrl::getValueJson(const Params &params, string path, string payload, bool &err)
{
    string value;

    err = false;

    // If path is empty, treat payload as direct raw value
    if (path.empty())
    {
        cDebugDom("mqtt") << "Path is empty, returning raw payload value";
        value = payload;

        cDebugDom("mqtt") << "Returning value: " << value;
        return value;
    }

    // Original JSON parsing logic for non-empty paths.
    // Non throwing form: the payload comes from a third party device.
    const Json root = Json::parse(payload, nullptr, /*allow_exceptions=*/false);

    if (root.is_discarded())
    {
        err = true;
        //Not a drift of the wire: any device publishing something that is not
        //json on a topic an IO names lands here, on an ordinary read.
        cWarningDom("mqtt") << "Error parsing mqtt payload ("
                            << payload.size() << " bytes)";
        return string();
    }

    //T3.37. The ~55 line path parser that used to sit here, and again in
    //WebCtrl::getValueJson(), now lives once in IO/JsonPath.h. Everything
    //above this line is what is genuinely MQTT's: where the document comes
    //from, and the empty-path shortcut that hands back the raw payload -
    //a divergence from the Web copy that T3.29 froze by test and T3.37 kept
    //on purpose (JsonPath.h explains why it is not a parser concern).
    err = !JsonPath::resolve(root, path, value);

    return value;
}

string MqttCtrl::getValue(const Params &params, bool &err, string topic_param, string path_param)
{
    string type = params["type"];

    if (!params.Exists(topic_param))
    {
        cDebugDom("mqtt") << "Topic does not exists \"" << topic_param << "\" in params";
        err = true;
        return "";
    }

    string payload = messages[params[topic_param]];

    if (payload.empty())
    {
        cDebugDom("mqtt") << "No message received for topic " << params[topic_param] << " yet";
        err = true;
        return "";
    }
    //T3.35b. `err` used to be cleared HERE, unconditionally, and getValueJson()
    //was then free to fail: `battery_path = "["` crossed the caller's
    //`if (!err)` with an empty value in hand. The flag now comes from the
    //parser itself.
    return getValueJson(params, params[path_param], payload, err);
}

double MqttCtrl::getValueDouble(const Params &params, bool &err)
{
    double val = 0;
    string value;
    err = true;

    value = getValue(params, err, "topic_sub");
    if (err)
        return val;

    if (Utils::is_of_type<double>(value) && !value.empty())
        Utils::from_string(value, val);
    else
        //T3.35b. This branch used to leave `err` at whatever getValue() had
        //set - false - so a value that is not a number was reported as a
        //successful reading of 0.
        err = true;

    return val;
}

ColorValue MqttCtrl::getValueColor(const Params &params, bool &err)
{
    /* T3.35b. Three corrections, all the same defect seen from three sides.
     *
     *  - x, y and b are INITIALISED. They were not, and no error flag could
     *    have saved them: `err` was CLEARED by any ONE of the three reads
     *    succeeding, so a device whose path_x is mistyped and whose path_y is
     *    not left err false and handed fromXYBrightness() an uninitialised x.
     *    That is true with or without T3.25, which is why this site is closed
     *    here and not left to it.
     *  - `err` is now the AND of the three reads, not their OR. All three
     *    parameters are declared MANDATORY in the ioDoc of MqttOutputLightRGB;
     *    a colour built out of two of them is not a colour, and
     *    MqttOutputLightRGB::readValue() reads err as "ignore this update",
     *    which is the right answer.
     *  - each value is checked for being a NUMBER, not merely for having been
     *    read: a path landing on an object answers the marker "object{}".
     */
    string value;
    double x = 0, y = 0;
    int b = 0;
    bool e = true;

    err = true;

    value = getValue(params, e, "topic_sub", "path_x");
    if (e || value.empty() || !Utils::is_of_type<double>(value))
        return {};
    Utils::from_string(value, x);

    value = getValue(params, e, "topic_sub", "path_y");
    if (e || value.empty() || !Utils::is_of_type<double>(value))
        return {};
    Utils::from_string(value, y);

    value = getValue(params, e, "topic_sub", "path_brightness");
    if (e || value.empty() || !Utils::is_of_type<int>(value))
        return {};
    Utils::from_string(value, b);

    err = false;

    return ColorValue::fromXYBrightness(x, y, b / 255.0);
}

bool MqttCtrl::readStatusNumber(const string &value, double &out)
{
    //T3.35b. Utils::from_string() does not write its destination on a blank
    //string - its stream sentry fails before num_get runs - and returns
    //iss.eof(), which is TRUE for that very string. Its return code therefore
    //cannot be used to detect the case; the string has to be checked first.
    if (value.empty() || !Utils::is_of_type<double>(value))
        return false;

    Utils::from_string(value, out);
    return true;
}

string MqttCtrl::renderData(const string &tmpl, const string &val)
{
    //A JSON template needs the value escaped, or a quote in it breaks the
    //document. Plain templates are sent as is.
    string escaped = val;

    const auto first = tmpl.find_first_not_of(" \t\r\n");
    if (first != string::npos &&
        (tmpl[first] == '{' || tmpl[first] == '[' || tmpl[first] == '"'))
    {
        const string quoted = Json(val).dump(-1, ' ', false, Json::error_handler_t::replace);
        escaped = quoted.substr(1, quoted.size() - 2);
    }

    string data = tmpl;
    replace_str(data, "__##VALUE##__", escaped);
    return data;
}

void MqttCtrl::setValueString(const Params &params, string val)
{
    string topic = params["topic_pub"];

    if (!params.Exists("data"))
    {
        cErrorDom("mqtt") << "No data provided in configuration IO";
        return;
    }

    const string data = renderData(params["data"], val);

    cDebugDom("mqtt") << "Publish " << data << " on topic" << topic;

    publishTopic(topic, data);
}

void MqttCtrl::setValue(const Params &params, bool val)
{
    string on_value = "on";
    string off_value = "off";
    string topic = params["topic_pub"];
    string data;

    if (params.Exists("on_value"))
        on_value = params["on_value"];

    if (params.Exists("off_value"))
        off_value = params["off_value"];

    if (params.Exists("data"))
    {
        data = params["data"];
        replace_str(data, "__##VALUE##__", val ? on_value : off_value);
    }
    else
    {
        cErrorDom("mqtt") << "No data provided in configuration IO";
        return;
    }

    cDebugDom("mqtt") << "Publish " << data << " on topic" << topic;

    publishTopic(topic, data);
}

void MqttCtrl::setValueInt(const Params &params, int val, string dataParam)
{
    string topic = params["topic_pub"];
    string data;

    if (params.Exists(dataParam))
    {
        data = params[dataParam];
        //T3.35b. Initialised at their declaration: a coeff_a that EXISTS but
        //is not a number left Utils::from_string() with nothing to say and the
        //multiplication below read an uninitialised double.
        double coeff_a = 1.0, coeff_b = 0.0;
        if (params.Exists("coeff_a"))
            Utils::from_string(params["coeff_a"], coeff_a);

        if (params.Exists("coeff_b"))
            Utils::from_string(params["coeff_b"], coeff_b);


        replace_str(data, "__##VALUE##__", Utils::to_string((int)(val * coeff_a + coeff_b)));
    }
    else
    {
        cErrorDom("mqtt") << "No data provided in configuration IO";
        return;
    }

    cDebugDom("mqtt") << "Publish " << data << " on topic" << topic;

    publishTopic(topic, data);
}

void MqttCtrl::setValueColor(const Params &params, ColorValue val)
{
    string data;
    string topic = params["topic_pub"];

    if (params.Exists("data"))
    {
        data = params["data"];
        replace_str(data, "__##VALUE_R##__", Utils::to_string(val.getRed()));
        replace_str(data, "__##VALUE_G##__", Utils::to_string(val.getGreen()));
        replace_str(data, "__##VALUE_B##__", Utils::to_string(val.getBlue()));
        double x, y, b;
        val.toXYBrightness(x, y, b);
        replace_str(data, "__##VALUE_X##__", Utils::to_string(x));
        replace_str(data, "__##VALUE_Y##__", Utils::to_string(y));
        replace_str(data, "__##VALUE_BRIGHTNESS##__", Utils::to_string(b * 255.0));
        replace_str(data, "__##VALUE_HEX##__", val.toString());
    }
    else
    {
        cErrorDom("mqtt") << "No data provided in configuration IO";
        return;
    }

    cDebugDom("mqtt") << "Publish " << data << " on topic" << topic;

    publishTopic(topic, data);
}

static bool colorTempInKelvin(const Params &params)
{
    return params.Exists("color_temp_unit") && params["color_temp_unit"] == "kelvin";
}

//Broker bounds, in the broker unit
static void colorTempBrokerRange(const Params &params, int &lo, int &hi)
{
    const bool kelvin = colorTempInKelvin(params);
    lo = kelvin ? 2000 : 150;
    hi = kelvin ? 6667 : 500;
    //A bound <= 0 has no kelvin equivalent: keep the default
    int v = 0;
    if (params.Exists("color_temp_min") && Utils::from_string(params["color_temp_min"], v) && v > 0)
        lo = v;
    v = 0;
    if (params.Exists("color_temp_max") && Utils::from_string(params["color_temp_max"], v) && v > 0)
        hi = v;
    if (lo > hi)
        std::swap(lo, hi);
}

void MqttCtrl::colorTempDoc(IODoc *ioDoc)
{
    ioDoc->paramAdd("path_color_temp", _("Path of the colour temperature in the received message, for example `color_temp` with zigbee2mqtt. "
                                         "Colour temperature support is enabled only when this is set."),
                    IODoc::TYPE_STRING, false);
    ioDoc->paramAdd("data_color_temp", _("Payload published to set the colour temperature, for example {\"color_temp\":__##VALUE_COLOR_TEMP##__}. "
                                         "__##VALUE_COLOR_TEMP##__ is replaced by the value in the unit of color_temp_unit."),
                    IODoc::TYPE_STRING, false);
    Params units;
    units.Add("mired", _("mired"));
    units.Add("kelvin", _("kelvin"));
    ioDoc->paramAddList("color_temp_unit", _("Unit of the colour temperature on the broker. Default: mired"), false, units, "mired");
    ioDoc->paramAdd("color_temp_min", _("Lowest colour temperature accepted by the light, in color_temp_unit. Default: 150 mired, or 2000 kelvin"),
                    IODoc::TYPE_INT, false);
    ioDoc->paramAdd("color_temp_max", _("Highest colour temperature accepted by the light, in color_temp_unit. Default: 500 mired, or 6667 kelvin"),
                    IODoc::TYPE_INT, false);

    //Declared here and not on the light base classes: only these drivers can send it.
    ioDoc->actionAdd("set_ct 2700", _("Set the colour temperature in kelvin, clamped to the range of the light. Only for lights with colour temperature support"));
    ioDoc->actionAdd("set_ct warm", _("Set the colour temperature to a preset: warm (2700 K), neutral (4000 K) or cold (6500 K)"));
}

void MqttCtrl::colorTempRange(const Params &params, int &minKelvin, int &maxKelvin)
{
    int lo, hi;
    colorTempBrokerRange(params, lo, hi);
    if (colorTempInKelvin(params))
    {
        minKelvin = lo;
        maxKelvin = hi;
        return;
    }
    //A higher mired is a warmer light: the bounds swap
    minKelvin = ColorValue::miredToKelvin(hi);
    maxKelvin = ColorValue::miredToKelvin(lo);
}

void MqttCtrl::setValueColorTemp(const Params &params, int kelvin)
{
    if (!params.Exists("data_color_temp"))
    {
        cErrorDom("mqtt") << "No data_color_temp provided in configuration IO";
        return;
    }

    int lo, hi;
    colorTempBrokerRange(params, lo, hi);
    int v = colorTempInKelvin(params) ? kelvin : ColorValue::kelvinToMired(kelvin);
    v = std::clamp(v, lo, hi);

    string data = params["data_color_temp"];
    replace_str(data, "__##VALUE_COLOR_TEMP##__", Utils::to_string(v));

    cDebugDom("mqtt") << "Publish " << data << " on topic" << params["topic_pub"];
    publishTopic(params["topic_pub"], data);
}

int MqttCtrl::getValueColorTemp(const Params &params, bool &err)
{
    const string value = getValue(params, err, "topic_sub", "path_color_temp");
    if (err)
        return 0;

    double v = 0;
    if (!readStatusNumber(value, v) || v <= 0)
    {
        err = true;
        return 0;
    }

    if (colorTempInKelvin(params))
        return (int)std::lround(v);
    return ColorValue::miredToKelvin((int)std::lround(v));
}

MqttCtrl::ColorMode MqttCtrl::getValueColorMode(const Params &params)
{
    if (!params.Exists("topic_sub"))
        return ColorMode::Unknown;

    const string payload = messages[params["topic_sub"]];
    if (payload.empty())
        return ColorMode::Unknown;

    bool err;
    const string path = params.Exists("path_color_mode") ? params["path_color_mode"] : string("color_mode");
    const string mode = getValueJson(params, path, payload, err);
    if (err)
        return ColorMode::Unknown;
    if (mode == "color_temp")
        return ColorMode::Temp;
    if (mode == "hs" || mode == "xy")
        return ColorMode::Color;
    return ColorMode::Unknown;
}

void MqttCtrl::commonDoc(IODoc *ioDoc)
{
    ioDoc->paramAdd("host", _("IP address of the mqtt broker to connect to. Default value is 127.0.0.1."), IODoc::TYPE_STRING, false, "127.0.0.1");
    ioDoc->paramAdd("port", _("TCP port of the mqtt broker. Default value is 1883"), IODoc::TYPE_INT, false, "1883");
    ioDoc->paramAdd("keepalive", _("keepalive timeout in seconds. Time between two mqtt PING."), IODoc::TYPE_INT, false, "120");

    ioDoc->paramAdd("password", _("Password to use for authentication with mqtt broker. User must be defined in that case."), IODoc::TYPE_STRING, false);
    ioDoc->paramAdd("user", _("User to use for authentication with mqtt broker. Password must be defined in that case."), IODoc::TYPE_STRING, false);

    ioDoc->paramAdd("topic_pub", _("Topic on witch to publish."), IODoc::TYPE_STRING, true);
    ioDoc->paramAdd("topic_sub", _("Topic on witch to subscribe."), IODoc::TYPE_STRING, true);

    ioDoc->paramAdd("path", _("The path where to find the value in the mqtt payload. If payload if JSON, informations will be extracted depending on the path. Array indices are their own path segment, written between square brackets: for example weather/[0]/description reads the description value of the first element of the weather array. if payload is simple json, just try to use the key of the value you want to read, for example : {\"temperature\":14.23} use \"temperature\" as path"), IODoc::TYPE_STRING, true);

    ioDoc->paramAdd("battery_topic", _("The topic on witch to publish the battery status of the sensor. If not set, no battery status will be reported."), IODoc::TYPE_STRING, false);
    ioDoc->paramAdd("battery_path", _("The path where to find the battery status in the mqtt payload. If payload if JSON, informations will be extracted depending on the path. Array indices are their own path segment, written between square brackets: for example weather/[0]/description reads the description value of the first element of the weather array. If payload is simple json object, just try to use the key of the value you want to read, for example : {\"battery\":90} use \"battery\" as path. When this path is set, and the level drops below 30%. The battery reported should be in percent. Use `battery_expr` to adjust if required."), IODoc::TYPE_STRING, false);
    ioDoc->paramAdd("battery_expr", _("If the battery value is not directly available in the payload, you can use this parameter to calculate the battery value from the payload. The value will be calculated as any valid mathematic expression. In the expression, the variable x is replaced with the raw value from path. If not set, the battery value will be read directly from the path. Example: \"x * 100 / 255\""), IODoc::TYPE_STRING, false);

    ioDoc->paramAdd("connected_status_topic", _("The topic on witch to publish the connected status of the sensor. If not set, no connected status will be reported."), IODoc::TYPE_STRING, false);
    ioDoc->paramAdd("connected_status_path", _("The path where to find the connected status in the mqtt payload. If payload if JSON, informations will be extracted depending on the path. Array indices are their own path segment, written between square brackets: for example weather/[0]/description reads the description value of the first element of the weather array. If payload is simple json, just try to use the key of the value you want to read, for example : {\"connected\":true} use \"connected\" as path. The value should be a boolean. Use connected_status_expr to convert to a boolean"), IODoc::TYPE_STRING, false);
    ioDoc->paramAdd("connected_status_expr", _("If the connected status value is not directly available in the payload, you can use this parameter to convert the value from the path to a boolean. The value will be calculated as any valid mathematic expression. In the expression, the variable `value` is replaced with the raw value from path. If not set, the connected status will be read directly from the path. Example: \"value == 'connected'\" or \"value > 30 and value < 150\""), IODoc::TYPE_STRING, false);

    ioDoc->paramAdd("wireless_signal_topic", _("The topic on witch to publish the wireless signal strength of the sensor. If not set, no wireless signal strength will be reported."), IODoc::TYPE_STRING, false);
    ioDoc->paramAdd("wireless_signal_path", _("The path where to find the wireless signal strength in the mqtt payload. If payload if JSON, informations will be extracted depending on the path. Array indices are their own path segment, written between square brackets: for example weather/[0]/description reads the description value of the first element of the weather array. If payload is simple json, just try to use the key of the value you want to read, for example : {\"signal\": 70} use \"signal\" as path. The value should be a number in percent. Use `wireless_signal_expr` to adjust if required."), IODoc::TYPE_STRING, false);
    ioDoc->paramAdd("wireless_signal_expr", _("If the wireless signal value is not directly available in the payload, you can use this parameter to calculate the wireless signal value from the payload. The value will be calculated as any valid mathematic expression. In the expression, the variable x is replaced with the raw value from path. If not set, the wireless signal value will be read directly from the path. Example: \"x * 100 / 255\""), IODoc::TYPE_STRING, false);

    ioDoc->paramAdd("uptime_topic", _("The topic on witch to publish the uptime of the sensor. If not set, no uptime will be reported."), IODoc::TYPE_STRING, false);
    ioDoc->paramAdd("uptime_path", _("The path where to find the uptime of the sensor in the mqtt payload. If payload if JSON, informations will be extracted depending on the path. Array indices are their own path segment, written between square brackets: for example weather/[0]/description reads the description value of the first element of the weather array. If payload is simple json, just try to use the key of the value you want to read, for example : {\"uptime\": 3600} use \"uptime\" as path. The value should be a number in seconds. Use `uptime_expr` to adjust if required."), IODoc::TYPE_STRING, false);
    ioDoc->paramAdd("uptime_expr", _("If the uptime value is not directly available in the payload, you can use this parameter to calculate the uptime value from the payload. The value will be calculated as any valid mathematic expression. In the expression, the variable x is replaced with the raw value from path. If not set, the uptime value will be read directly from the path. Example: \"x * 100 / 255\""), IODoc::TYPE_STRING, false);

    ioDoc->paramAdd("ip_address_topic", _("The topic on witch to publish the IP address of the sensor. If not set, no IP address will be reported."), IODoc::TYPE_STRING, false);
    ioDoc->paramAdd("ip_address_path", _("The path where to find the IP address of the sensor in the mqtt payload. If payload if JSON, informations will be extracted depending on the path. Array indices are their own path segment, written between square brackets: for example weather/[0]/description reads the description value of the first element of the weather array. If payload is simple json, just try to use the key of the value you want to read, for example : {\"ip_address\": \"192.168.1.156\"} use \"ip_address\" as path. The value should be a string with the IP address."), IODoc::TYPE_STRING, false);

    ioDoc->paramAdd("wifi_ssid_topic", _("The topic on witch to publish the WiFi SSID of the sensor. If not set, no WiFi SSID will be reported."), IODoc::TYPE_STRING, false);
    ioDoc->paramAdd("wifi_ssid_path", _("The path where to find the WiFi SSID where the sensor is connected in the mqtt payload. If payload if JSON, informations will be extracted depending on the path. Array indices are their own path segment, written between square brackets: for example weather/[0]/description reads the description value of the first element of the weather array. If payload is simple json, just try to use the key of the value you want to read, for example : {\"wifi_ssid\": \"MyWifi\"} use \"wifi_ssid\" as path. The value should be a string with the WiFi SSID."), IODoc::TYPE_STRING, false);

    ioDoc->paramAdd("notif_battery", _("If set, a notification will be sent when the battery level drops below 30%. This is only used if the battery_topic is set."), IODoc::TYPE_BOOL, false, "true");
    ioDoc->paramAdd("notif_connected", _("If set, a notification will be sent when the connected status changes. This is only used if the connected_status_topic is set."), IODoc::TYPE_BOOL, false, "false");
}

// Does a topic match a subscription?
bool MqttCtrl::topicMatchesSubscription(string s, string t)
{
    const char *sub = s.c_str();
    const char *topic = t.c_str();
    size_t spos;
    bool result = false;

    if (!sub || !topic || sub[0] == 0 || topic[0] == 0)
    {
        return result;
    }

    if ((sub[0] == '$' && topic[0] != '$') || (topic[0] == '$' && sub[0] != '$'))
    {
        return result;
    }

    spos = 0;

    while (sub[0] != 0)
    {
        if (topic[0] == '+' || topic[0] == '#')
        {
            return result;
        }
        if (sub[0] != topic[0] || topic[0] == 0)
        { /* Check for wildcard matches */
            if (sub[0] == '+')
            {
                /* Check for bad "+foo" or "a/+foo" subscription */
                if (spos > 0 && sub[-1] != '/')
                {
                    return result;
                }
                /* Check for bad "foo+" or "foo+/a" subscription */
                if (sub[1] != 0 && sub[1] != '/')
                {
                    return result;
                }
                spos++;
                sub++;
                while (topic[0] != 0 && topic[0] != '/')
                {
                    if (topic[0] == '+' || topic[0] == '#')
                    {
                        return result;
                    }
                    topic++;
                }
                if (topic[0] == 0 && sub[0] == 0)
                {
                    result = true;
                    return result;
                }
            }
            else if (sub[0] == '#')
            {
                /* Check for bad "foo#" subscription */
                if (spos > 0 && sub[-1] != '/')
                {
                    return result;
                }
                /* Check for # not the final character of the sub, e.g. "#foo" */
                if (sub[1] != 0)
                {
                    return result;
                }
                else
                {
                    while (topic[0] != 0)
                    {
                        if (topic[0] == '+' || topic[0] == '#')
                        {
                            return result;
                        }
                        topic++;
                    }
                    result = true;
                    return result;
                }
            }
            else
            {
                /* Check for e.g. foo/bar matching foo/+/# */
                if (topic[0] == 0 && spos > 0 && sub[-1] == '+' && sub[0] == '/' && sub[1] == '#')
                {
                    result = true;
                    return result;
                }

                /* There is no match at this point, but is the sub invalid? */
                while (sub[0] != 0)
                {
                    if (sub[0] == '#' && sub[1] != 0)
                    {
                        return result;
                    }
                    spos++;
                    sub++;
                }

                /* Valid input, but no match */
                return result;
            }
        }
        else
        {
            /* sub[spos] == topic[tpos] */
            if (topic[1] == 0)
            {
                /* Check for e.g. foo matching foo/# */
                if (sub[1] == '/' && sub[2] == '#' && sub[3] == 0)
                {
                    result = true;
                    return result;
                }
            }
            spos++;
            sub++;
            topic++;
            if (sub[0] == 0 && topic[0] == 0)
            {
                result = true;
                return result;
            }
            else if (topic[0] == 0 && sub[0] == '+' && sub[1] == 0)
            {
                if (spos > 0 && sub[-1] != '/')
                {
                    return result;
                }
                spos++;
                sub++;
                result = true;
                return result;
            }
        }
    }
    if ((topic[0] != 0 || sub[0] != 0))
    {
        result = false;
    }
    while (topic[0] != 0)
    {
        if (topic[0] == '+' || topic[0] == '#')
        {
            return result;
        }
        topic++;
    }

    return result;
}

vector<MqttCtrl::Subscription> MqttCtrl::subscribeStatusTopics(Calaos::IOBase *io)
{
    vector<Subscription> subs;
    auto &params = io->get_params();

    // Subscribe to the status topics if they are defined
    if (params.Exists("battery_topic"))
    {
        MsgReceivedSignal onBattery = [=](string, string)
        {
            bool err;
            auto v = getValue(params, err, "battery_topic", "battery_path");
            if (!err)
            {
                /* T3.35b. `double rawValue;` fed straight to
                 * Utils::from_string(), which does NOT write its destination
                 * when the string is blank. Before T3.35 a `battery_path`
                 * of "[" killed the server; after it the parser returned an
                 * empty string, getValue() reported success anyway, and this
                 * block published an INDETERMINATE battery - a lie the
                 * user reads in the interface and their rules act on, where
                 * the crash at least announced itself. getValue() is honest
                 * now, so `!err` no longer lets it in; this guard is the
                 * second lock, and it also catches the value that resolves but
                 * is not a number (a marker like "object{}", a string field).
                 */
                double rawValue = 0;
                if (!readStatusNumber(v, rawValue))
                {
                    cWarningDom("mqtt") << "Battery value \"" << v << "\" read from path "
                                        << params["battery_path"] << " is not a number, ignoring";
                    return;
                }

                if (params.Exists("battery_expr") &&
                    ExpressionEvaluator::isExpressionValid(params["battery_expr"]))
                {
                    double dval = ExpressionEvaluator::calculateExpression(params["battery_expr"], rawValue, err);

                    if (!err)
                    {
                        cDebugDom("mqtt") << "Battery value calculated: " << dval;

                        io->setStatusInfo(IOBase::StatusType::BatteryLevel, dval);

                        EventManager::create(CalaosEvent::EventIOStatusChanged,
                                             io->get_param("id"),
                                             io->getStatusInfo());
                    }
                }
                else
                {
                    cDebugDom("mqtt") << "Battery value read directly from path: " << v;

                    io->setStatusInfo(IOBase::StatusType::BatteryLevel, rawValue);

                    EventManager::create(CalaosEvent::EventIOStatusChanged,
                                             io->get_param("id"),
                                             io->getStatusInfo());
                }
            }
        };
        subs.push_back(subscribeTopic(params["battery_topic"], onBattery));
    }

    if (params.Exists("connected_status_topic"))
    {
        MsgReceivedSignal onConnected = [=](string, string)
        {
            bool err;
            auto v = getValue(params, err, "connected_status_topic", "connected_status_path");
            if (!err)
            {
                bool devconnected = false;

                if (params.Exists("connected_status_expr"))
                    devconnected = ExpressionEvaluator::evaluateExpressionBool(params["connected_status_expr"], v, err);
                else
                    err = true;

                if (!err)
                {
                    cDebugDom("mqtt") << "Connected status evaluated using \"" << params["connected_status_expr"] << "\" with value=" << v << " : " << devconnected;

                    io->setStatusInfo(IOBase::StatusType::Connected, devconnected? IOBase::StatusConnected::STATUS_CONNECTED : IOBase::StatusConnected::STATUS_DISCONNECTED);
                    EventManager::create(CalaosEvent::EventIOStatusChanged,
                                            io->get_param("id"),
                                            io->getStatusInfo());
                }
                else
                {
                    cDebugDom("mqtt") << "Connected status read directly from path: " << v;

                    devconnected = (v == "true" || v == "1" || v == "yes");
                    io->setStatusInfo(IOBase::StatusType::Connected, devconnected? IOBase::StatusConnected::STATUS_CONNECTED : IOBase::StatusConnected::STATUS_DISCONNECTED);
                    EventManager::create(CalaosEvent::EventIOStatusChanged,
                                             io->get_param("id"),
                                             io->getStatusInfo());
                }
            }
        };
        subs.push_back(subscribeTopic(params["connected_status_topic"], onConnected));
    }

    if (params.Exists("wireless_signal_topic"))
    {
        MsgReceivedSignal onSignal = [=](string, string)
        {
            bool err;
            auto v = getValue(params, err, "wireless_signal_topic", "wireless_signal_path");
            if (!err)
            {
                /* T3.35b. `double rawValue;` fed straight to
                 * Utils::from_string(), which does NOT write its destination
                 * when the string is blank. Before T3.35 a `wireless_signal_path`
                 * of "[" killed the server; after it the parser returned an
                 * empty string, getValue() reported success anyway, and this
                 * block published an INDETERMINATE wireless signal - a lie the
                 * user reads in the interface and their rules act on, where
                 * the crash at least announced itself. getValue() is honest
                 * now, so `!err` no longer lets it in; this guard is the
                 * second lock, and it also catches the value that resolves but
                 * is not a number (a marker like "object{}", a string field).
                 */
                double rawValue = 0;
                if (!readStatusNumber(v, rawValue))
                {
                    cWarningDom("mqtt") << "Wireless signal value \"" << v << "\" read from path "
                                        << params["wireless_signal_path"] << " is not a number, ignoring";
                    return;
                }

                if (params.Exists("wireless_signal_expr") &&
                    ExpressionEvaluator::isExpressionValid(params["wireless_signal_expr"]))
                {
                    double dval = ExpressionEvaluator::calculateExpression(params["wireless_signal_expr"], rawValue, err);

                    if (!err)
                    {
                        cDebugDom("mqtt") << "Wireless signal value calculated: " << dval;

                        io->setStatusInfo(IOBase::StatusType::WirelessSignal, dval);
                        EventManager::create(CalaosEvent::EventIOStatusChanged,
                                             io->get_param("id"),
                                             io->getStatusInfo());
                    }
                }
                else
                {
                    cDebugDom("mqtt") << "Wireless signal value read directly from path: " << v;

                    io->setStatusInfo(IOBase::StatusType::WirelessSignal, rawValue);
                    EventManager::create(CalaosEvent::EventIOStatusChanged,
                                             io->get_param("id"),
                                             io->getStatusInfo());
                }
            }
        };
        subs.push_back(subscribeTopic(params["wireless_signal_topic"], onSignal));
    }

    if (params.Exists("uptime_topic"))
    {
        MsgReceivedSignal onUptime = [=](string, string)
        {
            bool err;
            auto v = getValue(params, err, "uptime_topic", "uptime_path");
            if (!err)
            {
                /* T3.35b. `double rawValue;` fed straight to
                 * Utils::from_string(), which does NOT write its destination
                 * when the string is blank. Before T3.35 a `uptime_path`
                 * of "[" killed the server; after it the parser returned an
                 * empty string, getValue() reported success anyway, and this
                 * block published an INDETERMINATE uptime - a lie the
                 * user reads in the interface and their rules act on, where
                 * the crash at least announced itself. getValue() is honest
                 * now, so `!err` no longer lets it in; this guard is the
                 * second lock, and it also catches the value that resolves but
                 * is not a number (a marker like "object{}", a string field).
                 */
                double rawValue = 0;
                if (!readStatusNumber(v, rawValue))
                {
                    cWarningDom("mqtt") << "Uptime value \"" << v << "\" read from path "
                                        << params["uptime_path"] << " is not a number, ignoring";
                    return;
                }

                if (params.Exists("uptime_expr") &&
                    ExpressionEvaluator::isExpressionValid(params["uptime_expr"]))
                {
                    double dval = ExpressionEvaluator::calculateExpression(params["uptime_expr"], rawValue, err);

                    if (!err)
                    {
                        cDebugDom("mqtt") << "Uptime value calculated: " << dval;

                        io->setStatusInfo(IOBase::StatusType::Uptime, static_cast<uint64_t>(dval));
                        EventManager::create(CalaosEvent::EventIOStatusChanged,
                                             io->get_param("id"),
                                             io->getStatusInfo());
                    }
                }
                else
                {
                    cDebugDom("mqtt") << "Uptime value read directly from path: " << v;

                    io->setStatusInfo(IOBase::StatusType::Uptime, static_cast<uint64_t>(rawValue));
                    EventManager::create(CalaosEvent::EventIOStatusChanged,
                                             io->get_param("id"),
                                             io->getStatusInfo());
                }
            }
        };
        subs.push_back(subscribeTopic(params["uptime_topic"], onUptime));
    }

    if (params.Exists("ip_address_topic"))
    {
        MsgReceivedSignal onIpAddress = [=](string, string)
        {
            bool err;
            auto v = getValue(params, err, "ip_address_topic", "ip_address_path");
            if (!err)
            {
                cDebugDom("mqtt") << "IP address read from path: " << v;

                io->setStatusInfo(IOBase::StatusType::IpAddress, v);
                EventManager::create(CalaosEvent::EventIOStatusChanged,
                                             io->get_param("id"),
                                             io->getStatusInfo());
            }
        };
        subs.push_back(subscribeTopic(params["ip_address_topic"], onIpAddress));
    }

    if (params.Exists("wifi_ssid_topic"))
    {
        MsgReceivedSignal onWifiSsid = [=](string, string)
        {
            bool err;
            auto v = getValue(params, err, "wifi_ssid_topic", "wifi_ssid_path");
            if (!err)
            {
                cDebugDom("mqtt") << "WiFi SSID read from path: " << v;

                io->setStatusInfo(IOBase::StatusType::WifiSSID, v);
                EventManager::create(CalaosEvent::EventIOStatusChanged,
                                             io->get_param("id"),
                                             io->getStatusInfo());
            }
        };
        subs.push_back(subscribeTopic(params["wifi_ssid_topic"], onWifiSsid));
    }

    return subs;
}
