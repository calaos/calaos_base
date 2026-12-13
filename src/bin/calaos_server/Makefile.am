MAINTAINERCLEANFILES = Makefile.in

AM_CPPFLAGS =                                                 \
        -DETC_DIR=\"$(sysconfdir)/calaos/\"                   \
        -DOTA_FIRMWARE_PATH=\"$(datadir)/calaos/firmwares\"   \
        -DLIBMBUS                                             \
        -DPACKAGE_BIN_DIR=\"$(bindir)\"                       \
        -DPACKAGE_DATA_DIR=\"$(pkgdatadir)\"                  \
        -DPACKAGE_LIB_DIR=\"$(libdir)\"                       \
        -DPACKAGE_LOCALE_DIR=\"$(datadir)/locale\"            \
        -DLUA_USE_DLOPEN                                      \
        -DXPLLIB_NOSOCK                                       \
        -DXPLLIB_NOLOG                                        \
        -DXPLLIB_NOCONF                                       \
        -I$(top_srcdir)/src/bin/calaos_server/Audio           \
        -I$(top_srcdir)/src/bin/calaos_server/IO/Gpio         \
        -I$(top_srcdir)/src/bin/calaos_server/IO/Mqtt         \
        -I$(top_srcdir)/src/bin/calaos_server/IO/OLA          \
        -I$(top_srcdir)/src/bin/calaos_server/IO/OneWire      \
        -I$(top_srcdir)/src/bin/calaos_server/IO/Ping         \
        -I$(top_srcdir)/src/bin/calaos_server/IO/Reolink      \
        -I$(top_srcdir)/src/bin/calaos_server/IO/Klf200       \
        -I$(top_srcdir)/src/bin/calaos_server/IO/Wago/libmbus \
        -I$(top_srcdir)/src/bin/calaos_server/IO/Wago         \
        -I$(top_srcdir)/src/bin/calaos_server/IO/Web          \
        -I$(top_srcdir)/src/bin/calaos_server/IO              \
        -I$(top_srcdir)/src/bin/calaos_server/IPCam           \
        -I$(top_srcdir)/src/bin/calaos_server/LuaScript       \
        -I$(top_srcdir)/src/bin/calaos_server/Rules           \
        -I$(top_srcdir)/src/bin/calaos_server/Scenario        \
        -I$(top_srcdir)/src/bin/calaos_server/RemoteUI        \
        -I$(top_srcdir)/src/bin/calaos_server                 \
        -I$(top_srcdir)/src/lib                               \
        -I$(top_srcdir)/src/lib/LuaScript                     \
        -I$(top_srcdir)/src/lib/llhttp/include                \
        -I$(top_srcdir)/src/lib/libquickmail                  \
        -I$(top_srcdir)/src/lib/uri_parser                    \
        -I$(top_srcdir)/src/lib/sqlite_modern_cpp/hdr         \
        -I$(top_srcdir)/src/lib/sole                          \
        @CALAOS_COMMON_CFLAGS@                                \
        @CALAOS_SERVER_CFLAGS@                                \
        @LIBOLA_CFLAGS@                                       \
        @PTHREAD_CFLAGS@

bin_PROGRAMS = calaos_server

