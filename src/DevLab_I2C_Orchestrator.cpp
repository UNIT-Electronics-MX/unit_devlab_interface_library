/*
  DevLab_I2C_Orchestrator.cpp

  Organization:
  UNIT Electronics - DevLab Ecosystem

  Author:
  Jonathan Mejorado Lopez

  License:
  MIT License
*/

#include "DevLab_I2C_Orchestrator.h"

DevLab_I2C_Orchestrator::DevLab_I2C_Orchestrator(TwoWire &wire, uint32_t clock)
    : DevLab_I2C_Common(wire, clock, 0) {
}

bool DevLab_I2C_Orchestrator::begin() {
    return beginCommon();
}

bool DevLab_I2C_Orchestrator::begin(uint8_t sdaPin, uint8_t sclPin) {
    _sda = sdaPin; _scl = sclPin;
    return beginCommon(sdaPin, sclPin);
}

bool DevLab_I2C_Orchestrator::beginRecovered(uint8_t sdaPin, uint8_t sclPin, uint32_t timeoutUs, bool restart) {
    _sda = sdaPin; _scl = sclPin;
    return devlabBeginI2CBusRecovered(sdaPin, sclPin, _clock, timeoutUs, restart);
}

void DevLab_I2C_Orchestrator::setClock(uint32_t clock) {
    setClockCommon(clock);
}

bool DevLab_I2C_Orchestrator::ping(uint8_t address) {
    #if defined(ARDUINO_ARCH_RP2040) || defined(ARDUINO_ARCH_RP2350)
        // Address-only writes are bit-banged by this core and can leave the next
        // transfer timing out. A one byte read uses the I2C peripheral instead.
        const uint8_t received = _wire->requestFrom(address, (uint8_t)1);
        while (_wire->available()) _wire->read();
        return received == 1;
    #else
        _wire->beginTransmission(address);
        return (_wire->endTransmission() == 0);
#endif
}

bool DevLab_I2C_Orchestrator::writeCommand(uint8_t address, uint8_t command) {
    _wire->beginTransmission(address);
    _wire->write(command);
    _lastError = _wire->endTransmission();
    return (_lastError == 0);
}

bool DevLab_I2C_Orchestrator::recoverBus(uint32_t timeoutUs) {
    if (_sda == 0xFF || _scl == 0xFF) return false;
    return devlabBeginI2CBusRecovered(_sda, _scl, _clock, timeoutUs, true);
}

// One retry after a bus recovery, only when the WRITE of the command failed at
// bus level. If the write succeeded and only the read failed, the command may
// already have been executed (LED pulse, reset, staged write), so it is not
// repeated. A NACK on the address or data byte (Wire error 2 or 3) means the
// device is absent or busy, not that the bus is stuck. Some cores (arduino-pico)
// report an absent address as error 4, the same as a bus error, so the recovery
// back-off below is what keeps polling an absent address cheap.
bool DevLab_I2C_Orchestrator::transact(uint8_t address, uint8_t command, uint8_t *data, size_t len, uint16_t delayMs) {
    if (transactOnce(address, command, data, len, delayMs)) {
        clearBlock(address);
        return true;
    }
    if (_lastError == 0 || _lastError == 2 || _lastError == 3) return false;
    if (recoveryBlocked(address)) return false;
    if (recoverBus() && transactOnce(address, command, data, len, delayMs)) {
        clearBlock(address);
        return true;
    }
    blockRecovery(address);
    return false;
}

bool DevLab_I2C_Orchestrator::recoveryBlocked(uint8_t address) {
    for (uint8_t i = 0; i < kBackoffSlots; i++) {
        if (_boAddr[i] == address) {
            if ((int32_t)(millis() - _boUntil[i]) < 0) return true;
            _boAddr[i] = 0xFF;   // back-off expired
        }
    }
    return false;
}

void DevLab_I2C_Orchestrator::blockRecovery(uint8_t address) {
    uint8_t slot = 0xFF;
    for (uint8_t i = 0; i < kBackoffSlots; i++) {
        if (_boAddr[i] == address) { slot = i; break; }
        if (slot == 0xFF && _boAddr[i] == 0xFF) slot = i;
    }
    if (slot == 0xFF) {            // table full: replace the oldest entry
        slot = _boNext;
        _boNext = (uint8_t)((_boNext + 1U) % kBackoffSlots);
    }
    _boAddr[slot] = address;
    _boUntil[slot] = millis() + kRecoverBackoffMs;
}

void DevLab_I2C_Orchestrator::clearBlock(uint8_t address) {
    for (uint8_t i = 0; i < kBackoffSlots; i++) {
        if (_boAddr[i] == address) _boAddr[i] = 0xFF;
    }
}

bool DevLab_I2C_Orchestrator::transactOnce(uint8_t address, uint8_t command, uint8_t *data, size_t len, uint16_t delayMs) {
    if (!writeCommand(address, command)) {
        return false;
    }
    if (delayMs > 0) {
        delay(delayMs);
    }
    uint8_t received = 0;
    received = _wire->requestFrom(address, (uint8_t)len);

    if (received != len) {
      while (_wire->available()) _wire->read();
      return false;
    }

    for (size_t i = 0; i < len; i++) {
        data[i] = _wire->read();
    }
    return true;
}