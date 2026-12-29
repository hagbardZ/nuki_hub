#include "KnxBridge.h"

#include <Arduino.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "Logger.h"
#include <Preferences.h>
#include "PreferencesKeys.h"

#ifdef NUKI_KNX_ENABLED
#include "TPUart.h"
#include "TPUart/Interface/ESP32.h"
#include "MqttTopics.h"
#include "NukiNetwork.h"
#include "NukiOpenerWrapper.h"
#include "NukiWrapper.h"
#include "driver/uart.h"

#ifdef NUKI_KNX_ETS_ENABLED
// Full OpenKNX knx stack (Bau07B0) on top of the same TPUart data-link layer.
// KNX_NO_AUTOMATIC_GLOBAL_INSTANCE (build flag) suppresses the library's
// global `knx` instance; this bridge owns its facade instead.
#include <knx.h>
#include "knx/property.h"

// Bau07B0 with public access to the address/association tables (protected
// base members), used to mirror the ETS-linked group addresses for display.
class NukiKnxBau : public Bau07B0
{
public:
    explicit NukiKnxBau(Platform& platform) : Bau07B0(platform) {}
    AddressTableObject& addressTable() { return _addrTable; }
    AssociationTableObject& associationTable() { return _assocTable; }

    void individualAddressWriteIndication(HopCountType hopType, const SecurityControl &secCtrl, uint16_t newaddress) override
    {
        print("ETS IA write indication: ");
        println(newaddress, HEX);
        Bau07B0::individualAddressWriteIndication(hopType, secCtrl, newaddress);
        const uint16_t current = deviceObject().individualAddress();
        print("ETS IA after write: ");
        println(current, HEX);
        if(current == newaddress)
        {
            memory().writeMemory();
            println("ETS IA persisted");
        }
    }

    void individualAddressSerialNumberWriteIndication(Priority priority, HopCountType hopType, const SecurityControl &secCtrl, uint16_t newIndividualAddress,
                                                      uint8_t* knxSerialNumber) override
    {
        const uint16_t before = deviceObject().individualAddress();
        Bau07B0::individualAddressSerialNumberWriteIndication(priority, hopType, secCtrl, newIndividualAddress, knxSerialNumber);
        if(deviceObject().individualAddress() != before)
        {
            memory().writeMemory();
            println("ETS IA persisted (SerialNumberWrite)");
        }
    }
};

// Ownership: the facade deletes the platform (Esp32Platform); the bau and
// the TPUart interface are deleted by ~KnxBridge (bau first, then facade).
struct KnxBridge::Impl
{
    TPUart::Interface::ESP32* interface = nullptr;
    Esp32Platform* platform = nullptr;
    NukiKnxBau* bau = nullptr;
    KnxFacade<Esp32Platform, NukiKnxBau>* knx = nullptr;
};
#else
struct KnxBridge::Impl
{
    TPUart::Interface::ESP32* interface = nullptr;
    TPUart::DataLinkLayer* dll = nullptr;
};
#endif
#endif

namespace
{

// Parses "a<sep>b<sep>c" with per-part limits, rejecting trailing garbage.
bool parseThreePart(const char* text, char separator, int maxA, int maxB, int maxC, uint16_t& outA, uint16_t& outB, uint16_t& outC)
{
    if(text == nullptr)
    {
        return false;
    }

    while(*text == ' ')
    {
        text++;
    }

    char* end = nullptr;
    long a = strtol(text, &end, 10);
    if(end == text || *end != separator || a < 0 || a > maxA)
    {
        return false;
    }

    long b = strtol(end + 1, &end, 10);
    if(end == nullptr || *end != separator || b < 0 || b > maxB)
    {
        return false;
    }

    long c = strtol(end + 1, &end, 10);
    if(end == nullptr || c < 0 || c > maxC)
    {
        return false;
    }

    while(*end == ' ')
    {
        end++;
    }
    if(*end != '\0')
    {
        return false;
    }

    outA = (uint16_t)a;
    outB = (uint16_t)b;
    outC = (uint16_t)c;
    return true;
}

#ifndef NUKI_KNX_ETS_ENABLED
uint16_t readGroupAddress(Preferences* preferences, const char* key)
{
    String text = preferences->getString(key, "");
    uint16_t ga = 0;
    if(text.length() > 0 && !KnxBridge::parseGroupAddress(text.c_str(), ga))
    {
        Log->printf("KNX: invalid group address '%s' in preference %s, GA disabled\n", text.c_str(), key);
        return 0;
    }
    return ga;
}
#endif // !NUKI_KNX_ETS_ENABLED

#ifdef NUKI_KNX_ENABLED
bool readUartPins(Preferences* preferences, int& rxPin, int& txPin)
{
    rxPin = preferences->getInt(preference_knx_uart_rx, 16);
    txPin = preferences->getInt(preference_knx_uart_tx, 17);
    if(rxPin < 0 || rxPin > 39 || txPin < 0 || txPin > 39 || rxPin == txPin)
    {
        Log->printf("KNX: invalid UART pins RX=%d TX=%d, KNX bridge disabled\n", rxPin, txPin);
        return false;
    }
    return true;
}
#endif

// Group object numbers, must match the ComObjects in the knxprod file.
constexpr uint16_t KNX_GO_ACTION = 1;
constexpr uint16_t KNX_GO_UNLOCK = 2;
constexpr uint16_t KNX_GO_UNLATCH = 3;
constexpr uint16_t KNX_GO_LOCKNGO = 4;
constexpr uint16_t KNX_GO_STATE = 5;
constexpr uint16_t KNX_GO_BINARY_LOCKED = 6;
constexpr uint16_t KNX_GO_DOOR = 7;
constexpr uint16_t KNX_GO_BATTERY = 8;
constexpr uint16_t KNX_GO_COUNT = 8;

#ifdef NUKI_KNX_ETS_ENABLED
// ETS application identity. Keep in sync with knxprod/nuki_hub_knx_ets.xml
// (knxprod/check_knxprod.py verifies manufacturer/application/mask/objects):
// manufacturer 0x00FA is the KNX Association test ID for unregistered/test
// products; a distributed product needs its own assigned manufacturer ID.
constexpr uint16_t KNX_ETS_MANUFACTURER_ID = 0x00FA;
constexpr uint16_t KNX_ETS_APPLICATION_NUMBER = 20040; // 0x4E48
constexpr uint8_t KNX_ETS_APPLICATION_VERSION = 2;
// Memory-validity key for the EEPROM-emulated ETS tables: bump when the
// group-object layout, datapoint types or parameter block layout change
// (forces ETS re-download).
constexpr uint16_t KNX_ETS_DEVICE_VERSION = 2;
constexpr uint8_t KNX_ETS_HARDWARE_TYPE[6] = {'N', 'H', 'K', 'E', 'T', 'S'};
// Parameter bytes in the knxprod parameter block (size 5 bytes):
// byte 0: 1 = send status telegrams once after startup/connect (default), 0 = only
//         update the group objects silently so bus reads still answer correctly.
// byte 1: action/input polarity (0 = normal default, 1 = inverted).
// byte 2: allowed KNX commands (bit 0 = unlock, bit 1 = unlatch, bit 2 = lock'n'go).
// byte 3: 0 = process every input telegram (default), 1 = ignore repeats.
// byte 4: status telegram startup delay in seconds (0..255, default 0).
constexpr uint32_t KNX_ETS_PARAM_SEND_ON_INIT = 0;
constexpr uint32_t KNX_ETS_PARAM_ACTION_POLARITY = 1;
constexpr uint32_t KNX_ETS_PARAM_ALLOW_UNLOCK = 2;
constexpr uint32_t KNX_ETS_PARAM_ALLOW_UNLATCH = 2;
constexpr uint32_t KNX_ETS_PARAM_ALLOW_LOCKNGO = 2;
constexpr uint32_t KNX_ETS_PARAM_IGNORE_REPEATS = 3;
constexpr uint32_t KNX_ETS_PARAM_STATUS_STARTUP_DELAY = 4;
constexpr uint8_t KNX_ETS_BIT_UNLOCK = 0;
constexpr uint8_t KNX_ETS_BIT_UNLATCH = 1;
constexpr uint8_t KNX_ETS_BIT_LOCKNGO = 2;

void knxProgLedNoop()
{
}

bool isValidOptionalPin(int pin)
{
    return pin == -1 || (pin >= 0 && pin <= 39);
}
#endif // NUKI_KNX_ETS_ENABLED

} // namespace