calaos_server_SOURCES = \
        Audio/AVRDenon.cpp                              \
        Audio/AVRDenon.h                                \
        Audio/AVRManager.cpp                            \
        Audio/AVRManager.h                              \
        Audio/AVRMarantz.cpp                            \
        Audio/AVRMarantz.h                              \
        Audio/AVROnkyo.cpp                              \
        Audio/AVROnkyo.h                                \
        Audio/AVRPioneer.cpp                            \
        Audio/AVRPioneer.h                              \
        Audio/AVRYamaha.cpp                             \
        Audio/AVRYamaha.h                               \
        Audio/AVRRose.cpp                               \
        Audio/AVRRose.h                                 \
        Audio/AVRRoseNotifServer.cpp                    \
        Audio/AVRRoseNotifServer.h                      \
        Audio/AVReceiver.cpp                            \
        Audio/AVReceiver.h                              \
        Audio/AudioDB.cpp                               \
        Audio/AudioDB.h                                 \
        Audio/AudioPlayer.cpp                           \
        Audio/AudioPlayer.h                             \
        Audio/AudioPlayerData.h                         \
        Audio/Squeezebox.cpp                            \
        Audio/Squeezebox.h                              \
        Audio/SqueezeboxWire.h                          \
        Audio/SqueezeboxDB.cpp                          \
        Audio/SqueezeboxDB.h                            \
        Audio/RoonArgs.h                                \
        Audio/RoonPlayer.cpp                            \
        Audio/RoonPlayer.h                              \
        Calaos.cpp                                      \
        Calaos.h                                        \
        CalaosConfig.cpp                                \
        CalaosConfig.h                                  \
        CameraTokens.cpp                                \
        CameraTokens.h                                  \
        ServerInfo.h                                    \
        ConsoleTunnel.cpp                               \
        ConsoleTunnel.h                                 \
        AdminConfig.cpp                                 \
        AdminConfig.h                                   \
        AdminEvents.cpp                                 \
        AdminEvents.h                                   \
        AdminState.cpp                                  \
        AdminState.h                                    \
        DaemonClient.cpp                                \
        DaemonClient.h                                  \
        DataLogger.cpp                                  \
        DataLogger.h                                    \
        EventManager.cpp                                \
        EventManager.h                                  \
        HttpClient.cpp                                  \
        HttpClient.h                                    \
        HttpCodes.h                                     \
        HttpServer.cpp                                  \
        HttpServer.h                                    \
        McpLogLevel.h                                   \
        McpProxyHandler.cpp                             \
        McpProxyHandler.h                               \
        McpRequestFilter.h                              \
        McpServerManager.cpp                            \
        McpServerManager.h                              \
        OriginPolicy.cpp                                \
        OriginPolicy.h                                  \
        IO/AnalogIO.cpp                                 \
        IO/AnalogIO.h                                   \
        IO/AnalogBounds.h                               \
        IO/ClimateBase.cpp                              \
        IO/ClimateBase.h                                \
        IO/ColorTempSupport.h                           \
        IO/ExternProc.cpp                               \
        IO/ExternProc.h                                 \
        IO/Device.cpp                                   \
        IO/Device.h                                     \
        IO/DeviceTemplates.cpp                          \
        IO/DeviceTemplates.h                            \
        IO/Gpio/GpioCtrl.cpp                            \
        IO/Gpio/GpioCtrl.h                              \
        IO/Gpio/GpioInputBase.h                         \
        IO/Gpio/GpioInputSwitch.cpp                     \
        IO/Gpio/GpioInputSwitch.h                       \
        IO/Gpio/GpioInputSwitchLongPress.cpp            \
        IO/Gpio/GpioInputSwitchLongPress.h              \
        IO/Gpio/GpioInputSwitchTriple.cpp               \
        IO/Gpio/GpioInputSwitchTriple.h                 \
        IO/Gpio/GpioOutputShutter.cpp                   \
        IO/Gpio/GpioOutputShutter.h                     \
        IO/Gpio/GpioOutputShutterBase.h                     \
        IO/Gpio/GpioOutputShutterSmart.cpp              \
        IO/Gpio/GpioOutputShutterSmart.h                \
        IO/Gpio/GpioOutputSwitch.cpp                    \
        IO/Gpio/GpioOutputSwitch.h                      \
        IO/IODoc.cpp                                    \
        IO/IODoc.h                                      \
        IO/IOFactory.cpp                                \
        IO/IOFactory.h                                  \
        IO/JsonPath.h                                   \
        IO/InPlageHoraire.cpp                           \
        IO/InPlageHoraire.h                             \
        IO/InputAnalog.cpp                              \
        IO/InputAnalog.h                                \
        IO/InputString.cpp                              \
        IO/InputString.h                                \
        IO/InputSwitch.cpp                              \
        IO/InputSwitch.h                                \
        IO/InputSwitchLongPress.cpp                     \
        IO/InputSwitchLongPress.h                       \
        IO/InputSwitchTriple.cpp                        \
        IO/InputSwitchTriple.h                          \
        IO/InputTemp.cpp                                \
        IO/InputTemp.h                                  \
        IO/InputTime.cpp                                \
        IO/InputTime.h                                  \
        IO/InputTimer.cpp                               \
        IO/InputTimer.h                                 \
        IO/IntValue.cpp                                 \
        IO/IntValue.h                                   \
        IO/InternalThermostat.cpp                       \
        IO/InternalThermostat.h                         \
        IO/Hue/HueOutputLightRGB.h                      \
        IO/Hue/HueOutputLightRGB.cpp                    \
        IO/Hue/HueWire.h                                \
        IO/KNX/KNXCtrl.h                                \
        IO/KNX/KNXCtrl.cpp                              \
        IO/KNX/KNXBase.cpp                              \
        IO/KNX/KNXBase.h                                \
        IO/KNX/KNXIo.h                                  \
        IO/KNX/KNXIo.cpp                                \
        IO/LAN/PingInputSwitch.cpp                      \
        IO/LAN/PingInputSwitch.h                        \
        IO/LAN/WOLOutputBool.cpp                        \
        IO/LAN/WOLOutputBool.h                          \
        IO/Mqtt/MqttBrokersList.h                       \
        IO/Mqtt/MqttBrokerslist.cpp                     \
        IO/Mqtt/MqttCtrl.h                              \
        IO/Mqtt/MqttCtrl.cpp                            \
        IO/Mqtt/MqttIOBase.h                            \
        IO/Mqtt/MqttInputAnalog.h                       \
        IO/Mqtt/MqttInputAnalog.cpp                     \
        IO/Mqtt/MqttInputString.h                       \
        IO/Mqtt/MqttInputString.cpp                     \
        IO/Mqtt/MqttInputSwitch.h                       \
        IO/Mqtt/MqttInputSwitch.cpp                     \
        IO/Mqtt/MqttInputTemp.h                         \
        IO/Mqtt/MqttInputTemp.cpp                       \
        IO/Mqtt/MqttOutputAnalog.h                      \
        IO/Mqtt/MqttOutputAnalog.cpp                    \
        IO/Mqtt/MqttOutputString.h                      \
        IO/Mqtt/MqttOutputString.cpp                    \
        IO/Mqtt/MqttOutputLight.h                       \
        IO/Mqtt/MqttOutputLight.cpp                     \
        IO/Mqtt/MqttOutputLightDimmer.h                 \
        IO/Mqtt/MqttOutputLightDimmer.cpp               \
        IO/Mqtt/MqttOutputLightRGB.h                    \
        IO/Mqtt/MqttOutputLightRGB.cpp                  \
        IO/Mqtt/MqttOutputShutter.h                     \
        IO/Mqtt/MqttOutputShutter.cpp                   \
        IO/Mqtt/MqttWire.h                              \
        IO/Reolink/ReolinkCtrl.h                        \
        IO/Reolink/ReolinkCtrl.cpp                      \
        IO/Reolink/ReolinkTypes.h                       \
        IO/Reolink/ReolinkWire.h                        \
        IO/Reolink/ReolinkInputSwitch.h                 \
        IO/Reolink/ReolinkInputSwitch.cpp               \
        IO/Klf200/Klf200Types.h                         \
        IO/Klf200/Klf200Wire.h                          \
        IO/Klf200/Klf200Registry.h                      \
        IO/Klf200/Klf200Ctrl.h                          \
        IO/Klf200/Klf200Ctrl.cpp                        \
        IO/Klf200/Klf200OutputShutterSmart.h            \
        IO/Klf200/Klf200OutputShutterSmart.cpp          \
        IO/Klf200/Klf200InputSwitch.h                   \
        IO/Klf200/Klf200InputSwitch.cpp                 \
        IO/OLA/OLACtrl.cpp                              \
        IO/OLA/OLACtrl.h                                \
        IO/OLA/OLAWire.h                                \
        IO/OLA/OLAOutputLightDimmer.cpp                 \
        IO/OLA/OLAOutputLightDimmer.h                   \
        IO/OLA/OLAOutputLightRGB.cpp                    \
        IO/OLA/OLAOutputLightRGB.h                      \
        IO/OneWire/OWCtrl.cpp                           \
        IO/OneWire/OWCtrl.h                             \
        IO/OneWire/OWTemp.cpp                           \
        IO/OneWire/OWTemp.h                             \
        IO/OutputAnalog.cpp                             \
        IO/OutputAnalog.h                               \
        IO/OutputFake.cpp                               \
        IO/OutputFake.h                                 \
        IO/OutputLight.cpp                              \
        IO/OutputLight.h                                \
        IO/OutputLightDimmer.cpp                        \
        IO/OutputLightDimmer.h                          \
        IO/OutputLightRGB.cpp                           \
        IO/OutputLightRGB.h                             \
        IO/OutputShutter.cpp                            \
        IO/OutputShutter.h                              \
        IO/OutputShutterSmart.cpp                       \
        IO/OutputShutterSmart.h                         \
        IO/OutputString.cpp                             \
        IO/OutputString.h                               \
        IO/ProxyClimate.cpp                             \
        IO/ProxyClimate.h                               \
        IO/Scenario.cpp                                 \
        IO/Scenario.h                                   \
        IO/ThinIo.h                                     \
        IO/Wago/WIAnalog.cpp                            \
        IO/Wago/WIAnalog.h                              \
        IO/Wago/WIDigitalBP.cpp                         \
        IO/Wago/WIDigitalBP.h                           \
        IO/Wago/WIDigitalLong.cpp                       \
        IO/Wago/WIDigitalLong.h                         \
        IO/Wago/WIDigitalTriple.cpp                     \
        IO/Wago/WIDigitalTriple.h                       \
        IO/Wago/WITemp.cpp                              \
        IO/Wago/WITemp.h                                \
        IO/Wago/WOAnalog.cpp                            \
        IO/Wago/WOAnalog.h                              \
        IO/Wago/WODali.cpp                              \
        IO/Wago/WODali.h                                \
        IO/Wago/WODaliRVB.cpp                           \
        IO/Wago/WODaliRVB.h                             \
        IO/Wago/WODigital.cpp                           \
        IO/Wago/WODigital.h                             \
        IO/Wago/WOVolet.cpp                             \
        IO/Wago/WOVolet.h                               \
        IO/Wago/WOVoletSmart.cpp                        \
        IO/Wago/WOVoletSmart.h                          \
        IO/Wago/WagoBits.h                              \
        IO/Wago/WagoConfigParse.h                       \
        IO/Wago/WagoCtrl.cpp                            \
        IO/Wago/WagoCtrl.h                              \
        IO/Wago/WagoMap.cpp                             \
        IO/Wago/WagoIOBase.h                            \
        IO/Wago/WagoMap.h                               \
        IO/Wago/WagoTypes.h                             \
        IO/Wago/WagoWire.h                              \
        IO/Wago/libmbus/mbus.c                          \
        IO/Wago/libmbus/mbus.h                          \
        IO/Wago/libmbus/mbus_cmd.c                      \
        IO/Wago/libmbus/mbus_conf.h                     \
        IO/Wago/libmbus/mbus_rqst.c                     \
        IO/Wago/libmbus/mbus_sock.c                     \
        IO/Web/WebCtrl.cpp                              \
        IO/Web/WebCtrl.h                                \
        IO/Web/WebInputAnalog.cpp                       \
        IO/Web/WebInputAnalog.h                         \
        IO/Web/WebInputString.cpp                       \
        IO/Web/WebInputString.h                         \
        IO/Web/WebInputTemp.cpp                         \
        IO/Web/WebInputTemp.h                           \
        IO/Web/WebOutputLight.cpp                       \
        IO/Web/WebOutputLight.h                         \
        IO/Web/WebOutputLightRGB.cpp                    \
        IO/Web/WebOutputLightRGB.h                      \
        IO/Web/WebOutputString.cpp                      \
        IO/Web/WebOutputString.h                        \
        IO/Web/WebOutputAnalog.h                        \
        IO/Web/WebOutputAnalog.cpp                      \
        IO/Web/WebDocBase.h                             \
        IO/Web/WebDocBase.cpp                           \
        IOBase.cpp                                      \
        IOBase.h                                        \
        IOChangeHub.cpp                                 \
        IOChangeHub.h                                   \
        IPCam/Axis.cpp                                  \
        IPCam/Axis.h                                    \
        IPCam/Foscam.cpp                                \
        IPCam/Foscam.h                                  \
        IPCam/IPCam.cpp                                 \
        IPCam/IPCam.h                                   \
        IPCam/JpegThumbnail.cpp                         \
        IPCam/JpegThumbnail.h                           \
        IPCam/PictureResizer.cpp                        \
        IPCam/PictureResizer.h                          \
        IPCam/Planet.cpp                                \
        IPCam/Planet.h                                  \
        IPCam/StandardMjpeg.cpp                         \
        IPCam/StandardMjpeg.h                           \
        IPCam/SynoSurveillanceStation.cpp               \
        IPCam/SynoSurveillanceStation.h                 \
        JsonApi.cpp                                     \
        JsonApi.h                                       \
        JsonApiAdmin.cpp                                \
        JsonField.h                                     \
        JsonApiHandlerHttp.h                            \
        JsonApiHandlerHttp.cpp                          \
        JsonApiHandlerWS.h                              \
        JsonApiHandlerWS.cpp                            \
        ListeRoom.cpp                                   \
        ListeRoom.h                                     \
        ListeRule.cpp                                   \
        ListeRule.h                                     \
        LuaScript/Lunar.h                               \
        LuaScript/ScriptExec.h                          \
        LuaScript/ScriptExec.cpp                        \
        PollListenner.cpp                               \
        PollListenner.h                                 \
        Room.cpp                                        \
        Room.h                                          \
        Rule.cpp                                        \
        Rule.h                                          \
        Rules/Action.cpp                                \
        Rules/Action.h                                  \
        Rules/ActionCameraDownload.h                    \
        Rules/ActionMail.cpp                            \
        Rules/ActionMail.h                              \
        Rules/ActionScript.cpp                          \
        Rules/ActionScript.h                            \
        Rules/ActionStd.cpp                             \
        Rules/ActionStd.h                               \
        Rules/ActionTouchscreen.cpp                     \
        Rules/ActionTouchscreen.h                       \
        Rules/ActionPush.h                              \
        Rules/ActionPush.cpp                            \
        Rules/Condition.cpp                             \
        Rules/Condition.h                               \
        Rules/ConditionOutput.cpp                       \
        Rules/ConditionOutput.h                         \
        Rules/ConditionScript.cpp                       \
        Rules/ConditionScript.h                         \
        Rules/ConditionStart.cpp                        \
        Rules/ConditionStart.h                          \
        Rules/ConditionStd.cpp                          \
        Rules/ConditionStd.h                            \
        Rules/RulesFactory.cpp                          \
        Rules/RulesFactory.h                            \
        Scenario/AutoScenario.cpp                       \
        Scenario/AutoScenario.h                         \
        Scenario/AutoScenarioDef.cpp                    \
        Scenario/AutoScenarioDef.h                      \
        UDPServer.cpp                                   \
        UDPServer.h                                     \
        WebSocket.cpp                                   \
        WebSocket.h                                     \
        RemoteUI/RemoteUIManager.cpp                    \
        RemoteUI/RemoteUIManager.h                      \
        RemoteUI/RemoteUIProvisioningHandler.cpp        \
        RemoteUI/RemoteUIProvisioningHandler.h          \
        RemoteUI/RemoteUIWebSocketHandler.cpp           \
        RemoteUI/RemoteUIWebSocketHandler.h             \
        RemoteUI/HMACAuthenticator.cpp                  \
        RemoteUI/HMACAuthenticator.h                    \
        RemoteUI/AuthFailureReason.h                    \
        RemoteUI/RemoteUISecurityLimits.h               \
        RemoteUI/LegacyTimezone.h                       \
        RemoteUI/FirmwareManifest.cpp                   \
        RemoteUI/FirmwareManifest.h                     \
        RemoteUI/OtaFirmwareManager.cpp                 \
        RemoteUI/OtaFirmwareManager.h                   \
        RemoteUI/OtaHttpHandler.cpp                     \
        RemoteUI/OtaHttpHandler.h                       \
        IO/RemoteUI/RemoteUI.cpp                        \
        IO/RemoteUI/RemoteUI.h                          \
        IO/RemoteUI/RemoteUIOutputRelay.cpp             \
        IO/RemoteUI/RemoteUIOutputRelay.h               \
        HistLogger.cpp                                  \
        HistLogger.h                                    \
        NotifManager.h                                  \
        NotifManager.cpp                                \
        version.h                                       \
        main.cpp

