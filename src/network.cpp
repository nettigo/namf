//
// Created by viciu on 9/19/23.
//

#include "network.h"
#include "webserver.h"
#include <DNSServer.h>

namespace NAMNetwork {
    struct WiFiSettingsT {
        uint16_t magic;
        uint32_t ip_address;
        uint32_t ip_gateway;
        uint32_t ip_mask;
        uint32_t ip_dns1;
        uint32_t ip_dns2;
        uint8_t wifi_bssid[6];
        uint16_t wifi_channel;
    } settings;

    bool settingsSaved = false;

    WiFiStatus wifi_state = UNSET;
    EthStatus eth_state = DISCONNECTED;

    DNSServer *dnsServer = nullptr;
    static bool acquireNetworkTime();

    bool wifiClient() {
        return wifi_state == CLIENT;
    }

    void networkEvent(WiFiEvent_t event) {
#ifdef ETHERNET
        switch (event) {
            case ARDUINO_EVENT_ETH_START:
                // This will happen during setup, when the Ethernet service starts
                debugOutLn("ETH Started", DEBUG_MIN_INFO);
                //set eth hostname here
                ETH.setHostname("esp32-ethernet");
                break;

            case ARDUINO_EVENT_ETH_CONNECTED:
                // This will happen when the Ethernet cable is plugged
                debugOutLn("ETH Connected", DEBUG_MIN_INFO);
                break;

            case ARDUINO_EVENT_ETH_GOT_IP:
                // This will happen when we obtain an IP address through DHCP:
                debugOut("Got an IP Address for ETH MAC: ", DEBUG_MIN_INFO);
                debugOut(ETH.macAddress(), DEBUG_MIN_INFO);
                debugOut(", IPv4: ", DEBUG_MIN_INFO);
                debugOut(ETH.localIP().toString(), DEBUG_MIN_INFO);
                if (ETH.fullDuplex()) {
                    debugOut(", FULL_DUPLEX", DEBUG_MIN_INFO);
                }
                debugOut(", ", DEBUG_MIN_INFO);
                debugOut(String(ETH.linkSpeed()), DEBUG_MIN_INFO);
                debugOutLn("Mbps", DEBUG_MIN_INFO);
                eth_state = CONNECTED;
                got_ntp = NAMNetwork::acquireNetworkTime();
                // if (cfg::auto_update) updateFW();

                // Uncomment to automatically make a test connection to a server:
                // testClient( "192.168.0.1", 80 );

                break;

            case ARDUINO_EVENT_ETH_DISCONNECTED:
                // This will happen when the Ethernet cable is unplugged
                debugOutLn("ETH Disconnected", DEBUG_MIN_INFO);
                eth_state = DISCONNECTED;
                break;

            case ARDUINO_EVENT_ETH_STOP:
                // This will happen when the ETH interface is stopped but this never happens
                debugOutLn("ETH Stopped", DEBUG_MIN_INFO);
                eth_state = DISCONNECTED;
                break;

            default:
                debugOut("Network event: ", DEBUG_MIN_INFO);
                debugOutLn(String(event), DEBUG_MIN_INFO);
                break;
        }
#endif
    }

    static int selectChannelForAp(struct struct_wifiInfo *info, int count) {
        std::array<int, 14> channels_rssi;
        std::fill(channels_rssi.begin(), channels_rssi.end(), -100);

        for (int i = 0; i < count; i++) {
            if (info[i].RSSI > channels_rssi[info[i].channel]) {
                channels_rssi[info[i].channel] = info[i].RSSI;
            }
        }

        if ((channels_rssi[1] < channels_rssi[6]) && (channels_rssi[1] < channels_rssi[11])) {
            return 1;
        } else if ((channels_rssi[6] < channels_rssi[1]) && (channels_rssi[6] < channels_rssi[11])) {
            return 6;
        } else {
            return 11;
        }
    }

    struct struct_wifiInfo *collectWiFiInfo(int &count) {
        count = WiFi.scanNetworks(false, true);
        struct struct_wifiInfo *wifiInfo = new struct_wifiInfo[count];
        for (int i = 0; i < count; i++) {
            uint8_t *BSSID;
            String SSID;

#if defined(ARDUINO_ARCH_ESP8266)
            WiFi.getNetworkInfo(i, SSID, wifiInfo[i].encryptionType, wifiInfo[i].RSSI, BSSID, wifiInfo[i].channel,
                                wifiInfo[i].isHidden);
#else
            //esp32
            WiFi.getNetworkInfo(i, SSID, wifiInfo[i].encryptionType, wifiInfo[i].RSSI, BSSID, wifiInfo[i].channel);
#endif
            SSID.toCharArray(wifiInfo[i].ssid, 35);
        }

