#include "WebCfgServer.h"
#include "WebCfgServerConstants.h"
#include "PreferencesKeys.h"
#include "Logger.h"
#include "RestartReason.h"

#ifndef NUKI_HUB_UPDATER
#ifdef NUKI_KNX_ENABLED
#include "KnxBridge.h"

extern KnxBridge* knxBridge;

#ifdef NUKI_KNX_ETS_ENABLED
// ETS variant: the individual address and group objects are owned by ETS
// (downloaded via Bau07B0); only the UART and programming button/LED pins
// remain configurable here. -1 disables the programming button/LED.
static const Setting etsKnxSettings[] =
{
    {"KNXENA", "Enable KNX bridge (nanoBCU on UART2)", preference_knx_enabled, SettingType::Bool, 0, 0, 0, 0, "", SettingEffect::RestartNoReconnect},
    {"KNXRX", "UART RX pin (nanoBCU TX)", preference_knx_uart_rx, SettingType::Int, 16, 0, 39, 2, "", SettingEffect::RestartNoReconnect, false, 0, true},
    {"KNXTX", "UART TX pin (nanoBCU RX)", preference_knx_uart_tx, SettingType::Int, 17, 0, 39, 2, "", SettingEffect::RestartNoReconnect, false, 0, true},
    {"KNXPRGB", "Programming button GPIO (-1 = web toggle only)", preference_knx_prog_btn_pin, SettingType::Int, 0, 0, 0, 2, "", SettingEffect::RestartNoReconnect, false, 0, true},
    {"KNXPRGL", "Programming LED GPIO (-1 = none)", preference_knx_prog_led_pin, SettingType::Int, 2, 0, 0, 2, "", SettingEffect::RestartNoReconnect, false, 0, true},
};

static const size_t etsKnxSettingsCount = sizeof(etsKnxSettings) / sizeof(etsKnxSettings[0]);

esp_err_t WebCfgServer::buildKnxConfigHtml(PsychicRequest *request, PsychicResponse* resp)
{
    PsychicStreamResponse response(resp, "text/html");
    response.beginSend();
    buildHtmlHeader(&response);
    response.print("<form method=\"post\" action=\"post\">");
    response.print("<input type=\"hidden\" name=\"page\" value=\"saveknxcfg\">");
    response.print("<h3>KNX Configuration (ETS)</h3>");
    response.print("<p>Connect an OpenKNX nanoBCU (NCN5120/5121/5130, 3.3V UART) to UART2: nanoBCU TX to the RX pin and nanoBCU RX to the TX pin below, plus GND. Power the ESP32 separately (USB/5V), the nanoBCU supply is not sufficient for Wi-Fi/BLE. Baud rate (19200/38400, 8E1) is detected automatically.</p>");
    response.print("<p>This build is programmed with ETS: import <code>nuki_hub_knx_ets.knxprod</code> into the ETS catalog (see KNX.md), add the device to your project, enable programming mode (button below or the configured programming button), and download. The individual address, group addresses and parameters are assigned in ETS; only the UART and programming button/LED pins below are configured here. Saving reboots the hub.</p>");

    if(knxBridge != nullptr)
    {
        response.print("<table>");
        response.print("<tr><td>KNX bridge enabled</td><td>");
        response.print(knxBridge->enabled() ? "Yes" : "No");
        response.print("</td></tr>");
        printParameter(&response, "KNX TP-UART connected", knxBridge->connected() ? "Yes" : "No");
        if(knxBridge->connected())
        {
            char baudArr[8];
            snprintf(baudArr, sizeof(baudArr), "%u", knxBridge->baudRate());
            printParameter(&response, "BCU chip", knxBridge->chipName());
            printParameter(&response, "UART baud", baudArr);
        }
        printParameter(&response, "Programmed with ETS", knxBridge->etsConfigured() ? "Yes" : "No");
        char iaArr[16] = {0};
        const uint16_t ia = knxBridge->individualAddress();
        if(ia != 0 && ia != 0xFFFF)
        {
            KnxBridge::formatIndividualAddress(ia, iaArr, sizeof(iaArr));
        }
        else
        {
            strncpy(iaArr, "not programmed", sizeof(iaArr) - 1);
        }
        printParameter(&response, "Individual address (ETS)", iaArr);
        printParameter(&response, "Programming mode", knxBridge->progMode() ? "On" : "Off");
        if(knxBridge->etsConfigured())
        {
            struct GoLabel { uint16_t go; const char* label; };
            const GoLabel goLabels[] = {
                {1, "Action GA (ETS, first linked)"},
                {2, "Unlock GA (ETS, first linked)"},
                {3, "Unlatch GA (ETS, first linked)"},
                {4, "Lock'n'Go GA (ETS, first linked)"},
                {5, "State GA (ETS, first linked)"},
                {6, "Binary locked GA (ETS, first linked)"},
                {7, "Door sensor GA (ETS, first linked)"},
                {8, "Battery GA (ETS, first linked)"},
            };
            for(const GoLabel& entry : goLabels)
            {
                char gaArr[16] = {0};
                const uint16_t ga = knxBridge->etsGroupAddress(entry.go);
                if(ga != 0)
                {
                    KnxBridge::formatGroupAddress(ga, gaArr, sizeof(gaArr));
                }
                else
                {
                    strncpy(gaArr, "- (not linked)", sizeof(gaArr) - 1);
                }
                printParameter(&response, entry.label, gaArr);
            }
        }
        response.print("</table>");
        response.print("<p><a href=\"/get?page=knxprog\">Toggle programming mode</a> (or press the programming button)</p>");
    }

    response.print("<table>");
    printSetting(&response, etsKnxSettings, etsKnxSettingsCount, "KNXENA");
    printSetting(&response, etsKnxSettings, etsKnxSettingsCount, "KNXRX");
    printSetting(&response, etsKnxSettings, etsKnxSettingsCount, "KNXTX");
    printSetting(&response, etsKnxSettings, etsKnxSettingsCount, "KNXPRGB");
    printSetting(&response, etsKnxSettings, etsKnxSettingsCount, "KNXPRGL");
    response.print("</table>");
    response.print("<div class=\"actions\"><input type=\"submit\" name=\"submit\" value=\"Save\"></div>");
    response.print("</form>");
    buildHtmlFooter(&response);
    return response.endSend();
}