calaos_server_LDADD =                                   \
        @CALAOS_COMMON_LIBS@                            \
        @CALAOS_SERVER_LIBS@                            \
        @JPEG_LIBS@                                     \
        @INTLLIBS@                                      \
        @PTHREAD_CFLAGS@                                \
        $(top_builddir)/src/lib/libcalaos_common.la

calaos_server_LDFLAGS = -rdynamic

bin_PROGRAMS += calaos_script
calaos_script_SOURCES = \
        LuaScript/ScriptExtern_main.cpp \
        LuaScript/ScriptManager.h \
        LuaScript/ScriptManager.cpp \
        LuaScript/ScriptBindings.h \
        LuaScript/ScriptBindings.cpp \
        LuaScript/ScriptWire.h \
        IO/ExternProc.cpp \
        IO/ExternProc.h

 calaos_script_LDADD = \
        @CALAOS_SERVER_LIBS@ \
        @INTLLIBS@ \
        $(top_builddir)/src/lib/libcalaos_common.la

bin_PROGRAMS += calaos_wago
calaos_wago_SOURCES = \
        IO/ExternProc.cpp                   \
        IO/ExternProc.h                     \
        IO/Wago/WagoBits.h                  \
        IO/Wago/WagoCtrl.cpp                \
        IO/Wago/libmbus/mbus.c              \
        IO/Wago/libmbus/mbus.h              \
        IO/Wago/libmbus/mbus_cmd.c          \
        IO/Wago/libmbus/mbus_conf.h         \
        IO/Wago/libmbus/mbus_rqst.c         \
        IO/Wago/libmbus/mbus_sock.c         \
        IO/Wago/WagoTypes.h                 \
        IO/Wago/WagoWire.h                  \
        IO/Wago/WagoExternProc_main.cpp