bool KnxBridge::parseGroupAddress(const char* text, uint16_t& out)
{
    uint16_t mainGroup = 0;
    uint16_t middleGroup = 0;
    uint16_t device = 0;
    if(!parseThreePart(text, '/', 31, 7, 255, mainGroup, middleGroup, device))
    {
        return false;
    }
    out = (uint16_t)((mainGroup << 11) | (middleGroup << 8) | device);
    return true;
}

bool KnxBridge::parseIndividualAddress(const char* text, uint16_t& out)
{
    uint16_t area = 0;
    uint16_t line = 0;
    uint16_t device = 0;
    if(!parseThreePart(text, '.', 15, 15, 255, area, line, device))
    {
        return false;
    }
    out = (uint16_t)((area << 12) | (line << 8) | device);
    // 0.0.0 is the programming address and must not be used as a source address.
    return out != 0;
}

bool KnxBridge::isValidGroupAddressText(const char* text)
{
    if(text == nullptr || text[0] == '\0')
    {
        return true;
    }
    uint16_t ga = 0;
    return parseGroupAddress(text, ga);
}

void KnxBridge::formatGroupAddress(uint16_t ga, char* buffer, size_t bufferSize)
{
    snprintf(buffer, bufferSize, "%u/%u/%u", ga >> 11, (ga >> 8) & 0x07, ga & 0xFF);
}

void KnxBridge::formatIndividualAddress(uint16_t ia, char* buffer, size_t bufferSize)
{
    snprintf(buffer, bufferSize, "%u.%u.%u", ia >> 12, (ia >> 8) & 0x0F, ia & 0xFF);
}

KnxBridge::KnxBridge(Preferences* preferences, NukiWrapper* nuki, NukiOpenerWrapper* nukiOpener, NukiNetwork* network)
    : _preferences(preferences), _nuki(nuki), _nukiOpener(nukiOpener), _network(network)
{
    const String mqttPath = _preferences->getString(preference_mqtt_lock_path, "nukihub");
    strncpy(_mqttPath, mqttPath.c_str(), sizeof(_mqttPath) - 1);
}

KnxBridge::~KnxBridge()
{
#ifdef NUKI_KNX_ENABLED
    if(_impl != nullptr)
    {
#ifdef NUKI_KNX_ETS_ENABLED
        // Deletion order matters: the bau owns the TPUart data-link layer
        // (deleted with it), the facade deletes the platform. Delete the
        // bau before the facade/platform it references.
        delete _impl->bau;
        delete _impl->knx;
        delete _impl->interface;
#else
        if(_impl->dll != nullptr)
        {
            _impl->dll->end();
            delete _impl->dll;
        }
        delete _impl->interface;
#endif
        delete _impl;
    }
#endif
}