void WebCfgServer::processKnxArgs(PsychicRequest *request)
{
    const int oldRx = _preferences->getInt(preference_knx_uart_rx, 16);
    const int oldTx = _preferences->getInt(preference_knx_uart_tx, 17);
    const int oldBtn = _preferences->getInt(preference_knx_prog_btn_pin, 0);
    const int oldLed = _preferences->getInt(preference_knx_prog_led_pin, 2);

    ProcessArgsState state;
    applySettings(request, etsKnxSettings, etsKnxSettingsCount, state);

    const auto pinInvalid = [this](int pin)
    {
        return pin < -1 || pin > 39 || (pin >= 0 && !_gpio->isPinAvailable(pin));
    };

    int rx = _preferences->getInt(preference_knx_uart_rx, 16);
    int tx = _preferences->getInt(preference_knx_uart_tx, 17);
    if(rx < 0 || tx < 0 || rx == tx || pinInvalid(rx) || pinInvalid(tx))
    {
        Log->printf("KNX ETS: invalid UART pins RX=%d TX=%d, keeping RX GPIO%d TX GPIO%d\n", rx, tx, oldRx, oldTx);
        _preferences->putInt(preference_knx_uart_rx, oldRx);
        _preferences->putInt(preference_knx_uart_tx, oldTx);
        rx = oldRx;
        tx = oldTx;
    }

    const int btn = _preferences->getInt(preference_knx_prog_btn_pin, 0);
    if(pinInvalid(btn) || btn == rx || btn == tx)
    {
        Log->printf("KNX ETS: invalid programming button pin %d, keeping GPIO%d\n", btn, oldBtn);
        _preferences->putInt(preference_knx_prog_btn_pin, oldBtn);
    }

    const int led = _preferences->getInt(preference_knx_prog_led_pin, 2);
    const int effectiveBtn = _preferences->getInt(preference_knx_prog_btn_pin, 0);
    if(pinInvalid(led) || led == rx || led == tx || (led >= 0 && led == effectiveBtn))
    {
        Log->printf("KNX ETS: invalid programming LED pin %d, keeping GPIO%d\n", led, oldLed);
        _preferences->putInt(preference_knx_prog_led_pin, oldLed);
    }
}
#else // !NUKI_KNX_ETS_ENABLED (manual esp32-knx web configuration)

