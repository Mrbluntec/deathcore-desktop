// ESCRITORIO: escritor PNG mínimo (RGBA de 8 bits, sin compresión) para
// capturas y pruebas. Sin dependencias. Los archivos salen grandes pero
// válidos para cualquier visor.
#pragma once
#include <cstdint>
#include <cstdio>
#include <vector>

namespace dcore::desktop {

inline bool writePng(const char* path, const uint8_t* rgba, uint32_t w, uint32_t h) {
    if (!path || !rgba || w == 0 || h == 0) return false;
    static uint32_t crcTable[256];
    static bool tableReady = false;
    if (!tableReady) {
        for (uint32_t n = 0; n < 256; ++n) {
            uint32_t c = n;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            crcTable[n] = c;
        }
        tableReady = true;
    }
    auto be32 = [](std::vector<uint8_t>& v, uint32_t x) {
        v.push_back(uint8_t(x >> 24)); v.push_back(uint8_t(x >> 16));
        v.push_back(uint8_t(x >> 8));  v.push_back(uint8_t(x));
    };
    // Datos crudos: por cada fila, un byte de filtro (0) + los píxeles.
    const size_t rowBytes = size_t(w) * 4;
    std::vector<uint8_t> raw;
    raw.reserve((rowBytes + 1) * h);
    for (uint32_t y = 0; y < h; ++y) {
        raw.push_back(0);
        raw.insert(raw.end(), rgba + y * rowBytes, rgba + (y + 1) * rowBytes);
    }
    // zlib con bloques "almacenados" (sin comprimir), de hasta 65535 bytes.
    std::vector<uint8_t> z;
    z.reserve(raw.size() + raw.size() / 65535 * 5 + 16);
    z.push_back(0x78); z.push_back(0x01);
    uint32_t a = 1, b = 0;
    for (size_t off = 0; off < raw.size();) {
        const size_t n = raw.size() - off < 65535 ? raw.size() - off : 65535;
        z.push_back(off + n == raw.size() ? 1 : 0);
        z.push_back(uint8_t(n)); z.push_back(uint8_t(n >> 8));
        z.push_back(uint8_t(~n)); z.push_back(uint8_t((~n) >> 8));
        for (size_t i = 0; i < n; ++i) { a = (a + raw[off + i]) % 65521; b = (b + a) % 65521; }
        z.insert(z.end(), raw.begin() + off, raw.begin() + off + n);
        off += n;
    }
    be32(z, (b << 16) | a);

    std::FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    auto chunk = [&](const char type[4], const std::vector<uint8_t>& data) {
        std::vector<uint8_t> head; be32(head, uint32_t(data.size()));
        std::fwrite(head.data(), 1, 4, f);
        uint32_t c = 0xFFFFFFFFu;
        for (int i = 0; i < 4; ++i) c = crcTable[(c ^ uint8_t(type[i])) & 0xFF] ^ (c >> 8);
        for (uint8_t d : data) c = crcTable[(c ^ d) & 0xFF] ^ (c >> 8);
        std::fwrite(type, 1, 4, f);
        if (!data.empty()) std::fwrite(data.data(), 1, data.size(), f);
        std::vector<uint8_t> tail; be32(tail, c ^ 0xFFFFFFFFu);
        std::fwrite(tail.data(), 1, 4, f);
    };
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::fwrite(sig, 1, 8, f);
    std::vector<uint8_t> ihdr;
    be32(ihdr, w); be32(ihdr, h);
    ihdr.push_back(8); ihdr.push_back(6); ihdr.push_back(0); ihdr.push_back(0); ihdr.push_back(0);
    chunk("IHDR", ihdr);
    chunk("IDAT", z);
    chunk("IEND", {});
    return std::fclose(f) == 0;
}

} // namespace dcore::desktop