void KnxBridge::initialize()
{
    _enabled = _preferences->getBool(preference_knx_enabled, false);
    if(!_enabled)
    {
        return;
    }

#ifndef NUKI_KNX_ENABLED
    Log->println("KNX bridge enabled in preferences but this firmware was built without KNX support (use the esp32-knx or esp32-knx-ets build)");
    _enabled = false;
    return;
#elif defined(NUKI_KNX_ETS_ENABLED)
    int rxPin = 0;
    int txPin = 0;
    if(!readUartPins(_preferences, rxPin, txPin))
    {
        _enabled = false;
        return;
    }

    _progButtonPin = _preferences->getInt(preference_knx_prog_btn_pin, 0);
    _progLedPin = _preferences->getInt(preference_knx_prog_led_pin, 2);
    if(!isValidOptionalPin(_progButtonPin) || !isValidOptionalPin(_progLedPin) ||
       (_progButtonPin >= 0 && _progButtonPin == _progLedPin) ||
       _progButtonPin == rxPin || _progButtonPin == txPin ||
       _progLedPin == rxPin || _progLedPin == txPin)
    {
        Log->printf("KNX: invalid programming button/LED pins button=%d led=%d, KNX bridge disabled\n", _progButtonPin, _progLedPin);
        _enabled = false;
        return;
    }
    if(_progButtonPin >= 0)
    {
        pinMode(_progButtonPin, INPUT_PULLUP);
        _progBtnRawLevel = digitalRead(_progButtonPin);
        _progBtnStableLevel = _progBtnRawLevel;
        _progBtnChangedAtMs = millis();
    }

    Log->printf("KNX ETS: starting Bau07B0 stack on UART2, RX GPIO%d TX GPIO%d, programming button GPIO%d, programming LED GPIO%d\n",
                rxPin, txPin, _progButtonPin, _progLedPin);

    _impl = new Impl();
    _impl->interface = new TPUart::Interface::ESP32(rxPin, txPin, UART_NUM_2);
    _impl->platform = new Esp32Platform();
    _impl->platform->interface(_impl->interface);
    _impl->bau = new NukiKnxBau(*_impl->platform);
    _impl->knx = new KnxFacade<Esp32Platform, NukiKnxBau>(*_impl->bau);

    // Device identity must be set before readMemory(): the stored ETS tables
    // are validated against manufacturer/hardware type/device version.
    _impl->knx->manufacturerId(KNX_ETS_MANUFACTURER_ID);
    _impl->knx->hardwareType(KNX_ETS_HARDWARE_TYPE);
    _impl->knx->version(KNX_ETS_DEVICE_VERSION);
    const uint8_t progVersion[5] = {
        (uint8_t)(KNX_ETS_MANUFACTURER_ID >> 8), (uint8_t)KNX_ETS_MANUFACTURER_ID,
        (uint8_t)(KNX_ETS_APPLICATION_NUMBER >> 8), (uint8_t)KNX_ETS_APPLICATION_NUMBER,
        KNX_ETS_APPLICATION_VERSION};
    _impl->bau->parameters().property(PID_PROG_VERSION)->write(0, 1, progVersion);

    // Restores the ETS-downloaded address/association/group-object tables and
    // parameters from EEPROM emulation (KNX_FLASH_SIZE bytes in NVS).
    _impl->knx->readMemory();
    _ownIa = _impl->knx->individualAddress();

    if(_progLedPin >= 0)
    {
        _impl->knx->ledPin((uint32_t)_progLedPin);
        _impl->knx->ledPinActiveOn(HIGH);
    }
    else
    {
        _impl->knx->setProgLedOnCallback(&knxProgLedNoop);
        _impl->knx->setProgLedOffCallback(&knxProgLedNoop);
    }
    // No facade button interrupt: the pin is polled (debounced) in the KNX task.
    _impl->knx->buttonPin(-1);
    _impl->knx->start();

    if(_impl->knx->configured())
    {
        char iaArr[16];
        formatIndividualAddress(_ownIa, iaArr, sizeof(iaArr));
        Log->printf("KNX ETS: restored ETS configuration, individual address %s\n", iaArr);
    }
    else
    {
        Log->println("KNX ETS: not programmed by ETS yet (use programming mode and the knxprod file, see KNX.md)");
    }
#else
    const String iaText = _preferences->getString(preference_knx_ia, "");
    if(!parseIndividualAddress(iaText.c_str(), _ownIa))
    {
        Log->printf("KNX: invalid or missing individual address '%s', KNX bridge disabled\n", iaText.c_str());
        _enabled = false;
        return;
    }

    _groupAddresses.action = readGroupAddress(_preferences, preference_knx_ga_action);
    _groupAddresses.unlock = readGroupAddress(_preferences, preference_knx_ga_unlock);
    _groupAddresses.unlatch = readGroupAddress(_preferences, preference_knx_ga_unlatch);
    _groupAddresses.lockNgo = readGroupAddress(_preferences, preference_knx_ga_lockngo);
    _groupAddresses.state = readGroupAddress(_preferences, preference_knx_ga_state);
    _groupAddresses.binaryLocked = readGroupAddress(_preferences, preference_knx_ga_binary);
    _groupAddresses.door = readGroupAddress(_preferences, preference_knx_ga_door);
    _groupAddresses.battery = readGroupAddress(_preferences, preference_knx_ga_battery);

    int rxPin = 0;
    int txPin = 0;
    if(!readUartPins(_preferences, rxPin, txPin))
    {
        _enabled = false;
        return;
    }

    char iaArr[16];
    formatIndividualAddress(_ownIa, iaArr, sizeof(iaArr));
    Log->printf("KNX: starting OpenKNX TPUart layer on UART2, RX GPIO%d TX GPIO%d, individual address %s\n", rxPin, txPin, iaArr);

    _impl = new Impl();
    _impl->interface = new TPUart::Interface::ESP32(rxPin, txPin, UART_NUM_2);
    _impl->dll = new TPUart::DataLinkLayer(*_impl->interface);

    _impl->dll->registerFrameCallback([this](TPUart::Frame& frame)
    {
        if(!frame.isValid() || frame.isTransmitted() || frame.source() == _ownIa || !frame.isGroupAddress())
        {
            return;
        }
        if(frame.isExtended())
        {
            // Extended frames are not produced for the short DPT1/DPT5 telegrams
            // this bridge handles; ignore them instead of misparsing them.
            Log->println("KNX: ignoring extended frame");
            return;
        }
        const uint8_t apduLength = (uint8_t)((frame.data(5) & 0x0F) + 1);
        if(apduLength < 2 || apduLength > 15)
        {
            return;
        }
        uint8_t apdu[15] = {0};
        for(uint8_t i = 0; i < apduLength; i++)
        {
            apdu[i] = frame.data(6 + i);
        }
        onGroupTelegram(frame.destination(), apdu, apduLength);
    });

    // Group telegrams are not acknowledged in KNX TP; acknowledge only
    // telegrams addressed to our own individual address.
    _impl->dll->registerCheckAcknowledge([this](uint16_t destination, bool isGroupAddress) -> TPUart::AckType
    {
        if(!isGroupAddress && destination == _ownIa)
        {
            return TPUart::AckType::Addressed;
        }
        return TPUart::AckType::None;
    });

    _impl->dll->registerMessage([](const char* message, bool error)
    {
        if(error)
        {
            Log->printf("KNX TP-UART: %s\n", message);
        }
    });

    // Non-blocking: the layer searches the NCN5120 baud rate (19200/38400)
    // and identifies the chip, driven by dll->loop() in update().
    _impl->dll->begin(TPUart::BcuType::Ncn5120);
    _impl->dll->setOwnAddress(_ownIa);
    _impl->dll->setRepetitions(3, 3);
#endif
}