        return wifiInfo;
    }

    /*****************************************************************
     * WifiConfig                                                    *
     *****************************************************************/

    void wifiConfig() {
        debug_out(F("Starting WiFiManager"), DEBUG_MIN_INFO, 1);
        debug_out(F("AP ID: "), DEBUG_MIN_INFO, 0);
        debug_out(cfg::fs_ssid, DEBUG_MIN_INFO, 1);
        debug_out(F("Password: "), DEBUG_MIN_INFO, 0);
        debug_out(cfg::fs_pwd, DEBUG_MIN_INFO, 1);

        wificonfig_loop = true;
        wificonfig_loop_update = millis();

        WiFi.disconnect(true);
        //        debug_out(F("scaning for wifi networks..."), DEBUG_MIN_INFO, 1);
        //
        //        wifiInfo = collectWiFiInfo(count_wifiInfo);

        WiFi.mode(WIFI_AP);
        const IPAddress apIP(192, 168, 4, 1);
        WiFi.softAPConfig(apIP, apIP, IPAddress(255, 255, 255, 0));
        if (cfg::fs_pwd == nullptr || !strcmp(cfg::fs_pwd, "")) {
            debug_out(F("Starting AP with default password"), DEBUG_MIN_INFO);
            WiFi.softAP(cfg::fs_ssid, "nettigo.pl", selectChannelForAp(wifiInfo, count_wifiInfo));
        } else {
            WiFi.softAP(cfg::fs_ssid, cfg::fs_pwd, selectChannelForAp(wifiInfo, count_wifiInfo));
        }
        debug_out(F("Scanning for available SSIDs...."),DEBUG_MIN_INFO, false);
        rescanWiFi();
        debug_out(F(" done. Number of found SSIDs: "),DEBUG_MIN_INFO, false);
        debug_out(String(count_wifiInfo),DEBUG_MIN_INFO);

        if (dnsServer == nullptr)
            dnsServer = new(DNSServer);
        dnsServer->setErrorReplyCode(DNSReplyCode::NoError);
        dnsServer->start(53, "*", apIP); // 53 is port for DNS server

        // 10 minutes timeout for wifi config
        last_page_load = millis();
    }

    void rescanWiFi() {
        if (wifiInfo != nullptr) delete []wifiInfo;
        wifiInfo = NAMNetwork::collectWiFiInfo(count_wifiInfo);
        wificonfig_loop_update = millis();
    }


    void waitForWifiToConnect(int maxRetries) {
        int retryCount = 0;
        while ((WiFi.status() != WL_CONNECTED) && (retryCount < maxRetries)) {
            delay(500);
            debug_out(".", DEBUG_MIN_INFO, 0);
            ++retryCount;
        }
    }

    bool credentialPresent() {
        if (cfg::wlanssid != nullptr && strlen(cfg::wlanssid) > 0) return true;
        return false;
    }

    void process() {
        if (wifi_state == AP_RUNNING) {
            if (cfg::time_for_wifi_config == 0 || (millis() - last_page_load) < cfg::time_for_wifi_config) {
                dnsServer->processNextRequest();
                server.handleClient();
#ifdef ARDUINO_ARCH_ESP8266
                wdt_reset(); // nodemcu is alive
#endif
                yield();
            } else {
                //AP timeout
                wifi_state = AP_CLOSING;
                last_page_load = millis();
            }
        }
        if (wifi_state == AP_CLOSING) {
            if ((millis() - last_page_load) < 500) {
                dnsServer->processNextRequest();
                server.handleClient();
                yield();
            }
            WiFi.disconnect(true);
            WiFi.softAPdisconnect(true);
            wifi_state = UNSET;

            delete []wifiInfo;
            wifiInfo = nullptr;
            wificonfig_loop = 0; //stop updating WiFi list in loop

            dnsServer->stop();
            delete dnsServer;
            dnsServer = nullptr;
        }
        //can we reconnect?
        if (wifi_state == UNSET && credentialPresent()) {
            static unsigned long lastCheck = millis();
            if (millis() - lastCheck > 98 * 1000) {
                debug_out(F("WiFi state is UNSET and client SSID present. Trying to connect...."), DEBUG_MIN_INFO);
                connectWifi();
                lastCheck = millis();
            }
        }
#ifdef ETHERNET
        if (wifi_state == UNSET && (eth_state != CONNECTED) && !credentialPresent()) {
            debugOutLn("Eth not connected? Start AP...",DEBUG_MIN_INFO);
            debugOutLn(String(wifi_state),DEBUG_MIN_INFO);
            debugOutLn(String(eth_state),DEBUG_MIN_INFO);
            startAP();
        }
#endif
    }