calaos_wago_LDADD = \
        @CALAOS_SERVER_LIBS@ \
        $(top_builddir)/src/lib/libcalaos_common.la

bin_PROGRAMS += calaos_1wire
calaos_1wire_SOURCES = \
        IO/ExternProc.cpp               \
        IO/ExternProc.h                 \
        IO/OneWire/OWFSUtils.h          \
        IO/OneWire/OWExternProc_main.cpp

calaos_1wire_LDADD = \
        @CALAOS_SERVER_LIBS@ \
        $(top_builddir)/src/lib/libcalaos_common.la

if HAVE_LIBOLA
bin_PROGRAMS += calaos_ola
calaos_ola_SOURCES = \
        IO/ExternProc.cpp               \
        IO/ExternProc.h                 \
        IO/OLA/OLAWire.h                \
        IO/OLA/OLAExternProc_main.cpp

calaos_ola_LDADD = \
        @CALAOS_SERVER_LIBS@ \
        @LIBOLA_LIBS@ \
        $(top_builddir)/src/lib/libcalaos_common.la
endif

if HAVE_LIBKNX
bin_PROGRAMS += calaos_knx
calaos_knx_SOURCES = \
IO/ExternProc.cpp               \
IO/ExternProc.h                 \
IO/KNX/KNXExternProc_main.h     \
IO/KNX/KNXExternProc_main.cpp   \
IO/KNX/KNXExternProc_cli.cpp