bool KnxBridge::connected() const
{
#if defined(NUKI_KNX_ENABLED) && defined(NUKI_KNX_ETS_ENABLED)
    return _impl != nullptr && _impl->bau != nullptr && _impl->bau->getDataLinkLayer() != nullptr &&
           _impl->bau->getDataLinkLayer()->isConnected();
#elif defined(NUKI_KNX_ENABLED)
    return _impl != nullptr && _impl->dll != nullptr && _impl->dll->isConnected();
#else
    return false;
#endif
}

uint32_t KnxBridge::baudRate() const
{
#if defined(NUKI_KNX_ENABLED) && defined(NUKI_KNX_ETS_ENABLED)
    return _impl != nullptr && _impl->bau != nullptr && _impl->bau->getDataLinkLayer() != nullptr
               ? _impl->bau->getDataLinkLayer()->getTPUart().connectedBaudRate()
               : 0;
#elif defined(NUKI_KNX_ENABLED)
    return _impl != nullptr && _impl->dll != nullptr ? _impl->dll->connectedBaudRate() : 0;
#else
    return 0;
#endif
}

const char* KnxBridge::chipName() const
{
#if defined(NUKI_KNX_ENABLED) && defined(NUKI_KNX_ETS_ENABLED)
    return _impl != nullptr && _impl->bau != nullptr && _impl->bau->getDataLinkLayer() != nullptr
               ? TPUart::bcuChipName(_impl->bau->getDataLinkLayer()->getTPUart().bcuChip())
               : "Unknown";
#elif defined(NUKI_KNX_ENABLED)
    return _impl != nullptr && _impl->dll != nullptr ? TPUart::bcuChipName(_impl->dll->bcuChip()) : "Unknown";
#else
    (void)this;
    return "Unknown";
#endif
}

const char* KnxBridge::bcuStateName() const
{
#if defined(NUKI_KNX_ENABLED) && defined(NUKI_KNX_ETS_ENABLED)
    return _impl != nullptr && _impl->bau != nullptr && _impl->bau->getDataLinkLayer() != nullptr
               ? _impl->bau->getDataLinkLayer()->getTPUart().bcuStateName()
               : "Unknown";
#elif defined(NUKI_KNX_ENABLED)
    return _impl != nullptr && _impl->dll != nullptr ? _impl->dll->bcuStateName() : "Unknown";
#else
    (void)this;
    return "Unknown";
#endif
}

bool KnxBridge::etsEnabled() const
{
#ifdef NUKI_KNX_ETS_ENABLED
    return true;
#else
    (void)this;
    return false;
#endif
}

bool KnxBridge::etsConfigured() const
{
#if defined(NUKI_KNX_ENABLED) && defined(NUKI_KNX_ETS_ENABLED)
    return _impl != nullptr && _impl->knx != nullptr && _impl->knx->configured();
#else
    (void)this;
    return false;
#endif
}

bool KnxBridge::progMode() const
{
#if defined(NUKI_KNX_ENABLED) && defined(NUKI_KNX_ETS_ENABLED)
    return _impl != nullptr && _impl->knx != nullptr && _impl->knx->progMode();
#else
    (void)this;
    return false;
#endif
}

void KnxBridge::toggleProgMode()
{
#if defined(NUKI_KNX_ENABLED) && defined(NUKI_KNX_ETS_ENABLED)
    if(_impl != nullptr && _impl->knx != nullptr)
    {
        // Only sets a flag consumed by the facade loop in the KNX task.
        _impl->knx->toggleProgMode();
    }
#else
    (void)this;
#endif
}

uint16_t KnxBridge::etsGroupAddress(uint16_t goNumber) const
{
    switch(goNumber)
    {
    case KNX_GO_ACTION:
        return _groupAddresses.action;
    case KNX_GO_UNLOCK:
        return _groupAddresses.unlock;
    case KNX_GO_UNLATCH:
        return _groupAddresses.unlatch;
    case KNX_GO_LOCKNGO:
        return _groupAddresses.lockNgo;
    case KNX_GO_STATE:
        return _groupAddresses.state;
    case KNX_GO_BINARY_LOCKED:
        return _groupAddresses.binaryLocked;
    case KNX_GO_DOOR:
        return _groupAddresses.door;
    case KNX_GO_BATTERY:
        return _groupAddresses.battery;
    default:
        return 0;
    }
}

