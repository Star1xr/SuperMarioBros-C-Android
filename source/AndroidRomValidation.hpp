#pragma once
#include <cstddef>
#include <cstdint>

// The hardcoded native SMB engine requires the unmodified headerless PRG0 payload.
// CRC32 D445F698 is the catalog value for its 32 KiB PRG + 8 KiB CHR;
// the Java import additionally verifies the published SHA-1 before making a copy.
namespace AndroidRomValidation {
constexpr size_t Size = 16 + 32768 + 8192;
inline bool validHeader(const uint8_t* data, size_t size) {
    return data && size == Size && data[0]=='N' && data[1]=='E' && data[2]=='S'
        && data[3]==0x1a && data[4]==2 && data[5]==1
        && (data[6]&0xf4)==0 && (data[7]&0xf3)==0;
}
inline uint32_t payloadCrc(const uint8_t* data, size_t size) {
    uint32_t crc=0xffffffffu;
    for(size_t i=0;i<size;++i) {
        crc^=data[i];
        for(unsigned j=0;j<8;++j) crc=(crc>>1)^(0xedb88320u & (0u-(crc&1u)));
    }
    return ~crc;
}
inline bool validRom(const uint8_t* data,size_t size) {
    return validHeader(data,size) && payloadCrc(data+16,size-16)==0xd445f698u;
}
}