calaos_knx_LDADD = \
@CALAOS_SERVER_LIBS@ \
-leibclient \
$(top_builddir)/src/lib/libcalaos_common.la
endif

if HAVE_LIBMOSQUITTO
bin_PROGRAMS += calaos_mqtt
calaos_mqtt_SOURCES = \
IO/ExternProc.cpp               \
IO/ExternProc.h                 \
IO/Mqtt/MqttWire.h              \
IO/Mqtt/MqttExternProc_main.cpp

calaos_mqtt_LDADD = \
@CALAOS_SERVER_LIBS@ \
-lmosquitto -lmosquittopp \
$(top_builddir)/src/lib/libcalaos_common.la
endif

# Python external processes directory
externalprocessdir = $(prefix)/lib/calaos

# Initialize variables
bin_SCRIPTS =
externalprocess_PYTHON =
BUILT_SOURCES =
CLEANFILES =
EXTRA_DIST =

# T3.48: reference material that lives next to the code it documents. Not
# compiled, so no primary carries it, and it never reached the tarball.
EXTRA_DIST += \
        Audio/hifi_rose_API.md          \
        IO/io_types.txt                 \
        RemoteUI/remote-ui.md

if HAVE_PYTHON_ROON
bin_SCRIPTS += Audio/calaos_roon
externalprocess_PYTHON += Audio/ExternProcRoon_main.py
EXTRA_DIST += Audio/calaos_roon.in
# Audio/calaos_roon is generated by AC_CONFIG_FILES, so automake emits its
# regeneration rule only in the top-level Makefile (under the top-relative name)
# and removes it at distclean via CONFIG_CLEAN_FILES. It must therefore not be
# listed in CLEANFILES (clean must not delete configure output) nor in
# BUILT_SOURCES. bin_SCRIPTS still makes it a prerequisite of all-am here, so
# provide the matching local rule delegating to config.status.
Audio/calaos_roon: $(top_builddir)/config.status $(top_srcdir)/src/bin/calaos_server/Audio/calaos_roon.in
	cd $(top_builddir) && $(SHELL) ./config.status src/bin/calaos_server/Audio/calaos_roon
