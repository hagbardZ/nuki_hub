/**
 * @file BleScanner.cpp
 *
 * Created: 2022
 * License: GNU GENERAL PUBLIC LICENSE (see LICENSE)
 *
 * This library provides a BLE scanner to be used by other libraries to
 * receive advertisements from BLE devices
 *
 */

#include "BleScanner.h"
#include <NimBLEUtils.h>
#include <NimBLEScan.h>
#include <NimBLEAdvertisedDevice.h>

namespace BleScanner {

Scanner::Scanner(int reservedSubscribers) {
  subscribers.reserve(reservedSubscribers);
}

Scanner::~Scanner() {
  Serial.println("Destroying scanner");
  bleScan->stop();
  Serial.println("bleScan stopped");
  bleScan->clearResults();
  Serial.println("bleScan results cleared");
  bleScan = nullptr;
  Serial.println("bleScan nulled");
}

void Scanner::initialize(const std::string& deviceName, const bool wantDuplicates, const uint16_t interval, const uint16_t window) {
  if (!NimBLEDevice::isInitialized()) {
    if (wantDuplicates) {
      #ifdef CONFIG_BTDM_BLE_SCAN_DUPL
      NimBLEDevice::setScanDuplicateCacheSize(10);
      #endif
    }
    NimBLEDevice::init(deviceName);
  }

  bleScan = NimBLEDevice::getScan();

  #ifndef BLESCANNER_USE_LATEST_NIMBLE
  bleScan->setAdvertisedDeviceCallbacks(this, wantDuplicates);
  #elif defined(NIMBLE_CPP_VERSION_MAJOR) && NIMBLE_CPP_VERSION_MAJOR >= 3
  bleScan->setCallbacks(*this, wantDuplicates);
  #else
  bleScan->setScanCallbacks(this, wantDuplicates);
  #endif
  bleScan->setInterval(interval);
  bleScan->setWindow(window);
  bleScan->setActiveScan(false);
}

void Scanner::update() {
  if (!scanningEnabled || bleScan == nullptr) {
    return;
  }

  if (_dutyOnMs > 0 && _dutyPeriodMs > _dutyOnMs) {
    if (_dutyScanOn) {
      if (!bleScan->isScanning()) {
        _dutyScanOn = false;
        _dutyPhaseStartMs = millis();
      } else if ((uint32_t)(millis() - _dutyPhaseStartMs) >= _dutyOnMs) {
        bleScan->stop();
        _dutyScanOn = false;
        _dutyPhaseStartMs = millis();
      }
      return;
    }

    if ((uint32_t)(millis() - _dutyPhaseStartMs) >= (_dutyPeriodMs - _dutyOnMs)) {
      if (!bleScan->isScanning()) {
        bleScan->setMaxResults(0);
        #ifndef BLESCANNER_USE_LATEST_NIMBLE
        bleScan->start(_dutyOnMs, nullptr, false);
        _dutyScanOn = bleScan->isScanning();
        #else
        _dutyScanOn = bleScan->start(_dutyOnMs, false, false);
        #endif
      }
      _dutyPhaseStartMs = millis();
    }
    return;
  }

  if (bleScan->isScanning()) {
    return;
  }

  if (scanDuration == 0) {
    bleScan->setMaxResults(0);
  } else {
    log_w("Ble scanner max results not 0. Be aware of memory issue due to unbridled growth of results vector");
  }

  #ifndef BLESCANNER_USE_LATEST_NIMBLE
  bool result = bleScan->start(scanDuration, nullptr, false);
  #else
  bool result = bleScan->start(scanDuration * 1000, false);
  #endif
}

void Scanner::enableScanning(bool enable) {
  scanningEnabled = enable;
  if (!enable) {
    _dutyScanOn = false;
    if (bleScan != nullptr) {
      bleScan->stop();
    }
  } else {
    _dutyScanOn = false;
    _dutyPhaseStartMs = (_dutyOnMs > 0 && _dutyPeriodMs > _dutyOnMs) ? (millis() - (_dutyPeriodMs - _dutyOnMs)) : millis();
  }
}

void Scanner::setScanDutyCycle(const uint32_t onMs, const uint32_t periodMs) {
  const bool enabled = (onMs > 0 && periodMs > onMs);
  if (!enabled) {
    if (_dutyOnMs > 0) {
      _dutyOnMs = 0;
      _dutyPeriodMs = 0;
      _dutyScanOn = false;
      _dutyPhaseStartMs = millis();
    }
    return;
  }

  if (_dutyOnMs == onMs && _dutyPeriodMs == periodMs) {
    return;
  }

  _dutyOnMs = onMs;
  _dutyPeriodMs = periodMs;
  _dutyScanOn = false;
  _dutyPhaseStartMs = millis();
  if (bleScan != nullptr && bleScan->isScanning()) {
    bleScan->stop();
  }
}

void Scanner::setScanDuration(const uint32_t value) {
  scanDuration = value;
}

void Scanner::subscribe(Subscriber* subscriber) {
  if (std::find(subscribers.begin(), subscribers.end(), subscriber) != subscribers.end()) {
    return;
  }
  subscribers.push_back(subscriber);
}

void Scanner::unsubscribe(Subscriber* subscriber) {
  auto it = std::find(subscribers.begin(), subscribers.end(), subscriber);
  if (it != subscribers.end()) {
    subscribers.erase(it);
  }
}

void Scanner::onResult(const NimBLEAdvertisedDevice* advertisedDevice) {
  for (const auto& subscriber : subscribers) {
    subscriber->onResult(advertisedDevice);
  }
}

void Scanner::whitelist(BLEAddress bleAddress) {
  NimBLEDevice::whiteListAdd(bleAddress);   
  bleScan->setFilterPolicy(BLE_HCI_SCAN_FILT_USE_WL);
}

} // namespace BleScanner