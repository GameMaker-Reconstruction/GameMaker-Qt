#pragma once

#include <cstdint>
#include <cstring>
#include <string_view>
#include <vector>

namespace gmide::compiler {

// High-performance contiguous in-memory little-endian binary writer.
// Eliminates per-field seek/syscall overhead: all chunk sizes and offset tables
// are patched in O(1) directly in RAM before writing the final buffer once.
class BinaryBuffer {
public:
    explicit BinaryBuffer(size_t initialCapacity = 2 * 1024 * 1024) {
        m_data.reserve(initialCapacity);
    }

    size_t pos() const noexcept { return m_data.size(); }
    uint32_t pos32() const noexcept { return static_cast<uint32_t>(m_data.size()); }
    const uint8_t* data() const noexcept { return m_data.data(); }
    uint8_t* mutableData() noexcept { return m_data.data(); }
    size_t size() const noexcept { return m_data.size(); }
    bool empty() const noexcept { return m_data.empty(); }

    void reserve(size_t cap) { m_data.reserve(cap); }
    void clear() noexcept { m_data.clear(); }

    inline void writeU8(uint8_t v) {
        m_data.push_back(v);
    }

    inline void writeI16(int16_t v) {
        writeRaw(&v, sizeof(v));
    }

    inline void writeU16(uint16_t v) {
        writeRaw(&v, sizeof(v));
    }

    inline void writeI32(int32_t v) {
        writeRaw(&v, sizeof(v));
    }

    inline void writeU32(uint32_t v) {
        writeRaw(&v, sizeof(v));
    }

    inline void writeI64(int64_t v) {
        writeRaw(&v, sizeof(v));
    }

    inline void writeU64(uint64_t v) {
        writeRaw(&v, sizeof(v));
    }

    inline void writeF32(float v) {
        writeRaw(&v, sizeof(v));
    }

    inline void writeF64(double v) {
        writeRaw(&v, sizeof(v));
    }

    inline void writeBool32(bool v) {
        writeI32(v ? 1 : 0);
    }

    inline void writeFourCC(std::string_view tag) {
        uint8_t four[4] = {' ', ' ', ' ', ' '};
        const size_t n = tag.size() < 4 ? tag.size() : 4;
        for (size_t i = 0; i < n; ++i) {
            four[i] = static_cast<uint8_t>(tag[i]);
        }
        writeRaw(four, 4);
    }

    inline void writeRaw(const void* src, size_t len) {
        if (len == 0) return;
        const size_t oldSize = m_data.size();
        m_data.resize(oldSize + len);
        std::memcpy(m_data.data() + oldSize, src, len);
    }

    inline void writeZeros(size_t count) {
        if (count == 0) return;
        m_data.resize(m_data.size() + count, 0);
    }

    inline void alignTo(size_t alignment) {
        if (alignment <= 1) return;
        const size_t mask = alignment - 1;
        const size_t rem = m_data.size() & mask;
        if (rem != 0) {
            m_data.resize(m_data.size() + (alignment - rem), 0);
        }
    }

    // Reserve 4 bytes and return byte offset for later O(1) patching
    inline uint32_t reserveU32() {
        const uint32_t site = pos32();
        writeU32(0);
        return site;
    }

    inline uint32_t readU32(uint32_t site) const noexcept {
        uint32_t value = 0;
        if (static_cast<size_t>(site) + 4 <= m_data.size()) {
            std::memcpy(&value, m_data.data() + site, 4);
        }
        return value;
    }

    inline void patchU32(uint32_t site, uint32_t value) noexcept {
        if (static_cast<size_t>(site) + 4 <= m_data.size()) {
            std::memcpy(m_data.data() + site, &value, 4);
        }
    }

    inline void patchI32(uint32_t site, int32_t value) noexcept {
        if (static_cast<size_t>(site) + 4 <= m_data.size()) {
            std::memcpy(m_data.data() + site, &value, 4);
        }
    }

    // Patch a pointer slot with the current write cursor position
    inline void patchOffsetHere(uint32_t site) noexcept {
        patchU32(site, pos32());
    }

    // Patch a chunk length field written right before chunk payload (length = pos - site - 4)
    inline uint32_t patchChunkSizeHere(uint32_t sizeSite) noexcept {
        const uint32_t len = pos32() - sizeSite - 4u;
        patchU32(sizeSite, len);
        return len;
    }

private:
    std::vector<uint8_t> m_data;
};

} // namespace gmide::compiler
