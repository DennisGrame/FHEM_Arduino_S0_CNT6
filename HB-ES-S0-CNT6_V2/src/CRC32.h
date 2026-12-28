//---------------------------------------------------------
// CRC32.h
// Original: 2019-02-28 Tom Major (CC BY-NC-SA 3.0)
//   https://creativecommons.org/licenses/by-nc-sa/3.0/
// ISO 3309 CRC-32 (100% EEPROM- & /counter-compatible to V1)
//---------------------------------------------------------

#ifndef _CRC32_H_
#define _CRC32_H_

#include <stdint.h>

class CRC32 {

private:
    uint32_t _crc;

public:
    CRC32() { reset(); }

    void reset()
    {
        _crc = 0xFFFFFFFFUL;    // CRC-32 ISO 3309
    }

    void update(uint8_t byte)
    {
        _crc = _crc ^ byte;
        for (uint8_t i = 0; i < 8; i++) {
            uint32_t mask = -(_crc & 1UL);
            _crc          = (_crc >> 1) ^ (0xEDB88320UL & mask);
        }
    }

    void update(uint32_t dword)
    {
        for (int8_t i = 3; i >= 0; i--) {
            uint8_t byte = (dword >> (i * 8)) & 0xFFU;    // MSByte first
            update(byte);
        }
    }

    uint32_t finalize()
    {
        return ~_crc;    // CRC-32 ISO 3309
    }
};

#endif
