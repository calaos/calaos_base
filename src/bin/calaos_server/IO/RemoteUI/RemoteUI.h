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
#ifndef RemoteUI_H
#define RemoteUI_H

#include "Calaos.h"
#include "IOBase.h"
#include "json.hpp"
#include <optional>
#include <set>
#include <chrono>

using Json = nlohmann::json;

namespace Calaos
{

class RemoteUI : public IOBase
{
private:
    bool is_online;
    bool is_provisioned;
    std::chrono::system_clock::time_point provisioned_at;
    std::chrono::system_clock::time_point last_seen;

    std::set<string> referenced_ios;
    std::set<string> writable_ios;

    Json pages;
    Json device_info;

    string cmd_state;
    std::optional<int> screensaverTimeoutOverride;

    void readConfig();
    string screensaverCacheKey() const;
    void loadScreensaverTimeoutOverride();
    void emitChange();
    string generateRandomSecret(size_t length = 32) const;

public:
    RemoteUI(Params &p);
    virtual ~RemoteUI();

    virtual bool LoadFromXml(pugi::xml_node node) override;
    virtual bool SaveToXml(pugi::xml_node node) override;

    // State management
    bool isOnline() const { return is_online; }
    void setOnline(bool online);
    bool isProvisioned() const { return is_provisioned; }
    void updateLastSeen();

    // Device secret management
    void generateDeviceSecret();
    bool validateHMAC(const string &token, const string &timestamp, const string &nonce, const string &hmac);

    //What the panel may read: widget ids, each device expanded to its owned
    //and linked IOs. Devices and their links are not all loaded when
    //LoadFromXml() runs: callers refresh it once the house is up.
    const std::set<string> &getReferencedIOs() const { return referenced_ios; }
    //What it may write: the widget ids alone. A device is commanded through
    //its own id, never by writing its relays or command IOs directly.
    const std::set<string> &getWritableIOs() const { return writable_ios; }
    void extractReferencedIOs();
    bool hasReferencedIO(const string &io_id) const;
    bool hasWritableIO(const string &io_id) const;

    // Configuration access
    const Json &getPages() const { return pages; }
    const Json &getDeviceInfo() const { return device_info; }

    // Provisioning response for API
    Json getProvisioningResponse();

    // RemoteUI state messages for WebSocket
    Json getRemoteUIIOStatesMessage(const std::map<string, Json> &io_states);
    Json getRemoteUIConfigMessage();

    //The screen drops the WHOLE configuration payload when a key it converts
    //carries an empty string, while a key it does not find falls back to the
    //default it holds itself. Every unset value is therefore omitted, never
    //emitted empty.
    static void putIfSet(Json &data, const string &key, const string &value);

    //Same rule for the screen brightness, which is an int on the wire: the
    //level a screen nobody adjusted runs at belongs to the device, and its
    //constant lives in the firmware repository, which versions apart from
    //this one. Writing a copy of it here would freeze today's value.
    void putBrightnessIfSet(Json &data);

    // Actions for rules
    bool setBrightness(int brightness);
    bool setScreensaverTimeout(int seconds);
    bool resetScreensaverTimeout();
    //Set by a rule and kept in the state cache (iostates.cache), never in io.xml:
    //it masks the installer's screensaver_timeout until reset
    std::optional<int> getScreensaverTimeoutOverride() const { return screensaverTimeoutOverride; }
    int getTimeout();
    bool setPage(const string &page_id);
    bool showNotification(const string &message);

    virtual DATA_TYPE get_type() override { return TSTRING; }
    bool hasComparableState() override { return false; }
    virtual bool set_value(string val) override;
    virtual string get_command_string() override { return cmd_state; }
};

}

#endif