endif

if HAVE_PYTHON_REOLINK
bin_SCRIPTS += IO/Reolink/calaos_reolink
externalprocess_PYTHON += IO/Reolink/ExternProcReolink_main.py
EXTRA_DIST += IO/Reolink/calaos_reolink.in
# Same as Audio/calaos_roon above: configure-generated, so no CLEANFILES /
# BUILT_SOURCES entry, but a local regeneration rule is needed for all-am.
IO/Reolink/calaos_reolink: $(top_builddir)/config.status $(top_srcdir)/src/bin/calaos_server/IO/Reolink/calaos_reolink.in
	cd $(top_builddir) && $(SHELL) ./config.status src/bin/calaos_server/IO/Reolink/calaos_reolink
endif

if HAVE_PYTHON_KLF200
bin_SCRIPTS += IO/Klf200/calaos_klf200
externalprocess_PYTHON += IO/Klf200/ExternProcKlf200_main.py
EXTRA_DIST += IO/Klf200/calaos_klf200.in
# Same as Audio/calaos_roon above: configure-generated, so no CLEANFILES /
# BUILT_SOURCES entry, but a local regeneration rule is needed for all-am.
IO/Klf200/calaos_klf200: $(top_builddir)/config.status $(top_srcdir)/src/bin/calaos_server/IO/Klf200/calaos_klf200.in
	cd $(top_builddir) && $(SHELL) ./config.status src/bin/calaos_server/IO/Klf200/calaos_klf200
endif

# Common hooks for Python scripts
install-data-hook:
if HAVE_PYTHON_ROON
	chmod +x $(DESTDIR)$(externalprocessdir)/*.py
else
if HAVE_PYTHON_REOLINK
	chmod +x $(DESTDIR)$(externalprocessdir)/*.py
else
if HAVE_PYTHON_KLF200
	chmod +x $(DESTDIR)$(externalprocessdir)/*.py
endif
endif
endif

# No clean-local removing Audio/calaos_roon or IO/Reolink/calaos_reolink here:
# they are configure output, removed at distclean by the top-level Makefile.
