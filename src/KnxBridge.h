#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

class Preferences;
class NukiWrapper;
class NukiOpenerWrapper;
class NukiNetwork;

// Group addresses of the KNX <-> Nuki bridge (0 = not configured).
// All addresses are three-level ("main/middle/device"), stored as the raw
// 16-bit KNX group address. See KNX.md for the DPT/semantics of each GA.
struct KnxGroupAddresses
{
    uint16_t action = 0;       // DPT 1.001: lock 1 = lock / 0 = unlock, opener 1 = activate RTO / 0 = deactivate RTO
    uint16_t unlock = 0;       // DPT 1.001: write 1 -> unlock
    uint16_t unlatch = 0;      // DPT 1.001: write 1 -> unlatch
    uint16_t lockNgo = 0;      // DPT 1.001: write 1 -> lock'n'go
    uint16_t state = 0;        // 1 octet enum, see KnxBridge::statusByteDocumentation in KNX.md
    uint16_t binaryLocked = 0; // DPT 1.001: 1 = locked/locking, 0 = otherwise
    uint16_t door = 0;         // DPT 1.001: 1 = door open, 0 = door closed
    uint16_t battery = 0;      // DPT 5.001: charge level in percent
};

// Bridge between KNX TP (OpenKNX nanoBCU, NCN5120/5121/5130 on UART) and the
// paired Nuki lock/opener (BLE, handled by NukiWrapper/NukiOpenerWrapper).
//
// Two variants share this class:
//
// - esp32-knx (NUKI_KNX_ENABLED): the TP data-link layer is the OpenKNX
//   stack's TPUart layer (OpenKNX/tpuart) used directly: it detects the
//   NCN5120 baud rate (19200/38400), identifies the chip and handles
//   repetitions/acknowledgement. Group telegrams are handled directly
//   (no ETS/Bau07B0 group-object tables): the individual address and the
//   eight group addresses above are configured here in Nuki Hub.
//
// - esp32-knx-ets (NUKI_KNX_ENABLED + NUKI_KNX_ETS_ENABLED): the full
//   OpenKNX knx stack (OpenKNX/knx, Bau07B0 mask 07B0) runs on top of the
//   same TPUart data-link layer. The device is a regular ETS-programmable
//   KNX device: ETS assigns the individual address and downloads the
//   address/association/group-object tables and parameters (see the
//   knxprod file in knxprod/). ETS owns the individual address and group
//   addresses; only the UART and programming button/LED pins stay in the
//   Nuki Hub web interface. The eight group addresses above then mirror
//   the first ETS association of group objects 1..8 (0 = not linked).
//
// In all other builds this class is a no-op stub with the same API.
class KnxBridge
{
public:
    KnxBridge(Preferences* preferences, NukiWrapper* nuki, NukiOpenerWrapper* nukiOpener, NukiNetwork* network);
    ~KnxBridge();

    // Reads the KNX preferences and, when enabled and compiled in, starts
    // the TP-UART data-link layer. A reboot is required after changing
    // UART pins, the individual address or the group addresses (ETS variant:
    // UART and programming button/LED pins). In the ETS variant this also
    // restores the ETS-downloaded tables from EEPROM emulation (KNX_FLASH_SIZE)
    // and registers the group-object callbacks once ETS has programmed the device.
    void initialize();

    // Called periodically from the KNX task created in main.cpp: drives
    // the data-link layer, answers GroupValue_Read requests and publishes
    // lock status changes to KNX.
    void update();

    bool enabled() const { return _enabled; }
    bool connected() const;
    uint32_t baudRate() const;
    const char* chipName() const; // e.g. "NCN5130", "Unknown" while not identified
    uint16_t individualAddress() const { return _ownIa; }
    const KnxGroupAddresses& groupAddresses() const { return _groupAddresses; }
    const char* bcuStateName() const;