    //Just try to get back WIFI_STA, it should use old credentials - to be used with SDS stopping WiFi
    void restartWiFi() {
        unsigned long t = millis();

        //        if (settingsSaved) {
        //            debug_out(F("Trying fast WiFi reconnect"), DEBUG_MED_INFO);
        //            WiFi.persistent(true);
        //            WiFi.mode(WIFI_STA);
        //            WiFi.config(settings.ip_address, settings.ip_gateway, settings.ip_mask);
        //            WiFi.begin(cfg::wlanssid, cfg::wlanpwd, settings.wifi_channel, settings.wifi_bssid, true); //won't work with fallback wifi
        //        } else {
        debug_out(F("Reconnecting WiFi..."), DEBUG_MED_INFO);
        connectWifi();

        debug_out(F(" done."), DEBUG_MED_INFO);
        //        }
        delay(10);
        byte cnt = 0;
        while (cnt < 35 && !WiFi.isConnected()) {
            cnt++;
            delay(100);
        };
        debug_out(F("Reconnect time: "),DEBUG_MED_INFO, false);
        debug_out(String((millis() - t) / 1000.0),DEBUG_MED_INFO);
        debug_out(F("WiFi status: "),DEBUG_MED_INFO, false);
        debug_out(String(WiFi.isConnected()),DEBUG_MED_INFO);
    }

    /*****************************************************************
     * Start WiFi in AP mode (for configuration)
     *****************************************************************/

    void startAP(void) {
        String fss = String(cfg::fs_ssid);
        display_debug(fss.substring(0, 16), fss.substring(16));
        wifiConfig();
        wifi_state = AP_RUNNING;
    }

    //update WiFi SSIDs list

    /*****************************************************************
     * WiFi auto connecting script                                   *
     *****************************************************************/
    void connectWifi() {
        display_debug(F("Connecting to"), String(cfg::wlanssid));
        debug_out(F("SSID: '"), DEBUG_ERROR, 0);
        debug_out(cfg::wlanssid, DEBUG_ERROR, 0);
        debug_out(F("'"), DEBUG_ERROR, 1);
        debug_out(String(WiFi.status()), DEBUG_MIN_INFO, 1);
        WiFi.disconnect();
#if defined(ARDUINO_ARCH_ESP8266)
        WiFi.setOutputPower(cfg::outputPower);
        WiFi.setPhyMode(WIFI_PHY_MODE_11N);
        WiFi.setPhyMode((WiFiPhyMode_t) cfg::phyMode);
#endif
        WiFi.mode(WIFI_STA);

        //String hostname = F("NAM-");
        //hostname += esp_chipid();
        //WiFi.hostname(hostname.c_str()); // Hostname for DHCP Server.

#if defined(ARDUINO_ARCH_ESP8266)
        if (cfg::static_ip_enabled && strlen(cfg::static_ip) > 0) {
            IPAddress ip, gw, mask, dns;
            bool ok = ip.fromString(cfg::static_ip);
            if (!gw.fromString(cfg::static_gw)) gw = ip;
            if (!mask.fromString(cfg::static_mask)) mask = IPAddress(255, 255, 255, 0);
            if (!dns.fromString(cfg::static_dns)) dns = gw;
            if (ok) {
                WiFi.config(ip, gw, mask, dns);
                debug_out(F("Static IP enabled: "), DEBUG_MIN_INFO, 0);
                debug_out(cfg::static_ip, DEBUG_MIN_INFO, 1);
            }
        } else {
            WiFi.config(IPAddress(0,0,0,0), IPAddress(0,0,0,0), IPAddress(0,0,0,0));  // wymus DHCP
        }
#endif
        WiFi.hostname(cfg::fs_ssid); // Hostname for DHCP Server
        WiFi.begin(cfg::wlanssid, cfg::wlanpwd); // Start WiFI

        waitForWifiToConnect(40);
        debug_out("", DEBUG_MIN_INFO, 1);
        if (WiFi.status() != WL_CONNECTED) {
            if (strlen(cfg::fbssid)) {
                display_debug(F("Connecting to"), String(cfg::fbssid));
                debug_out(F("Failed to connect to WiFi. Trying to connect to fallback WiFi"), DEBUG_ERROR);
                debug_out(cfg::fbssid, DEBUG_ERROR);
                WiFi.begin(cfg::fbssid, cfg::fbpwd); // Start WiFI
                waitForWifiToConnect(40);
            }
            if (WiFi.status() != WL_CONNECTED) {
                startAP();
            } else {
                wifi_state = CLIENT;
            }
        } else {
            wifi_state = CLIENT;
        }
        debug_out(F("WiFi connected\nIP address: "), DEBUG_MIN_INFO, 0);
        debug_out(WiFi.localIP().toString(), DEBUG_MIN_INFO, 1);
    }