static const Setting knxSettings[] =
{
    {"KNXENA", "Enable KNX bridge (nanoBCU on UART2)", preference_knx_enabled, SettingType::Bool, 0, 0, 0, 0, "", SettingEffect::RestartNoReconnect},
    {"KNXIA", "KNX individual address (area.line.device)", preference_knx_ia, SettingType::String, 0, 0, 0, 11, "", SettingEffect::RestartNoReconnect},
    {"KNXRX", "UART RX pin (nanoBCU TX)", preference_knx_uart_rx, SettingType::Int, 16, 0, 39, 2, "", SettingEffect::RestartNoReconnect, false, 0, true},
    {"KNXTX", "UART TX pin (nanoBCU RX)", preference_knx_uart_tx, SettingType::Int, 17, 0, 39, 2, "", SettingEffect::RestartNoReconnect, false, 0, true},
    {"KNXACT", "Action GA DPT1 (lock: 1=lock 0=unlock, opener: 1=RTO on 0=RTO off)", preference_knx_ga_action, SettingType::String, 0, 0, 0, 11, "", SettingEffect::RestartNoReconnect},
    {"KNXUNL", "Unlock GA DPT1 (write 1)", preference_knx_ga_unlock, SettingType::String, 0, 0, 0, 11, "", SettingEffect::RestartNoReconnect},
    {"KNXUNLA", "Unlatch GA DPT1 (write 1)", preference_knx_ga_unlatch, SettingType::String, 0, 0, 0, 11, "", SettingEffect::RestartNoReconnect},
    {"KNXLNGO", "Lock'n'Go GA DPT1 (write 1)", preference_knx_ga_lockngo, SettingType::String, 0, 0, 0, 11, "", SettingEffect::RestartNoReconnect},
    {"KNXSTA", "State GA (1 octet, see KNX.md)", preference_knx_ga_state, SettingType::String, 0, 0, 0, 11, "", SettingEffect::RestartNoReconnect},
    {"KNXBIN", "Binary locked GA DPT1 (1=locked)", preference_knx_ga_binary, SettingType::String, 0, 0, 0, 11, "", SettingEffect::RestartNoReconnect},
    {"KNXDOOR", "Door sensor GA DPT1 (1=open, 0=closed)", preference_knx_ga_door, SettingType::String, 0, 0, 0, 11, "", SettingEffect::RestartNoReconnect},
    {"KNXBAT", "Battery GA DPT5.001 (percent)", preference_knx_ga_battery, SettingType::String, 0, 0, 0, 11, "", SettingEffect::RestartNoReconnect},
};

static const size_t knxSettingsCount = sizeof(knxSettings) / sizeof(knxSettings[0]);

esp_err_t WebCfgServer::buildKnxConfigHtml(PsychicRequest *request, PsychicResponse* resp)
{
    PsychicStreamResponse response(resp, "text/html");
    response.beginSend();
    buildHtmlHeader(&response);
    response.print("<form method=\"post\" action=\"post\">");
    response.print("<input type=\"hidden\" name=\"page\" value=\"saveknxcfg\">");
    response.print("<h3>KNX Configuration</h3>");
    response.print("<p>Connect an OpenKNX nanoBCU (NCN5120/5121/5130, 3.3V UART) to UART2: nanoBCU TX to the RX pin and nanoBCU RX to the TX pin below, plus GND. Power the ESP32 separately (USB/5V), the nanoBCU supply is not sufficient for Wi-Fi/BLE. Baud rate (19200/38400, 8E1) is detected automatically. Empty group addresses are disabled. Saving reboots the hub. See KNX.md in the project for wiring and the group address mapping.</p>");

    if(knxBridge != nullptr && knxBridge->enabled())
    {
        response.print("<table>");
        printParameter(&response, "KNX TP-UART connected", knxBridge->connected() ? "Yes" : "No");
        if(knxBridge->connected())
        {
            char baudArr[8];
            snprintf(baudArr, sizeof(baudArr), "%u", knxBridge->baudRate());
            printParameter(&response, "BCU chip", knxBridge->chipName());
            printParameter(&response, "UART baud", baudArr);
        }
        response.print("</table>");
    }

    response.print("<table>");
    printSetting(&response, knxSettings, knxSettingsCount, "KNXENA");
    printSetting(&response, knxSettings, knxSettingsCount, "KNXIA");
    printSetting(&response, knxSettings, knxSettingsCount, "KNXRX");
    printSetting(&response, knxSettings, knxSettingsCount, "KNXTX");
    printSetting(&response, knxSettings, knxSettingsCount, "KNXACT");
    printSetting(&response, knxSettings, knxSettingsCount, "KNXUNL");
    printSetting(&response, knxSettings, knxSettingsCount, "KNXUNLA");
    printSetting(&response, knxSettings, knxSettingsCount, "KNXLNGO");
    printSetting(&response, knxSettings, knxSettingsCount, "KNXSTA");
    printSetting(&response, knxSettings, knxSettingsCount, "KNXBIN");
    printSetting(&response, knxSettings, knxSettingsCount, "KNXDOOR");
    printSetting(&response, knxSettings, knxSettingsCount, "KNXBAT");
    response.print("</table>");
    response.print("<div class=\"actions\"><input type=\"submit\" name=\"submit\" value=\"Save\"></div>");
    response.print("</form>");
    buildHtmlFooter(&response);
    return response.endSend();
}