void KnxBridge::update()
{
    if(!_enabled)
    {
        return;
    }

#if defined(NUKI_KNX_ENABLED) && defined(NUKI_KNX_ETS_ENABLED)
    if(_impl == nullptr || _impl->knx == nullptr)
    {
        return;
    }

    pollProgButton();
    _impl->knx->loop();

    const bool isConnected = connected();
    if(isConnected != _wasConnected)
    {
        _wasConnected = isConnected;
        _cacheValid = false;
        publishConnectedState();
        if(isConnected)
        {
            armStatusStartupDelay();
            Log->printf("KNX ETS: TP-UART connected, chip %s, baud %u\n", chipName(), baudRate());
        }
        else
        {
            _etsStatusDelayPending = false;
            Log->println("KNX ETS: TP-UART connection lost");
        }
    }

    const bool configured = _impl->knx->configured();
    if(configured && !_goReady)
    {
        // Only mark ready when the table really holds all eight group
        // objects; publishStatus()/callbacks index them without checks.
        _goReady = registerEtsGroupObjects();
        if(_goReady)
        {
            _cacheValid = false;
            armStatusStartupDelay();
        }
    }
    else if(!configured && _goReady)
    {
        _goReady = false;
        _etsStatusDelayPending = false;
    }

    _ownIa = _impl->knx->individualAddress();
    if(configured)
    {
        snapshotEtsGroupAddresses();
    }
    publishEtsState(configured);

    if(isConnected && configured)
    {
        if(_etsStatusDelayPending && (int32_t)(millis() - _etsStatusDelayUntilMs) >= 0)
        {
            _etsStatusDelayPending = false;
            _cacheValid = false;
        }
        publishStatus(false);
    }
#elif defined(NUKI_KNX_ENABLED)
    if(_impl == nullptr || _impl->dll == nullptr)
    {
        return;
    }

    _impl->dll->loop();

    const bool isConnected = _impl->dll->isConnected();
    if(isConnected != _wasConnected)
    {
        _wasConnected = isConnected;
        _cacheValid = false;
        publishConnectedState();
        if(isConnected)
        {
            Log->printf("KNX: TP-UART connected, chip %s, baud %u\n", chipName(), baudRate());
        }
        else
        {
            Log->println("KNX: TP-UART connection lost");
        }
    }

    if(isConnected)
    {
        answerReadRequests();
        publishStatus(false);
    }
#endif
}

#if defined(NUKI_KNX_ENABLED) && defined(NUKI_KNX_ETS_ENABLED)
void KnxBridge::pollProgButton()
{
    if(_progButtonPin < 0)
    {
        return;
    }
    const int raw = digitalRead(_progButtonPin);
    const uint32_t now = millis();
    if(raw != _progBtnRawLevel)
    {
        _progBtnRawLevel = raw;
        _progBtnChangedAtMs = now;
    }
    if(raw != _progBtnStableLevel && now - _progBtnChangedAtMs >= 50)
    {
        _progBtnStableLevel = raw;
        if(raw == LOW)
        {
            // Button with pull-up pressed (active LOW) toggles programming mode.
            toggleProgMode();
        }
    }
}

bool KnxBridge::registerEtsGroupObjects()
{
    GroupObjectTableObject& table = _impl->knx->bau().groupObjectTable();
    if(table.entryCount() < KNX_GO_COUNT)
    {
        if(!_etsGoErrorLogged)
        {
            _etsGoErrorLogged = true;
            Log->printf("KNX ETS: group-object table has only %u entries (expected %u), KNX group communication disabled\n",
                        table.entryCount(), KNX_GO_COUNT);
        }
        return false;
    }

    _impl->knx->getGroupObject(KNX_GO_ACTION).dataPointType(DPT_Switch);
    _impl->knx->getGroupObject(KNX_GO_UNLOCK).dataPointType(DPT_Switch);
    _impl->knx->getGroupObject(KNX_GO_UNLATCH).dataPointType(DPT_Switch);
    _impl->knx->getGroupObject(KNX_GO_LOCKNGO).dataPointType(DPT_Switch);
    _impl->knx->getGroupObject(KNX_GO_STATE).dataPointType(DPT_Value_1_Ucount);
    _impl->knx->getGroupObject(KNX_GO_BINARY_LOCKED).dataPointType(DPT_Switch);
    _impl->knx->getGroupObject(KNX_GO_DOOR).dataPointType(DPT_Switch);
    _impl->knx->getGroupObject(KNX_GO_BATTERY).dataPointType(DPT_Scaling);

    for(uint16_t goNumber = KNX_GO_ACTION; goNumber <= KNX_GO_COUNT; goNumber++)
    {
        _impl->knx->getGroupObject(goNumber).callback([this](GroupObject& go)
        {
            onEtsGroupObjectUpdated(go.asap());
        });
    }
    for(int i = 0; i < 4; i++)
    {
        _etsLastInputValue[i] = -1;
    }
    Log->println("KNX ETS: group objects registered (ETS configuration active)");
    return true;
}

void KnxBridge::armStatusStartupDelay()
{
    if(_impl == nullptr || _impl->knx == nullptr || !_impl->knx->configured())
    {
        _etsStatusDelayPending = false;
        return;
    }
    const uint32_t delaySec = _impl->knx->paramByte(KNX_ETS_PARAM_STATUS_STARTUP_DELAY);
    _etsStatusDelayPending = delaySec != 0 && _impl->knx->paramByte(KNX_ETS_PARAM_SEND_ON_INIT) != 0;
    _etsStatusDelayUntilMs = millis() + delaySec * 1000U;
}