    // ETS variant (esp32-knx-ets): true when compiled with NUKI_KNX_ETS_ENABLED.
    // etsConfigured() is true once ETS has downloaded the application (tables
    // loaded) and the device was restarted by ETS; progMode() mirrors the
    // programming-mode state shown by the programming LED. toggleProgMode()
    // is safe to call from the web server task; the KNX task applies it.
    // etsGroupAddress(goNumber) returns the first group address ETS linked
    // to the given group object (1..8), or 0 when unlinked/not configured.
    bool etsEnabled() const;
    bool etsConfigured() const;
    bool progMode() const;
    void toggleProgMode();
    uint16_t etsGroupAddress(uint16_t goNumber) const;

    // Address helpers. Group addresses use the three-level format
    // (main 0-31 / middle 0-7 / device 0-255), individual addresses
    // "area.line.device" (0-15 / 0-15 / 0-255). Empty text is accepted
    // by isValidGroupAddressText() and means "GA disabled".
    static bool parseGroupAddress(const char* text, uint16_t& out);
    static bool parseIndividualAddress(const char* text, uint16_t& out);
    static bool isValidGroupAddressText(const char* text);
    static void formatGroupAddress(uint16_t ga, char* buffer, size_t bufferSize);
    static void formatIndividualAddress(uint16_t ia, char* buffer, size_t bufferSize);

private:
    struct Impl;
    Impl* _impl = nullptr;

    void onGroupTelegram(uint16_t destination, const uint8_t* apdu, uint8_t apduLength);
    void triggerLockAction(const char* action);
    void triggerOpenerAction(const char* action);
    bool sendGroupValue(uint16_t groupAddress, const uint8_t* apdu, uint8_t apduLength);
    bool sendDpt1(uint16_t groupAddress, bool value, bool response);
    bool sendOctet(uint16_t groupAddress, uint8_t value, bool response);
    void publishStatus(bool force);
    void publishConnectedState();
    void answerReadRequests();

    // ETS variant helpers (esp32-knx-ets only; declared unconditionally so
    // the manual/stub builds keep the same class layout).
    void pollProgButton();
    bool registerEtsGroupObjects(); // false when the ETS group-object table is too small
    void snapshotEtsGroupAddresses();
    void publishEtsState(bool configured);
    void armStatusStartupDelay();
    void onEtsGroupObjectUpdated(uint16_t asap);

    Preferences* _preferences = nullptr;
    NukiWrapper* _nuki = nullptr;
    NukiOpenerWrapper* _nukiOpener = nullptr;
    NukiNetwork* _network = nullptr;

    bool _enabled = false;
    uint16_t _ownIa = 0;
    KnxGroupAddresses _groupAddresses;
    char _mqttPath[64] = {0};

    // Status cache, only touched from update() (the KNX task).
    bool _wasConnected = false;
    bool _cacheValid = false;
    int _lastStatusByte = -1;
    int _lastBinaryLocked = -1;
    int _lastDoor = -1;
    int _lastBatteryPercent = -1;

    // ETS variant state, only touched from update() (the KNX task) except
    // _progButtonPin/_progLedPin which are set in initialize().
    bool _goReady = false;              // group-object DPTs/callbacks registered
    bool _etsGoErrorLogged = false;     // group-object table too small (logged once)
    int _lastEtsConfigured = -1;        // last published MQTT value (-1 = never)
    int _lastProgModePublished = -1;    // last published MQTT value (-1 = never)
    uint16_t _lastPublishedIa = 0xFFFF; // last published MQTT value
    int _progButtonPin = -1;            // -1 = no physical programming button
    int _progLedPin = -1;               // -1 = no programming LED
    int _progBtnRawLevel = -1;          // last raw level read from the button pin
    int _progBtnStableLevel = -1;       // debounced level (HIGH = released)
    uint32_t _progBtnChangedAtMs = 0;   // millis() of the last raw level change
    int _etsLastInputValue[4] = {-1, -1, -1, -1}; // GOs 1..4, -1 = no telegram yet
    bool _etsStatusDelayPending = false; // startup status delay armed
    uint32_t _etsStatusDelayUntilMs = 0; // millis() deadline for the startup status delay

    // Set from the data-link frame callback, consumed in update().
    std::atomic<bool> _readState{false};
    std::atomic<bool> _readBinaryLocked{false};
    std::atomic<bool> _readDoor{false};
    std::atomic<bool> _readBattery{false};
};