    void time_is_set(void) {
        sntp_time_is_set = true;
    }

    static bool acquireNetworkTime() {
        int retryCount = 0;
        debug_out(F("Setting time using SNTP"), DEBUG_MIN_INFO, 1);
        time_t now = time(nullptr);
        debug_out(ctime(&now), DEBUG_MIN_INFO, 1);
        debug_out(NTP_SERVER, DEBUG_MIN_INFO, 1);
#ifdef ARDUINO_ARCH_ESP8266
        settimeofday_cb(time_is_set);
        configTime(0, cfg::summertime ? 7200 :3600, NTP_SERVER);
#elif defined(ARDUINO_ARCH_ESP32)
        configTime(0, 3600, NTP_SERVER);
        struct tm timeinfo;
        if (getLocalTime(&timeinfo))
            time_is_set();
#endif
        while (retryCount++ < 20) {
            // later than 2000/01/01:00:00:00
            if (sntp_time_is_set) {
                now = time(nullptr);
                debug_out(ctime(&now), DEBUG_MIN_INFO, 1);
                return true;
            }
            delay(500);
            debug_out(".", DEBUG_MIN_INFO, 0);
        }
        debug_out(F("\nrouter/gateway:"), DEBUG_MIN_INFO, 1);
        retryCount = 0;
        configTime(0, 0, WiFi.gatewayIP().toString().c_str());
        while (retryCount++ < 20) {
            // later than 2000/01/01:00:00:00
            if (sntp_time_is_set) {
                now = time(nullptr);
                debug_out(ctime(&now), DEBUG_MIN_INFO, 1);
                return true;
            }
            delay(500);
            debug_out(".", DEBUG_MIN_INFO, 0);
        }
        return false;
    }

    void stopWifi() {
        debug_out(F("Stopping WiFi"), DEBUG_MED_INFO);
        if (WiFi.isConnected()) {
            settingsSaved = true;
            settings.ip_address = WiFi.localIP();
            settings.ip_gateway = WiFi.gatewayIP();
            settings.ip_mask = WiFi.subnetMask();
            settings.ip_dns1 = WiFi.dnsIP(0);
            settings.ip_dns2 = WiFi.dnsIP(1);
            memcpy(settings.wifi_bssid, WiFi.BSSID(), 6);
            settings.wifi_channel = WiFi.channel();
        } else settingsSaved = false;

        WiFi.mode(WIFI_OFF);
        wifi_state = UNSET;
    }

    void tryToReconnect() {
        if (wifi_state == CLIENT && !WiFi.isConnected()) {
            debug_out(F("Connection lost, reconnecting "), DEBUG_MIN_INFO, 0);
            WiFi.reconnect();
            NAMNetwork::waitForWifiToConnect(20);
            debug_out("", DEBUG_MIN_INFO, 1);
            if (WiFi.status() != WL_CONNECTED) {
                //still no connection
                debug_out(F("Still no WiFi, turn off..."), DEBUG_MIN_INFO);
                WiFi.mode(WIFI_OFF);
                delay(2000);
                debug_out(F("WiFi, reconnecting"), DEBUG_MIN_INFO);
                WiFi.mode(WIFI_STA);
                WiFi.begin(cfg::wlanssid, cfg::wlanpwd); // Start WiFI
                NAMNetwork::waitForWifiToConnect(20);
            }
        }
    }

    //config network
    void configNetwork() {
#ifdef ETHERNET
        WiFi.onEvent(NAMNetwork::networkEvent);
        debugOutLn(F("Ethernet start"), DEBUG_MIN_INFO);
        ETH.begin();
#endif
        if (strlen(cfg::wlanssid) > 0) {
            NAMNetwork::connectWifi();
            if (NAMNetwork::wifi_state == NAMNetwork::CLIENT) {
                got_ntp = NAMNetwork::acquireNetworkTime();
                debug_out(F("NTP time "), DEBUG_MIN_INFO, 0);
                debug_out(String(got_ntp ? "" : "not ") + F("received"), DEBUG_MIN_INFO, 1);
                if (cfg::auto_update) {
                    updateFW();
                }
            }
        } else {
            wifi_state = UNSET;
#ifdef ETHERNET
            return; //don't start by default AP on eth board. It should start after a while when no eth connection
#endif

            NAMNetwork::startAP();
        }
    }
}