void KnxBridge::snapshotEtsGroupAddresses()
{
    // Association table maps group object number (ASAP) -> TSAP index into
    // the address table; take the first linked group address per object.
    const auto readGa = [this](uint16_t goNumber) -> uint16_t
    {
        const int32_t tsap = _impl->bau->associationTable().translateAsap(goNumber);
        return tsap >= 0 ? _impl->bau->addressTable().getGroupAddress((uint16_t)tsap) : 0;
    };
    _groupAddresses.action = readGa(KNX_GO_ACTION);
    _groupAddresses.unlock = readGa(KNX_GO_UNLOCK);
    _groupAddresses.unlatch = readGa(KNX_GO_UNLATCH);
    _groupAddresses.lockNgo = readGa(KNX_GO_LOCKNGO);
    _groupAddresses.state = readGa(KNX_GO_STATE);
    _groupAddresses.binaryLocked = readGa(KNX_GO_BINARY_LOCKED);
    _groupAddresses.door = readGa(KNX_GO_DOOR);
    _groupAddresses.battery = readGa(KNX_GO_BATTERY);
}

void KnxBridge::publishEtsState(bool configured)
{
    if(_network == nullptr)
    {
        return;
    }
    const int configuredValue = configured ? 1 : 0;
    if(configuredValue != _lastEtsConfigured)
    {
        _lastEtsConfigured = configuredValue;
        print("ETS configured: ");
        println(configured ? "yes" : "no");
        print("ETS individual address: ");
        println(_ownIa, HEX);
        _network->publishBool(_mqttPath, mqtt_topic_knx_ets_configured, configured, true);
        _lastPublishedIa = 0xFFFF;
    }
    const bool prog = progMode();
    if((int)prog != _lastProgModePublished)
    {
        _lastProgModePublished = (int)prog;
        _network->publishBool(_mqttPath, mqtt_topic_knx_ets_prog_mode, prog, true);
    }
    const uint16_t ia = (_ownIa != 0 && _ownIa != 0xFFFF) ? _ownIa : 0;
    if(ia != _lastPublishedIa)
    {
        _lastPublishedIa = ia;
        char iaArr[16];
        formatIndividualAddress(ia, iaArr, sizeof(iaArr));
        _network->publishString(_mqttPath, mqtt_topic_knx_ia, iaArr, true);
    }
}

void KnxBridge::onEtsGroupObjectUpdated(uint16_t asap)
{
    if(asap < KNX_GO_ACTION || asap > KNX_GO_LOCKNGO || _impl == nullptr || _impl->knx == nullptr)
    {
        return;
    }

    const bool rawValue = (bool)_impl->knx->getGroupObject(asap).value();
    const int goIndex = asap - KNX_GO_ACTION;
    const bool ignoreRepeats = _impl->knx->paramByte(KNX_ETS_PARAM_IGNORE_REPEATS) != 0;
    if(ignoreRepeats && _etsLastInputValue[goIndex] == (rawValue ? 1 : 0))
    {
        return;
    }
    _etsLastInputValue[goIndex] = rawValue ? 1 : 0;

    const bool value = _impl->knx->paramByte(KNX_ETS_PARAM_ACTION_POLARITY) != 0 ? !rawValue : rawValue;
    switch(asap)
    {
    case KNX_GO_ACTION:
        if(_nuki != nullptr)
        {
            triggerLockAction(value ? "lock" : "unlock");
        }
        else if(_nukiOpener != nullptr)
        {
            triggerOpenerAction(value ? "activateRTO" : "deactivateRTO");
        }
        break;
    case KNX_GO_UNLOCK:
        if(value && _impl->knx->paramBit(KNX_ETS_PARAM_ALLOW_UNLOCK, KNX_ETS_BIT_UNLOCK))
        {
            triggerLockAction("unlock");
        }
        break;
    case KNX_GO_UNLATCH:
        if(value && _impl->knx->paramBit(KNX_ETS_PARAM_ALLOW_UNLATCH, KNX_ETS_BIT_UNLATCH))
        {
            triggerLockAction("unlatch");
        }
        break;
    case KNX_GO_LOCKNGO:
        if(value && _impl->knx->paramBit(KNX_ETS_PARAM_ALLOW_LOCKNGO, KNX_ETS_BIT_LOCKNGO))
        {
            triggerLockAction("lockNgo");
        }
        break;
    default:
        break;
    }
}
#endif // NUKI_KNX_ENABLED && NUKI_KNX_ETS_ENABLED

void KnxBridge::publishConnectedState()
{
#ifdef NUKI_KNX_ENABLED
    if(_network != nullptr)
    {
        _network->publishBool(_mqttPath, mqtt_topic_knx_connected, _wasConnected, true);
        if(_wasConnected)
        {
            _network->publishString(_mqttPath, mqtt_topic_knx_chip, chipName(), true);
            char baudArr[8];
            snprintf(baudArr, sizeof(baudArr), "%u", baudRate());
            _network->publishString(_mqttPath, mqtt_topic_knx_baud, baudArr, true);
        }
    }
#endif
}

void KnxBridge::triggerLockAction(const char* action)
{

#ifdef NUKI_KNX_ENABLED
    if(_nuki == nullptr)
    {
        return;
    }
    // Same entry point (including the access-level ACL) as MQTT lock actions.
    const LockActionResult result = _nuki->onLockActionReceived(action);
    Log->printf("KNX: lock action '%s' -> %s\n", action, result == LockActionResult::Success ? "accepted" : "rejected");
#endif

}

void KnxBridge::triggerOpenerAction(const char* action)
{

#ifdef NUKI_KNX_ENABLED
    if(_nukiOpener == nullptr)
    {
        return;
    }
    const LockActionResult result = NukiOpenerWrapper::onLockActionReceivedCallback(action);
    Log->printf("KNX: opener action '%s' -> %s\n", action, result == LockActionResult::Success ? "accepted" : "rejected");
#endif

}

