#include "compiler/backends/gms14/IffWriter.h"

namespace gmide::compiler {

IffWriter::IffWriter(size_t initialCapacity) : m_buf(initialCapacity) {
    m_strings.reserve(1024);
    m_stringToId.reserve(1024);
    m_stringPatchSites.reserve(1024);
    m_objectPatchSites.reserve(1024);
}

void IffWriter::beginForm() {
    m_buf.clear();
    m_hasActiveChunk = false;
    m_buf.writeFourCC("FORM");
    m_formSizeSite = m_buf.reserveU32();
}

void IffWriter::endForm() {
    endCurrentChunk();
    m_buf.patchChunkSizeHere(m_formSizeSite);
}

void IffWriter::beginChunk(std::string_view fourCC, size_t alignment) {
    if (m_hasActiveChunk) {
        // Exact GMS 1.4 Class127::method_8 semantics:
        // Alignment padding BEFORE an aligned chunk (such as TXTR @ 128) is included
        // inside the previous chunk's size so Runner's chunk-walk lands directly on the next FourCC.
        if (alignment > 1) {
            m_buf.alignTo(alignment);
        }
        m_buf.patchChunkSizeHere(m_activeChunkSizeSite);
        m_hasActiveChunk = false;
    } else if (alignment > 1) {
        m_buf.alignTo(alignment);
    }

    m_buf.writeFourCC(fourCC);
    m_activeChunkSizeSite = m_buf.reserveU32();
    m_hasActiveChunk = true;
}

void IffWriter::endCurrentChunk() {
    if (m_hasActiveChunk) {
        m_buf.patchChunkSizeHere(m_activeChunkSizeSite);
        m_hasActiveChunk = false;
    }
}

uint32_t IffWriter::internString(std::string_view utf8) {
    std::string key(utf8);
    auto it = m_stringToId.find(key);
    if (it != m_stringToId.end()) {
        return it->second;
    }
    const uint32_t id = static_cast<uint32_t>(m_strings.size());
    m_stringToId.emplace(key, id);
    m_strings.push_back(std::move(key));
    m_stringPatchSites.emplace_back();
    return id;
}

uint32_t IffWriter::internString(const QString& str) {
    const QByteArray utf8 = str.toUtf8();
    return internString(std::string_view(utf8.constData(), static_cast<size_t>(utf8.size())));
}

void IffWriter::writeStringRef(std::string_view utf8) {
    const uint32_t id = internString(utf8);
    const uint32_t site = m_buf.reserveU32();
    m_stringPatchSites[id].push_back(site);
}

void IffWriter::writeStringRef(const QString& str) {
    const uint32_t id = internString(str);
    const uint32_t site = m_buf.reserveU32();
    m_stringPatchSites[id].push_back(site);
}

void IffWriter::writeNullableStringRef(const QString& str, bool nullWhenEmpty) {
    if (nullWhenEmpty && str.isEmpty()) {
        m_buf.writeU32(0);
    } else {
        writeStringRef(str);
    }
}

uint32_t IffWriter::createPatchTarget() {
    const uint32_t id = static_cast<uint32_t>(m_objectPatchSites.size());
    m_objectPatchSites.emplace_back();
    return id;
}

void IffWriter::writePatchRef(uint32_t targetHandle) {
    const uint32_t site = m_buf.reserveU32();
    if (targetHandle < m_objectPatchSites.size()) {
        m_objectPatchSites[targetHandle].push_back(site);
    }
}

void IffWriter::resolvePatchTargetHere(uint32_t targetHandle) {
    if (targetHandle >= m_objectPatchSites.size()) {
        return;
    }
    const uint32_t here = m_buf.pos32();
    for (uint32_t site : m_objectPatchSites[targetHandle]) {
        m_buf.patchU32(site, here);
    }
}

std::vector<uint32_t> IffWriter::beginPointerList(uint32_t count) {
    m_buf.writeU32(count);
    std::vector<uint32_t> sites(count);
    for (uint32_t i = 0; i < count; ++i) {
        sites[i] = m_buf.reserveU32();
    }
    return sites;
}

void IffWriter::writeStrgChunk() {
    beginChunk("STRG");
    const uint32_t count = static_cast<uint32_t>(m_strings.size());
    const auto ptrSites = beginPointerList(count);

    for (uint32_t i = 0; i < count; ++i) {
        m_buf.patchOffsetHere(ptrSites[i]);
        const std::string& s = m_strings[i];
        m_buf.writeU32(static_cast<uint32_t>(s.size()));
        // Exact GMS 1.4 WADSaver::method_43 semantics:
        // STRG pointer list entries point to the 4-byte length prefix, while string references
        // embedded in other chunks point directly to the first UTF-8 byte AFTER the length!
        const uint32_t charStart = m_buf.pos32();
        for (uint32_t site : m_stringPatchSites[i]) {
            m_buf.patchU32(site, charStart);
        }
        if (!s.empty()) {
            m_buf.writeRaw(s.data(), s.size());
        }
        m_buf.writeU8(0); // Null terminator
    }
}

} // namespace gmide::compiler