void WebCfgServer::processKnxArgs(PsychicRequest *request)
{
    // Snapshot the current values; invalid entries below are rolled back
    // instead of stored, because applySettings() stores strings as sent.
    const String oldIa = _preferences->getString(preference_knx_ia, "1.1.250");
    const String oldAction = _preferences->getString(preference_knx_ga_action, "");
    const String oldUnlock = _preferences->getString(preference_knx_ga_unlock, "");
    const String oldUnlatch = _preferences->getString(preference_knx_ga_unlatch, "");
    const String oldLockNgo = _preferences->getString(preference_knx_ga_lockngo, "");
    const String oldState = _preferences->getString(preference_knx_ga_state, "");
    const String oldBinary = _preferences->getString(preference_knx_ga_binary, "");
    const String oldDoor = _preferences->getString(preference_knx_ga_door, "");
    const String oldBattery = _preferences->getString(preference_knx_ga_battery, "");
    const int oldRx = _preferences->getInt(preference_knx_uart_rx, 16);
    const int oldTx = _preferences->getInt(preference_knx_uart_tx, 17);

    ProcessArgsState state;
    applySettings(request, knxSettings, knxSettingsCount, state);

    auto restoreString = [&](char* key, const String& oldValue, const char* what)
    {
        Log->printf("KNX: invalid %s, keeping '%s'\n", what, oldValue.c_str());
        _preferences->putString(key, oldValue);
    };

    uint16_t address = 0;
    if(!KnxBridge::parseIndividualAddress(_preferences->getString(preference_knx_ia, "").c_str(), address))
    {
        restoreString(preference_knx_ia, oldIa, "individual address");
    }

    struct GaEntry { char* key; const String* oldValue; const char* what; };
    const GaEntry gaEntries[] =
    {
        {preference_knx_ga_action, &oldAction, "action GA"},
        {preference_knx_ga_unlock, &oldUnlock, "unlock GA"},
        {preference_knx_ga_unlatch, &oldUnlatch, "unlatch GA"},
        {preference_knx_ga_lockngo, &oldLockNgo, "lock'n'go GA"},
        {preference_knx_ga_state, &oldState, "state GA"},
        {preference_knx_ga_binary, &oldBinary, "binary locked GA"},
        {preference_knx_ga_door, &oldDoor, "door sensor GA"},
        {preference_knx_ga_battery, &oldBattery, "battery GA"},
    };
    for(const GaEntry& entry : gaEntries)
    {
        if(!KnxBridge::isValidGroupAddressText(_preferences->getString(entry.key, "").c_str()))
        {
            restoreString(entry.key, *entry.oldValue, entry.what);
        }
    }

    const int rx = _preferences->getInt(preference_knx_uart_rx, 16);
    const int tx = _preferences->getInt(preference_knx_uart_tx, 17);
    if(rx == tx || !_gpio->isPinAvailable(rx) || !_gpio->isPinAvailable(tx))
    {
        Log->printf("KNX: invalid UART pins RX=%d TX=%d, keeping RX GPIO%d TX GPIO%d\n", rx, tx, oldRx, oldTx);
        _preferences->putInt(preference_knx_uart_rx, oldRx);
        _preferences->putInt(preference_knx_uart_tx, oldTx);
    }
}
#endif // !NUKI_KNX_ETS_ENABLED
#endif // NUKI_KNX_ENABLED
#endif // !NUKI_HUB_UPDATER