void KnxBridge::onGroupTelegram(uint16_t destination, const uint8_t* apdu, uint8_t apduLength)
{

#ifdef NUKI_KNX_ENABLED
    if(apduLength < 2 || apdu[0] != 0x00 || destination == 0)
    {
        return;
    }

    const uint8_t service = apdu[1] >> 6; // 0 = Read, 1 = Response, 2 = Write
    const bool isWrite = service == 2;
    const bool isRead = service == 0 && (apdu[1] & 0x3F) == 0 && apduLength == 2;

    if(_nuki != nullptr)
    {
        if(destination == _groupAddresses.action && isWrite)
        {
            triggerLockAction((apdu[1] & 0x01) ? "lock" : "unlock");
            return;
        }
        if(destination == _groupAddresses.unlock && isWrite && (apdu[1] & 0x01))
        {
            triggerLockAction("unlock");
            return;
        }
        if(destination == _groupAddresses.unlatch && isWrite && (apdu[1] & 0x01))
        {
            triggerLockAction("unlatch");
            return;
        }
        if(destination == _groupAddresses.lockNgo && isWrite && (apdu[1] & 0x01))
        {
            triggerLockAction("lockNgo");
            return;
        }
    }
    else if(_nukiOpener != nullptr && destination == _groupAddresses.action && isWrite)
    {
        triggerOpenerAction((apdu[1] & 0x01) ? "activateRTO" : "deactivateRTO");
        return;
    }

    if(isRead)
    {
        if(destination == _groupAddresses.state)
        {
            _readState.store(true);
        }
        else if(destination == _groupAddresses.binaryLocked)
        {
            _readBinaryLocked.store(true);
        }
        else if(destination == _groupAddresses.door)
        {
            _readDoor.store(true);
        }
        else if(destination == _groupAddresses.battery)
        {
            _readBattery.store(true);
        }
    }
#endif

}

bool KnxBridge::sendGroupValue(uint16_t groupAddress, const uint8_t* apdu, uint8_t apduLength)
{
#if defined(NUKI_KNX_ENABLED) && defined(NUKI_KNX_ETS_ENABLED)
    // ETS variant: telegrams are sent by the Bau07B0 stack via group objects.
    (void)groupAddress;
    (void)apdu;
    (void)apduLength;
    return false;
#elif defined(NUKI_KNX_ENABLED)
    if(groupAddress == 0 || _impl == nullptr || _impl->dll == nullptr || apduLength < 2 || apduLength > 15)
    {
        return false;
    }

    // Standard TP frame: control, source, destination, length, APDU, CRC-8.
    uint8_t frame[6 + 15 + 1] = {0};
    frame[0] = 0xBC; // standard frame, normal priority, repeat on missing ACK
    frame[1] = (uint8_t)(_ownIa >> 8);
    frame[2] = (uint8_t)_ownIa;
    frame[3] = (uint8_t)(groupAddress >> 8);
    frame[4] = (uint8_t)groupAddress;
    frame[5] = (uint8_t)(0xE0 | (apduLength - 1));
    memcpy(frame + 6, apdu, apduLength);

    uint8_t crc = 0;
    const uint8_t total = (uint8_t)(6 + apduLength);
    for(uint8_t i = 0; i < total; i++)
    {
        crc ^= frame[i];
    }
    frame[total] = (uint8_t)~crc;

    const TPUart::Frame telegram(frame, total + 1);
    return _impl->dll->pushTransmitQueue(telegram);
#else
    (void)groupAddress;
    (void)apdu;
    (void)apduLength;
    return false;
#endif
}

bool KnxBridge::sendDpt1(uint16_t groupAddress, bool value, bool response)
{
    const uint8_t apdu[2] = {0x00, (uint8_t)((response ? 0x40 : 0x80) | (value ? 0x01 : 0x00))};
    return sendGroupValue(groupAddress, apdu, sizeof(apdu));
}

bool KnxBridge::sendOctet(uint16_t groupAddress, uint8_t value, bool response)
{
    const uint8_t apdu[3] = {0x00, (uint8_t)(response ? 0x40 : 0x80), value};
    return sendGroupValue(groupAddress, apdu, sizeof(apdu));
}

namespace
{

struct KnxStatusValues
{
    bool valid = false;
    uint8_t statusByte = 0;
    bool binaryLocked = false;
    int door = -1;            // -1 unknown, 0 closed, 1 open
    int batteryPercent = -1;  // -1 unknown
};

uint8_t batteryPercentFromState(uint8_t criticalBatteryState)
{
    // Bits 7-2 hold the charge level (0-63), as in the MQTT battery level.
    int percent = (int)((criticalBatteryState >> 2) & 0x3F) * 100 / 63;
    if(percent > 100)
    {
        percent = 100;
    }
    return (uint8_t)percent;
}

} // namespace

#ifdef NUKI_KNX_ENABLED
KnxStatusValues readStatusValues(NukiWrapper* nuki, NukiOpenerWrapper* opener)
{
    KnxStatusValues status;
    if(nuki != nullptr)
    {
        const NukiLock::KeyTurnerState& state = nuki->keyTurnerState();
        status.valid = true;
        switch(state.lockState)
        {
        case NukiLock::LockState::Locked:
            status.statusByte = 0x02;
            status.binaryLocked = true;
            break;
        case NukiLock::LockState::Locking:
            status.statusByte = 0x06;
            status.binaryLocked = true;
            break;
        case NukiLock::LockState::Unlocked:
            status.statusByte = 0x03;
            break;
        case NukiLock::LockState::UnlockedLnga:
            status.statusByte = 0x05;
            break;
        case NukiLock::LockState::Unlocking:
            status.statusByte = 0x07;
            break;
        case NukiLock::LockState::Unlatched:
            status.statusByte = 0x04;
            break;
        case NukiLock::LockState::Unlatching:
            status.statusByte = 0x08;
            break;
        case NukiLock::LockState::MotorBlocked:
            status.statusByte = 0x09;
            break;
        case NukiLock::LockState::Uncalibrated:
            status.statusByte = 0x01;
            break;
        default:
            status.statusByte = 0x00;
            break;
        }
        if(state.doorSensorState == NukiLock::DoorSensorState::DoorOpened)
        {
            status.door = 1;
        }
        else if(state.doorSensorState == NukiLock::DoorSensorState::DoorClosed)
        {
            status.door = 0;
        }
        status.batteryPercent = batteryPercentFromState(state.criticalBatteryState);
    }
    else if(opener != nullptr)
    {
        const NukiOpener::OpenerState& state = opener->keyTurnerState();
        status.valid = true;
        switch(state.lockState)
        {
        case NukiOpener::LockState::Locked:
            status.statusByte = 0x02;
            status.binaryLocked = true;
            break;
        case NukiOpener::LockState::RTOactive:
            status.statusByte = 0x0B;
            break;
        case NukiOpener::LockState::Open:
            status.statusByte = 0x0A;
            break;
        case NukiOpener::LockState::Opening:
            status.statusByte = 0x08;
            break;
        case NukiOpener::LockState::Uncalibrated:
            status.statusByte = 0x01;
            break;
        default:
            status.statusByte = 0x00;
            break;
        }
        status.door = -1;
        status.batteryPercent = batteryPercentFromState(state.criticalBatteryState);
    }
    return status;
}
#endif

