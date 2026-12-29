#pragma once

#include "compiler/assets/BinaryBuffer.h"

#include <QString>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace gmide::compiler {

// High-speed in-memory GameMaker IFF FORM writer matching GMS 1.4 Class127 / IFF.cs.
// - O(1) string interning & linear-pass STRG offset patching
// - Dense integer patch-target handles for TPAG entries, timeline events, etc.
// - Exact GMS 1.4 chunk alignment semantics (alignment padding precedes previous chunk's size patch)
class IffWriter {
public:
    explicit IffWriter(size_t initialCapacity = 4 * 1024 * 1024);

    BinaryBuffer& buf() noexcept { return m_buf; }
    const BinaryBuffer& buf() const noexcept { return m_buf; }

    // Begin/end root "FORM" container
    void beginForm();
    void endForm();

    // Begin a named 4-char chunk (if align > 1, aligns previous chunk end before patching its size)
    void beginChunk(std::string_view fourCC, size_t alignment = 1);
    void endCurrentChunk();

    // O(1) string interning -> returns 0-based STRG index
    uint32_t internString(std::string_view utf8);
    uint32_t internString(const char* utf8) { return internString(std::string_view(utf8 ? utf8 : "")); }
    uint32_t internString(const QString& str);

    // Reserve a 4-byte STRG pointer at current position (patched when writeStrgChunk() runs)
    void writeStringRef(std::string_view utf8);
    void writeStringRef(const char* utf8) { writeStringRef(std::string_view(utf8 ? utf8 : "")); }
    void writeStringRef(const QString& str);
    void writeNullableStringRef(const QString& str, bool nullWhenEmpty = false);

    // Generic object/TPAG patch targets (dense handles -> zero hash map lookups on resolve)
    uint32_t createPatchTarget();
    void writePatchRef(uint32_t targetHandle);
    void resolvePatchTargetHere(uint32_t targetHandle);

    // Pointer-list helpers (matching GMS WADSaver method_9 / method_10)
    // Writes i32(count) + count zero-initialized 4-byte pointer slots, returning slot offsets.
    std::vector<uint32_t> beginPointerList(uint32_t count);

    // Emits the STRG chunk and resolves every recorded string reference in one linear pass
    void writeStrgChunk();

    uint32_t stringCount() const noexcept { return static_cast<uint32_t>(m_strings.size()); }

private:
    BinaryBuffer m_buf;
    uint32_t m_formSizeSite = 0;
    uint32_t m_activeChunkSizeSite = 0;
    bool m_hasActiveChunk = false;

    std::vector<std::string> m_strings;
    std::unordered_map<std::string, uint32_t> m_stringToId;
    std::vector<std::vector<uint32_t>> m_stringPatchSites;

    std::vector<std::vector<uint32_t>> m_objectPatchSites;
};

} // namespace gmide::compiler