void KnxBridge::publishStatus(bool force)
{
#if defined(NUKI_KNX_ENABLED) && defined(NUKI_KNX_ETS_ENABLED)
    if(!_goReady || _impl == nullptr || _impl->knx == nullptr)
    {
        return;
    }
    const KnxStatusValues status = readStatusValues(_nuki, _nukiOpener);
    if(!status.valid)
    {
        return;
    }

    // First publish after (re)connect/configuration: send all status objects
    // once, unless the ETS parameter "send status on startup" is disabled or
    // the startup delay is still pending -- then only update the group-object
    // values so bus reads still answer.
    const bool firstPublish = !_cacheValid;
    const bool sendOnFirstPublish = force || (!_etsStatusDelayPending && _impl->knx->paramByte(KNX_ETS_PARAM_SEND_ON_INIT) != 0);
    const auto publishValue = [this, firstPublish, sendOnFirstPublish](GroupObject& go, const KNXValue& value, const Dpt& dpt)
    {
        if(firstPublish)
        {
            if(sendOnFirstPublish)
            {
                go.value(value, dpt);
            }
            else
            {
                go.valueNoSendCompare(value, dpt);
            }
        }
        else
        {
            go.valueCompare(value, dpt);
        }
    };

    publishValue(_impl->knx->getGroupObject(KNX_GO_STATE), KNXValue(status.statusByte), DPT_Value_1_Ucount);
    _lastStatusByte = status.statusByte;
    publishValue(_impl->knx->getGroupObject(KNX_GO_BINARY_LOCKED), KNXValue(status.binaryLocked), DPT_Switch);
    _lastBinaryLocked = status.binaryLocked ? 1 : 0;
    if(status.door >= 0)
    {
        publishValue(_impl->knx->getGroupObject(KNX_GO_DOOR), KNXValue(status.door == 1), DPT_Switch);
        _lastDoor = status.door;
    }
    if(status.batteryPercent >= 0)
    {
        publishValue(_impl->knx->getGroupObject(KNX_GO_BATTERY), KNXValue((float)status.batteryPercent), DPT_Scaling);
        _lastBatteryPercent = status.batteryPercent;
    }

    _cacheValid = true;
#elif defined(NUKI_KNX_ENABLED)
    const KnxStatusValues status = readStatusValues(_nuki, _nukiOpener);
    if(!status.valid)
    {
        return;
    }

    if((force || !_cacheValid || _lastStatusByte != status.statusByte) && sendOctet(_groupAddresses.state, status.statusByte, false))
    {
        _lastStatusByte = status.statusByte;
    }
    if((force || !_cacheValid || _lastBinaryLocked != (status.binaryLocked ? 1 : 0)) && sendDpt1(_groupAddresses.binaryLocked, status.binaryLocked, false))
    {
        _lastBinaryLocked = status.binaryLocked ? 1 : 0;
    }
    if(status.door >= 0 && (force || !_cacheValid || _lastDoor != status.door) && sendDpt1(_groupAddresses.door, status.door == 1, false))
    {
        _lastDoor = status.door;
    }
    if(status.batteryPercent >= 0 && (force || !_cacheValid || _lastBatteryPercent != status.batteryPercent))
    {
        const uint8_t scaled = (uint8_t)(status.batteryPercent * 255 / 100);
        if(sendOctet(_groupAddresses.battery, scaled, false))
        {
            _lastBatteryPercent = status.batteryPercent;
        }
    }

    _cacheValid = true;
#endif
}

void KnxBridge::answerReadRequests()
{
#if defined(NUKI_KNX_ENABLED) && defined(NUKI_KNX_ETS_ENABLED)
    // ETS variant: the Bau07B0 stack answers GroupValue_Read requests from
    // the group-object values kept current by publishStatus().
#elif defined(NUKI_KNX_ENABLED)
    const bool readState = _readState.exchange(false);
    const bool readBinaryLocked = _readBinaryLocked.exchange(false);
    const bool readDoor = _readDoor.exchange(false);
    const bool readBattery = _readBattery.exchange(false);

    if(!readState && !readBinaryLocked && !readDoor && !readBattery)
    {
        return;
    }

    const KnxStatusValues status = readStatusValues(_nuki, _nukiOpener);
    if(!status.valid)
    {
        return;
    }

    if(readState)
    {
        sendOctet(_groupAddresses.state, status.statusByte, true);
    }
    if(readBinaryLocked)
    {
        sendDpt1(_groupAddresses.binaryLocked, status.binaryLocked, true);
    }
    if(readDoor && status.door >= 0)
    {
        sendDpt1(_groupAddresses.door, status.door == 1, true);
    }
    if(readBattery && status.batteryPercent >= 0)
    {
        sendOctet(_groupAddresses.battery, (uint8_t)(status.batteryPercent * 255 / 100), true);
    }
#endif
}
