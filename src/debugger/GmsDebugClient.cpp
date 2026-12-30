#include "debugger/GmsDebugClient.h"

#include <QElapsedTimer>
#include <QFile>
#include <QMetaObject>
#include <QTimer>

#include <algorithm>
#include <cstring>
#include <memory>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
using SocketHandle = SOCKET;
static constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
#else
#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
using SocketHandle = int;
static constexpr SocketHandle kInvalidSocket = -1;
#endif

namespace gmide {

namespace {

// GMS 1.4 wire protocol constants (verified against GMDebug analysis)
constexpr uint32_t kPacketSig = 0xBE11C0DEu;       // 3188834526
constexpr int32_t  kFixedHeaderSize = 44;          // sizeof(Struct12)
constexpr uint32_t kLoginMagic1 = 0xCAFEBABEu;     // 3405691582
constexpr uint32_t kLoginMagic2 = 0xDEADB00Bu;     // 3735924747
constexpr int32_t  kLoginToken = 296824970;        // 0x11B1388A
constexpr uint32_t kLayoutVersion = 9;

constexpr uint32_t kTagCODE = 0x434F4445u; // 'CODE' (1129268293)
constexpr uint32_t kTagOBJ_ = 0x4F424A5Fu; // 'OBJ_' (1329744479)
constexpr uint32_t kTagSCRT = 0x53435254u; // 'SCRT' (1396920916)
constexpr uint32_t kTagFUNC = 0x46554E43u; // 'FUNC' (1179995715)
constexpr uint32_t kTagCCOD = 0x43434F44u; // 'CCOD' (1128484676)
constexpr uint32_t kTagTMLN = 0x544D4C4Eu; // 'TMLN' (1414351950)

// .yydebug IFF FourCC tags (little-endian uint32 matching Class36.cs)
constexpr uint32_t kIffSCPT = 0x54504353u; // 'SCPT' (1414546259)
constexpr uint32_t kIffDBGI = 0x49474244u; // 'DBGI' (1229406788)
constexpr uint32_t kIffLOCL = 0x4C434F4Cu; // 'LOCL' (1279479628)

// Command IDs (GMDebug Enum18)
enum GmsCmd : uint32_t {
    kCmdPing = 1,
    kCmdGetGameLayout = 2,
    kCmdPause = 3,
    kCmdContinue = 4,
    kCmdStep = 6,
    kCmdGetInstanceById = 7,
    kCmdGetInstanceByAddr = 8,
    kCmdSetBreakpoints = 9,
    kCmdEvalWatch = 10,
    kCmdGetState = 11,
    kCmdGetArray = 12,
    kCmdGetDs = 13,
    kCmdRestart = 14,
    kCmdGetSelectedInstance = 15,
    kCmdGetBuffer = 16,
    kCmdPokeDs = 17,
    kCmdGetTexture = 18,
    kCmdBatch = 19
};

// State update flags mask (GMDebug Class39.Enum6)
constexpr uint32_t kStateAllInstances = 0x01u;
constexpr uint32_t kStateRenderStates = 0x02u;
constexpr uint32_t kStateTextures = 0x04u;
constexpr uint32_t kStateGlobals = 0x08u;
constexpr uint32_t kStateLocals = 0x10u;
constexpr uint32_t kStateCurrentInstance = 0x20u;
constexpr uint32_t kStateCallStack = 0x40u;

#ifdef _WIN32
struct WinsockInit {
    WinsockInit() {
        WSADATA wsa{};
        WSAStartup(MAKEWORD(2, 2), &wsa);
    }
    ~WinsockInit() { WSACleanup(); }
};
void ensureSocketSubsystem() {
    static WinsockInit s_init;
    (void)s_init;
}
#else
void ensureSocketSubsystem() {}
#endif

void closeSocketHandle(SocketHandle& sock) {
    if (sock == kInvalidSocket) return;
#ifdef _WIN32
    ::shutdown(sock, SD_BOTH);
    ::closesocket(sock);
#else
    ::shutdown(sock, SHUT_RDWR);
    ::close(sock);
#endif
    sock = kInvalidSocket;
}

void setSocketTimeouts(SocketHandle sock, int recvMs, int sendMs) {
    if (sock == kInvalidSocket) return;
#ifdef _WIN32
    DWORD r = (recvMs > 0) ? static_cast<DWORD>(recvMs) : 0;
    DWORD s = (sendMs > 0) ? static_cast<DWORD>(sendMs) : 0;
    ::setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&r), sizeof(r));
    ::setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&s), sizeof(s));
#else
    timeval rv{recvMs / 1000, (recvMs % 1000) * 1000};
    timeval sv{sendMs / 1000, (sendMs % 1000) * 1000};
    ::setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &rv, sizeof(rv));
    ::setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &sv, sizeof(sv));
#ifdef SO_NOSIGPIPE
    int nosig = 1;
    ::setsockopt(sock, SOL_SOCKET, SO_NOSIGPIPE, &nosig, sizeof(nosig));
#endif
#endif
}

bool sendAll(SocketHandle sock, const uint8_t* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
#ifdef _WIN32
        const int n = ::send(sock, reinterpret_cast<const char*>(data + sent),
                             static_cast<int>(len - sent), 0);
#elif defined(MSG_NOSIGNAL)
        const ssize_t n = ::send(sock, data + sent, len - sent, MSG_NOSIGNAL);
#else
        const ssize_t n = ::send(sock, data + sent, len - sent, 0);
#endif
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

bool recvExact(SocketHandle sock, uint8_t* dst, size_t len) {
    size_t got = 0;
    while (got < len) {
#ifdef _WIN32
        const int n = ::recv(sock, reinterpret_cast<char*>(dst + got),
                             static_cast<int>(len - got), 0);
#else
        const ssize_t n = ::recv(sock, dst + got, len - got, 0);
#endif
        if (n <= 0) return false;
        got += static_cast<size_t>(n);
    }
    return true;
}

// Bounds-checked little-endian binary reader matching GMDebug Class78
class BinReader {
public:
    BinReader(const uint8_t* data, size_t size) : m_data(data), m_size(size) {}

    size_t pos() const { return m_pos; }
    size_t remaining() const { return (m_pos <= m_size) ? (m_size - m_pos) : 0; }
    bool ok() const { return !m_error; }

    uint8_t readU8() {
        if (remaining() < 1) { m_error = true; return 0; }
        return m_data[m_pos++];
    }

    uint16_t readU16() {
        if (remaining() < 2) { m_error = true; return 0; }
        const uint16_t v = static_cast<uint16_t>(m_data[m_pos]) |
                           (static_cast<uint16_t>(m_data[m_pos + 1]) << 8);
        m_pos += 2;
        return v;
    }

    uint32_t readU32() {
        if (remaining() < 4) { m_error = true; return 0; }
        uint32_t v = 0;
        std::memcpy(&v, m_data + m_pos, 4);
        m_pos += 4;
        return v;
    }

    int32_t readI32() { return static_cast<int32_t>(readU32()); }

    bool readBool32() { return readU32() != 0; }

    uint64_t readU64() {
        if (remaining() < 8) { m_error = true; return 0; }
        uint64_t v = 0;
        std::memcpy(&v, m_data + m_pos, 8);
        m_pos += 8;
        return v;
    }

    float readF32() {
        const uint32_t bits = readU32();
        float v = 0.0f;
        std::memcpy(&v, &bits, 4);
        return v;
    }

    double readF64() {
        const uint64_t bits = readU64();
        double v = 0.0;
        std::memcpy(&v, &bits, 8);
        return v;
    }

    // Class78::method_17 (length includes trailing NUL, Latin-1/UTF-8 safe)
    QString readStrLatin1() {
        const uint32_t len = readU32();
        if (m_error || len == 0) return {};
        if (remaining() < len) { m_error = true; return {}; }
        const char* p = reinterpret_cast<const char*>(m_data + m_pos);
        m_pos += len;
        const size_t strLen = (len > 0 && p[len - 1] == '\0') ? (len - 1) : len;
        return QString::fromUtf8(p, static_cast<qsizetype>(strLen));
    }

    // Class78::method_18 (UTF-8 string with trailing NUL)
    QString readStrUtf8() {
        return readStrLatin1();
    }

    // Class78::method_19 (4-byte padded binary blob)
    QByteArray readPaddedBlob() {
        const uint32_t len = readU32();
        if (m_error) return {};
        const uint32_t padded = (len + 3u) & ~3u;
        if (remaining() < padded) { m_error = true; return {}; }
        QByteArray out(reinterpret_cast<const char*>(m_data + m_pos), static_cast<qsizetype>(len));
        m_pos += padded;
        return out;
    }

private:
    const uint8_t* m_data = nullptr;
    size_t m_size = 0;
    size_t m_pos = 0;
    bool m_error = false;
};

class BinWriter {
public:
    BinWriter() { m_buf.reserve(256); }

    void writeU32(uint32_t v) {
        const size_t off = m_buf.size();
        m_buf.resize(off + 4);
        std::memcpy(m_buf.data() + off, &v, 4);
    }

    void writeI32(int32_t v) { writeU32(static_cast<uint32_t>(v)); }

    void writeU64(uint64_t v) {
        const size_t off = m_buf.size();
        m_buf.resize(off + 8);
        std::memcpy(m_buf.data() + off, &v, 8);
    }

    void writeF64(double v) {
        uint64_t bits = 0;
        std::memcpy(&bits, &v, 8);
        writeU64(bits);
    }

    void writeStr(const QString& s) {
        const QByteArray bytes = s.toUtf8();
        writeU32(static_cast<uint32_t>(bytes.size() + 1));
        const size_t off = m_buf.size();
        m_buf.resize(off + static_cast<size_t>(bytes.size()) + 1);
        if (!bytes.isEmpty()) {
            std::memcpy(m_buf.data() + off, bytes.constData(), static_cast<size_t>(bytes.size()));
        }
        m_buf[off + static_cast<size_t>(bytes.size())] = 0;
    }

    void patchU32(size_t offset, uint32_t v) {
        if (offset + 4 <= m_buf.size()) {
            std::memcpy(m_buf.data() + offset, &v, 4);
        }
    }

    size_t size() const { return m_buf.size(); }
    const uint8_t* data() const { return m_buf.data(); }

private:
    std::vector<uint8_t> m_buf;
};

// Render state formatting (1:1 port of GMDebug Class13)
QString formatRenderStateValue(uint32_t idx, uint32_t val, QString& outName) {
    static const char* kBool[] = {"false", "true"};
    static const char* kCmp[] = {"<invalid>", "CmpNever", "CmpLess", "CmpEqual", "CmpLessEqual",
                                 "CmpGreater", "CmpNotEqual", "CmpGreaterEqual", "CmpAlways"};
    static const char* kCull[] = {"None", "Clockwise", "CounterClockwise"};
    static const char* kFill[] = {"<invalid>", "Point", "Wireframe", "Solid"};
    static const char* kShade[] = {"<invalid>", "Flat", "Gouraud"};
    static const char* kBlend[] = {"<invalid>", "Zero", "One", "SrcColour", "InvSrcColour",
                                   "SrcAlpha", "InvSrcAlpha", "DestAlpha", "InvDestAlpha",
                                   "DestColour", "InvDestColour", "SrcAlphaSat", "BothSrcAlpha",
                                   "BothInvSrcAlpha", "BlendFactor", "InvBlendFactor",
                                   "SrcColour2", "InvSrcColour2"};
    static const char* kStencil[] = {"<invalid>", "Keep", "Zero", "Replace", "Incrsat",
                                     "Decrsat", "Invert", "Incr", "Decr"};

    auto pick = [&](const char* const* tbl, size_t n) -> QString {
        return (val < n) ? QString::fromLatin1(tbl[val]) : QString::number(val);
    };
    auto fmtHex = [&]() { return QStringLiteral("0x%1").arg(val, 8, 16, QLatin1Char('0')); };
    auto fmtFloat = [&]() {
        float f = 0.0f;
        std::memcpy(&f, &val, 4);
        return QString::number(f, 'g', 6);
    };

    outName.clear();
    switch (idx) {
    case 0: outName = QStringLiteral("ZEnable"); return pick(kBool, 2);
    case 1: outName = QStringLiteral("FillMode"); return pick(kFill, 4);
    case 2: outName = QStringLiteral("ShadeMode"); return pick(kShade, 3);
    case 3: outName = QStringLiteral("ZWriteEnable"); return pick(kBool, 2);
    case 4: outName = QStringLiteral("AlphaTestEnable"); return pick(kBool, 2);
    case 5: outName = QStringLiteral("SrcBlend"); return pick(kBlend, 18);
    case 6: outName = QStringLiteral("DestBlend"); return pick(kBlend, 18);
    case 7: outName = QStringLiteral("CullMode"); return pick(kCull, 3);
    case 8: outName = QStringLiteral("ZFunc"); return pick(kCmp, 9);
    case 9: outName = QStringLiteral("AlphaRef"); return QString::number(val);
    case 10: outName = QStringLiteral("AlphaFunc"); return pick(kCmp, 9);
    case 11: outName = QStringLiteral("AlphaBlendEnable"); return pick(kBool, 2);
    case 12: outName = QStringLiteral("FogEnable"); return pick(kBool, 2);
    case 14: outName = QStringLiteral("FogColour"); return fmtHex();
    case 16: outName = QStringLiteral("FogStart"); return fmtFloat();
    case 17: outName = QStringLiteral("FogEnd"); return fmtFloat();
    case 20: outName = QStringLiteral("Lighting"); return pick(kBool, 2);
    case 21: outName = QStringLiteral("Ambient"); return fmtHex();
    case 23: outName = QStringLiteral("ColourWriteEnable"); return fmtHex();
    case 24: outName = QStringLiteral("StencilEnable"); return pick(kBool, 2);
    case 25: outName = QStringLiteral("StencilFail"); return pick(kStencil, 9);
    case 26: outName = QStringLiteral("StencilZFail"); return pick(kStencil, 9);
    case 27: outName = QStringLiteral("StencilPass"); return pick(kStencil, 9);
    case 28: outName = QStringLiteral("StencilFunc"); return pick(kCmp, 9);
    case 29: outName = QStringLiteral("StencilRef"); return QString::number(val);
    case 30: outName = QStringLiteral("StencilMask"); return fmtHex();
    case 31: outName = QStringLiteral("StencilWriteMask"); return fmtHex();
    case 32: outName = QStringLiteral("SeparateAlphaBlendEnable"); return pick(kBool, 2);
    case 33: outName = QStringLiteral("SrcBlendAlpha"); return pick(kBlend, 18);
    case 34: outName = QStringLiteral("DestBlendAlpha"); return pick(kBlend, 18);
    case 35: outName = QStringLiteral("draw_set_colour"); return fmtHex();
    case 36: outName = QStringLiteral("draw_set_alpha"); return fmtFloat();
    case 37: outName = QStringLiteral("3D mode"); return pick(kBool, 2);
    default: return {};
    }
}

// Engine profiler node names (1:1 port of GMDebug Class11)
QString engineProfilerName(uint32_t id) {
    static const char* kEngineNames[27] = {
        "HandleCollision", "Collision_Instance", "Compute_BoundingBox", "PreciseCollision",
        "HandleStep", "HandleInstanceMovement", "PhysicsWorldUpdate", "UpdateActiveLists",
        "HandleAlarm", "HandleMouse", "HandleOther", "ParticleSystem_UpdateAll",
        "DrawRoom", "DrawTheRoom", "GraphicsFlush", "SpriteDraw", "SpriteDrawSimple",
        "SoundTick", "ProcessMessages", "Mainloop_Process", "RoomSpeedSync", "DoAStep",
        "RoundTrip", "ProfileCode", "TickDebugger", "Start_Frame", "Finish_Frame"
    };
    if (id < 27) return QString::fromLatin1(kEngineNames[id]);
    return QStringLiteral("Engine#%1").arg(id);
}

QString readNullTerminatedUtf8(const uint8_t* base, size_t totalSize, uint32_t offset) {
    if (offset >= totalSize) return {};
    const uint8_t* p = base + offset;
    size_t maxLen = totalSize - offset;
    size_t len = 0;
    while (len < maxLen && p[len] != 0) ++len;
    return QString::fromUtf8(reinterpret_cast<const char*>(p), static_cast<qsizetype>(len));
}

// Parse GMS 1.4 .yydebug IFF file (1:1 port of GMDebug Class36.cs)
bool parseYydebugFile(const QString& path, GmsDebugLayout& layout) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray bytes = f.readAll();
    if (bytes.size() < 8) return false;

    const auto* base = reinterpret_cast<const uint8_t*>(bytes.constData());
    const size_t totalSize = static_cast<size_t>(bytes.size());

    auto u32At = [&](size_t off) -> uint32_t {
        if (off + 4 > totalSize) return 0;
        uint32_t v = 0;
        std::memcpy(&v, base + off, 4);
        return v;
    };

    if (std::memcmp(base, "FORM", 4) != 0) return false;
    const uint32_t formSize = u32At(4);
    if (formSize + 8 > totalSize) return false;

    std::vector<uint32_t> scptPtrs;
    std::vector<uint32_t> dbgiPtrs;
    std::vector<uint32_t> loclPtrs;

    auto readPtrList = [&](uint32_t chunkOff, std::vector<uint32_t>& out) {
        const uint32_t count = u32At(chunkOff);
        out.clear();
        out.reserve(count);
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t p = u32At(chunkOff + 4 + i * 4);
            if (p != 0 && p < totalSize) out.push_back(p);
        }
    };

    uint32_t cursor = 8;
    while (cursor + 8 <= formSize + 8) {
        const uint32_t tag = u32At(cursor);
        const uint32_t len = u32At(cursor + 4);
        cursor += 8;
        if (len > 0 && cursor + len <= totalSize) {
            if (tag == kIffSCPT) {
                readPtrList(cursor, scptPtrs);
            } else if (tag == kIffDBGI) {
                readPtrList(cursor, dbgiPtrs);
            } else if (tag == kIffLOCL) {
                readPtrList(cursor, loclPtrs);
            }
        }
        cursor += len;
    }

    // 1. SCPT -> script source texts
    layout.scripts.clear();
    layout.scripts.resize(static_cast<qsizetype>(scptPtrs.size()));
    for (size_t i = 0; i < scptPtrs.size(); ++i) {
        const uint32_t strOff = u32At(scptPtrs[i]);
        auto& sc = layout.scripts[static_cast<qsizetype>(i)];
        sc.index = static_cast<int>(i);
        sc.sourceText = readNullTerminatedUtf8(base, totalSize, strOff);
    }

    // 2. DBGI -> (vmAddress, scriptCharOffset) mapped to start-of-line offset (exact Class36::method_4/5/6)
    auto rewindToLineStart = [](const QString& text, int idx) -> int {
        if (idx < 0) return 0;
        int n = qMin(idx, text.size() - 1);
        while (n >= 0) {
            const QChar c = text[n];
            if (c == QLatin1Char('\n') || c == QLatin1Char('\r')) {
                return n + 1;
            }
            --n;
        }
        return 0;
    };

    for (size_t i = 0; i < dbgiPtrs.size() && i < scptPtrs.size(); ++i) {
        const uint32_t entryOff = dbgiPtrs[i];
        const int pairCount = static_cast<int>(u32At(entryOff)) / 2;
        auto& sc = layout.scripts[static_cast<qsizetype>(i)];
        sc.vmMap.clear();
        sc.vmMap.reserve(qMax(0, pairCount));
        uint32_t p = entryOff + 4;
        for (int k = 0; k < pairCount; ++k) {
            if (p + 8 > totalSize) break;
            const uint32_t vmAddr = u32At(p);
            const int32_t rawCharOff = static_cast<int32_t>(u32At(p + 4));
            p += 8;
            int charOff = (rawCharOff < 0) ? (sc.sourceText.size() - 1) : rawCharOff;
            charOff = rewindToLineStart(sc.sourceText, charOff);
            sc.vmMap.push_back(GmsDebugMapEntry{vmAddr, charOff});
        }
    }

    // 3. LOCL -> local variable name list per code entry
    layout.yydebugLocals.clear();
    for (uint32_t entryOff : loclPtrs) {
        if (entryOff + 8 > totalSize) continue;
        const uint32_t varCount = u32At(entryOff);
        const uint32_t codeNameOff = u32At(entryOff + 4);
        const QString codeName = readNullTerminatedUtf8(base, totalSize, codeNameOff);
        QStringList locals;
        locals.reserve(static_cast<qsizetype>(varCount));
        uint32_t p = entryOff + 8;
        for (uint32_t j = 0; j < varCount; ++j) {
            if (p + 8 > totalSize) break;
            // First u32 is slot/index, second u32 is string offset
            const uint32_t varNameOff = u32At(p + 4);
            locals.push_back(readNullTerminatedUtf8(base, totalSize, varNameOff));
            p += 8;
        }
        layout.yydebugLocals[codeName] = std::move(locals);
    }

    // 4. Split lines and assign line.vmAddress / line.vmMinAddress (exact Class36::method_10 + method_12)
    for (auto& sc : layout.scripts) {
        sc.lines.clear();
        const QString& text = sc.sourceText;
        const int length = text.size();
        int lineStart = 0;
        int i = 0;
        while (i < length) {
            const QChar ch = text[i];
            if (ch == QLatin1Char('\n') || ch == QLatin1Char('\r')) {
                const int lineEnd = i++;
                if (i < length && ((ch == QLatin1Char('\r') && text[i] == QLatin1Char('\n')) ||
                                   (ch == QLatin1Char('\n') && text[i] == QLatin1Char('\r')))) {
                    ++i;
                }
                sc.lines.push_back(GmsDebugLine{text.mid(lineStart, lineEnd - lineStart), lineStart, UINT32_MAX, UINT32_MAX});
                lineStart = i;
            } else {
                ++i;
            }
        }
        if (lineStart < length) {
            sc.lines.push_back(GmsDebugLine{text.mid(lineStart), lineStart, UINT32_MAX, UINT32_MAX});
        } else if (sc.lines.isEmpty()) {
            sc.lines.push_back(GmsDebugLine{QString(), 0, UINT32_MAX, UINT32_MAX});
        }

        for (auto& line : sc.lines) {
            uint32_t vmAddr = UINT32_MAX;
            uint32_t vmMin = UINT32_MAX;
            for (const auto& entry : sc.vmMap) {
                const int sIdx = (entry.scriptCharOffset < 0) ? 0 : entry.scriptCharOffset;
                if (sIdx >= line.charOffset) {
                    if (vmMin == UINT32_MAX) vmMin = entry.vmAddress;
                    if (sIdx <= line.charOffset + line.text.size()) {
                        vmAddr = entry.vmAddress;
                    }
                }
            }
            line.vmAddress = vmAddr;
            line.vmMinAddress = vmMin;
        }
    }

    return true;
}

} // namespace

// Exact 1:1 port of GMDebug Class79::smethod_0 & smethod_1
QString formatGmsDebugEventName(int eventType, int subEvent, const GmsDebugLayout* layout) {
    auto keyName = [](int k) -> QString {
        switch (k) {
        case 0: return QStringLiteral("NOKEY");
        case 1: return QStringLiteral("ANYKEY");
        case 8: return QStringLiteral("BACKSPACE");
        case 9: return QStringLiteral("TAB");
        case 13: return QStringLiteral("ENTER");
        case 16: return QStringLiteral("SHIFT");
        case 17: return QStringLiteral("CTRL");
        case 18: return QStringLiteral("ALT");
        case 19: return QStringLiteral("PAUSE");
        case 27: return QStringLiteral("ESCAPE");
        case 32: return QStringLiteral("SPACE");
        case 33: return QStringLiteral("PAGEUP");
        case 34: return QStringLiteral("PAGEDOWN");
        case 35: return QStringLiteral("END");
        case 36: return QStringLiteral("HOME");
        case 37: return QStringLiteral("LEFT");
        case 38: return QStringLiteral("UP");
        case 39: return QStringLiteral("RIGHT");
        case 40: return QStringLiteral("DOWN");
        case 45: return QStringLiteral("INSERT");
        case 46: return QStringLiteral("DELETE");
        case 186: return QStringLiteral("SEMICOLON");
        case 187: return QStringLiteral("PLUS");
        case 188: return QStringLiteral("COMMA");
        case 189: return QStringLiteral("MINUS");
        case 190: return QStringLiteral("FULLSTOP");
        case 191: return QStringLiteral("FWSLASH");
        case 192: return QStringLiteral("AT");
        case 219: return QStringLiteral("RIGHTSQBR");
        case 220: return QStringLiteral("BKSLASH");
        case 221: return QStringLiteral("LEFTSQBR");
        case 222: return QStringLiteral("HASH");
        case 223: return QStringLiteral("TILD");
        default: break;
        }
        if (k >= 48 && k <= 57) return QString(QLatin1Char(static_cast<char>(k)));
        if (k >= 65 && k <= 90) return QString(QLatin1Char(static_cast<char>(k)));
        if (k >= 96 && k <= 105) return QStringLiteral("NUM_%1").arg(k - 96);
        if (k >= 112 && k <= 123) return QStringLiteral("F%1").arg(k - 111);
        return QString::number(k);
    };

    switch (eventType) {
    case 0: return QStringLiteral("Create");
    case 1: return QStringLiteral("Destroy");
    case 2: return QStringLiteral("Alarm %1").arg(subEvent);
    case 3:
        if (subEvent == 0) return QStringLiteral("Step");
        if (subEvent == 1) return QStringLiteral("Step Begin");
        if (subEvent == 2) return QStringLiteral("Step End");
        return QStringLiteral("Step %1").arg(subEvent);
    case 4: {
        if (layout) {
            const QString obj = layout->objectNameForId(subEvent);
            if (!obj.isEmpty()) return QStringLiteral("Collision %1").arg(obj);
        }
        return QStringLiteral("Collision %1").arg(subEvent);
    }
    case 5: return QStringLiteral("Key (%1)").arg(keyName(subEvent));
    case 6:
        switch (subEvent) {
        case 0: return QStringLiteral("Left Button Down");
        case 1: return QStringLiteral("Right Button Down");
        case 2: return QStringLiteral("Middle Button Down");
        case 3: return QStringLiteral("No Button Pressed");
        case 4: return QStringLiteral("Left Button Pressed");
        case 5: return QStringLiteral("Right Button Pressed");
        case 6: return QStringLiteral("Middle Button Pressed");
        case 7: return QStringLiteral("Left Button Released");
        case 8: return QStringLiteral("Right Button Released");
        case 9: return QStringLiteral("Middle Button Released");
        case 10: return QStringLiteral("Mouse Enter");
        case 11: return QStringLiteral("Mouse Leave");
        case 50: return QStringLiteral("Global Left Button Down");
        case 51: return QStringLiteral("Global Right Button Down");
        case 52: return QStringLiteral("Global Middle Button Down");
        case 53: return QStringLiteral("Global Left Button Pressed");
        case 54: return QStringLiteral("Global Right Button Pressed");
        case 55: return QStringLiteral("Global Middle Button Pressed");
        case 56: return QStringLiteral("Global Left Button Released");
        case 57: return QStringLiteral("Global Right Button Released");
        case 58: return QStringLiteral("Global Middle Button Released");
        case 60: return QStringLiteral("Mouse Wheel Up");
        case 61: return QStringLiteral("Mouse Wheel Down");
        default: return QStringLiteral("Mouse %1").arg(subEvent);
        }
    case 7:
        switch (subEvent) {
        case 0: return QStringLiteral("Outside");
        case 1: return QStringLiteral("Boundary");
        case 2: return QStringLiteral("Game Start");
        case 3: return QStringLiteral("Game End");
        case 4: return QStringLiteral("Room Start");
        case 5: return QStringLiteral("Room End");
        case 6: return QStringLiteral("No Lives");
        case 7: return QStringLiteral("Animation End");
        case 8: return QStringLiteral("End Of Path");
        case 9: return QStringLiteral("No Health");
        case 30: return QStringLiteral("Close Button");
        case 60: return QStringLiteral("Async Image Loaded");
        case 61: return QStringLiteral("Async Sound Loaded");
        case 62: return QStringLiteral("Async HTTP");
        case 63: return QStringLiteral("Async Dialog");
        case 68: return QStringLiteral("Async Networking");
        case 72: return QStringLiteral("Async Save / Load");
        case 75: return QStringLiteral("Async System");
        default:
            if (subEvent >= 10 && subEvent <= 25) return QStringLiteral("User Event %1").arg(subEvent - 10);
            if (subEvent >= 40 && subEvent <= 47) return QStringLiteral("Outside View %1").arg(subEvent - 40);
            if (subEvent >= 50 && subEvent <= 57) return QStringLiteral("Boundary View %1").arg(subEvent - 50);
            return QStringLiteral("Other %1").arg(subEvent);
        }
    case 8:
        switch (subEvent) {
        case 0: return QStringLiteral("Draw");
        case 64: return QStringLiteral("Draw GUI");
        case 65: return QStringLiteral("Draw Resize");
        case 72: return QStringLiteral("Draw Begin");
        case 73: return QStringLiteral("Draw End");
        case 74: return QStringLiteral("Draw GUI Begin");
        case 75: return QStringLiteral("Draw GUI End");
        case 76: return QStringLiteral("PreDraw");
        case 77: return QStringLiteral("PostDraw");
        default: return QStringLiteral("Draw %1").arg(subEvent);
        }
    case 9: return QStringLiteral("Key Pressed (%1)").arg(keyName(subEvent));
    case 10: return QStringLiteral("Key Released (%1)").arg(keyName(subEvent));
    case 11: return QStringLiteral("Trigger");
    case 12: return QStringLiteral("Clean Up");
    default: return QStringLiteral("Event %1:%2").arg(eventType).arg(subEvent);
    }
}

// ============================================================================
// Worker object running on dedicated QThread
// ============================================================================
class GmsDebugWorker : public QObject {
    Q_OBJECT
public:
    explicit GmsDebugWorker(std::atomic<GmsDebugState>& stateAtom,
                            std::shared_ptr<std::atomic<bool>> abortFlag)
        : m_stateAtom(stateAtom), m_abortConnect(std::move(abortFlag)) {
        ensureSocketSubsystem();
        m_pollTimer = new QTimer(this);
        m_pollTimer->setInterval(50);
        connect(m_pollTimer, &QTimer::timeout, this, &GmsDebugWorker::onPollTick);
    }

    ~GmsDebugWorker() override {
        closeConnection(false);
    }

public slots:
    void doConnect(const QString& host,
                   int port,
                   const QString& yydebugPath,
                   const QVector<QPair<QString, int>>& initialBreakpoints) {
        closeConnection(false);
        m_layout = GmsDebugLayout{};
        m_pingId = 0;
        m_steppingFastPoll = false;
        resetProfilerAccum();

        setState(GmsDebugState::Connecting, tr("Connecting to %1:%2...").arg(host).arg(port));

        if (!yydebugPath.isEmpty()) {
            parseYydebugFile(yydebugPath, m_layout);
        }

        // Resolve target IPv4 address
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(static_cast<uint16_t>(port));
        const QByteArray hostUtf8 = host.toUtf8();
        if (::inet_pton(AF_INET, hostUtf8.constData(), &addr.sin_addr) != 1) {
            addrinfo hints{};
            hints.ai_family = AF_INET;
            hints.ai_socktype = SOCK_STREAM;
            addrinfo* res = nullptr;
            if (::getaddrinfo(hostUtf8.constData(), nullptr, &hints, &res) == 0 && res) {
                addr.sin_addr = reinterpret_cast<sockaddr_in*>(res->ai_addr)->sin_addr;
                ::freeaddrinfo(res);
            } else {
                setState(GmsDebugState::Disconnected, tr("Target connection lost"));
                emit connectionError(tr("Failed to resolve host: %1").arg(host));
                return;
            }
        }

        // Retry TCP connect while Runner initializes (up to 15s)
        QElapsedTimer deadline;
        deadline.start();
        SocketHandle sock = kInvalidSocket;
        while (!m_abortConnect->load(std::memory_order_relaxed) && deadline.elapsed() < 15000) {
            sock = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if (sock == kInvalidSocket) break;
            int one = 1;
            ::setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));
            setSocketTimeouts(sock, 3000, 2000);
            if (::connect(sock, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0) {
                break;
            }
            closeSocketHandle(sock);
            QThread::msleep(150);
        }

        if (sock == kInvalidSocket) {
            setState(GmsDebugState::Disconnected, tr("Target connection lost"));
            if (!m_abortConnect->load(std::memory_order_relaxed)) {
                emit connectionError(tr("Could not connect to Runner debugger on %1:%2.").arg(host).arg(port));
            }
            return;
        }
        m_sock = sock;
        setSocketTimeouts(m_sock, 5000, 2000);

        // 1. Read banner "GM:Studio-Connect\0"
        char bannerBuf[256]{};
#ifdef _WIN32
        const int bannerLen = ::recv(m_sock, bannerBuf, sizeof(bannerBuf) - 1, 0);
#else
        const ssize_t bannerLen = ::recv(m_sock, bannerBuf, sizeof(bannerBuf) - 1, 0);
#endif
        if (bannerLen <= 0 || std::strncmp(bannerBuf, "GM:Studio-Connect", 17) != 0) {
            closeConnection(false);
            setState(GmsDebugState::Disconnected, tr("Target connection lost"));
            emit connectionError(tr("Invalid handshake banner from Runner."));
            return;
        }

        // 2. Send 16-byte login packet (Struct10)
        BinWriter login;
        login.writeU32(kLoginMagic1);
        login.writeU32(kLoginMagic2);
        login.writeI32(16);
        login.writeI32(kLoginToken);
        if (!sendAll(m_sock, login.data(), login.size())) {
            closeConnection(false);
            setState(GmsDebugState::Disconnected, tr("Target connection lost"));
            emit connectionError(tr("Failed sending debugger handshake."));
            return;
        }

        // 3. Receive handshake ack
        char ackBuf[256]{};
#ifdef _WIN32
        const int ackLen = ::recv(m_sock, ackBuf, sizeof(ackBuf), 0);
#else
        const ssize_t ackLen = ::recv(m_sock, ackBuf, sizeof(ackBuf), 0);
#endif
        if (ackLen <= 0) {
            closeConnection(false);
            setState(GmsDebugState::Disconnected, tr("Target connection lost"));
            emit connectionError(tr("Runner closed connection during handshake."));
            return;
        }

        // 4. Request Game Layout (cmd 2)
        if (!sendFixedCommand(kCmdGetGameLayout)) {
            handleConnectionLost();
            return;
        }
        std::vector<uint8_t> layoutPayload;
        QString layoutErr;
        if (!recvFramedPacket(layoutPayload, 10000)) {
            closeConnection(false);
            setState(GmsDebugState::Disconnected, tr("Target connection lost"));
            emit connectionError(tr("Failed to receive Game Layout packet from Runner."));
            return;
        }
        if (!parseGameLayout(layoutPayload, &layoutErr)) {
            closeConnection(false);
            setState(GmsDebugState::Disconnected, tr("Target connection lost"));
            emit connectionError(tr("Failed to parse Game Layout from Runner: %1").arg(layoutErr));
            return;
        }

        emit layoutReady(m_layout);

        // 5. Install initial breakpoints before resuming Runner (so Create-event breakpoints fire on frame 0)
        if (!initialBreakpoints.isEmpty()) {
            QHash<QString, int> nameToIdx;
            for (int i = 0; i < m_layout.scripts.size(); ++i) {
                if (!m_layout.scripts[i].name.isEmpty()) {
                    nameToIdx.insert(m_layout.scripts[i].name, i);
                }
                if (!m_layout.scripts[i].displayName.isEmpty()) {
                    nameToIdx.insert(m_layout.scripts[i].displayName, i);
                }
            }
            QVector<QPair<uint64_t, bool>> bps;
            for (const auto& pair : initialBreakpoints) {
                const int scIdx = nameToIdx.value(pair.first, -1);
                const int line0 = pair.second;
                if (scIdx >= 0 && scIdx < m_layout.scripts.size()) {
                    const auto& sc = m_layout.scripts[scIdx];
                    const uint32_t vmOff = sc.vmAddressForLine(line0);
                    if (vmOff != UINT32_MAX && sc.baseAddress != 0) {
                        bps.push_back({sc.baseAddress + vmOff, true});
                    }
                }
            }
            if (!bps.isEmpty()) {
                sendBreakpointsInternal(bps);
            }
        }

        // 6. Resume Runner (cmd 4) so execution begins
        if (!sendFixedCommand(kCmdContinue)) {
            handleConnectionLost();
            return;
        }

        setState(GmsDebugState::Running, tr("Target Running"));
        m_lastPingTimer.start();
        m_pollTimer->start();
    }

    void doDisconnect() {
        closeConnection(true);
        setState(GmsDebugState::Disconnected, tr("Disconnected"));
    }

    void doPause() {
        if (m_sock == kInvalidSocket) return;
        if (!sendFixedCommand(kCmdPause)) {
            handleConnectionLost();
            return;
        }
        m_steppingFastPoll = false;
        setState(GmsDebugState::Paused, tr("Target Stopped"));
        fetchPausedState();
    }

    void doResume() {
        if (m_sock == kInvalidSocket) return;
        if (!sendFixedCommand(kCmdContinue)) {
            handleConnectionLost();
            return;
        }
        m_steppingFastPoll = false;
        setState(GmsDebugState::Running, tr("Target Running"));
        m_lastPingTimer.restart();
    }

    void doRestart() {
        if (m_sock == kInvalidSocket) return;
        if (!sendFixedCommand(kCmdRestart)) {
            handleConnectionLost();
            return;
        }
        resetProfilerAccum();
        if (m_stateAtom.load(std::memory_order_relaxed) == GmsDebugState::Paused) {
            // Restart from paused leaves Runner running
            setState(GmsDebugState::Running, tr("Target Running"));
        }
        m_lastPingTimer.restart();
    }

    void doStep(GmsStepMode mode) {
        if (m_sock == kInvalidSocket) return;
        if (m_stateAtom.load(std::memory_order_relaxed) != GmsDebugState::Paused) return;
        if (!sendFixedCommand(kCmdStep, static_cast<uint32_t>(mode))) {
            handleConnectionLost();
            return;
        }
        m_steppingFastPoll = true;
        setState(GmsDebugState::Running, tr("Target Running"));
        m_lastPingTimer.restart();
    }

    void doSendBreakpoints(const QVector<QPair<uint64_t, bool>>& updates) {
        if (m_sock == kInvalidSocket || updates.isEmpty()) return;
        if (!sendBreakpointsInternal(updates)) {
            handleConnectionLost();
        }
    }

    void doSetRealtimeUpdate(bool enabled) {
        m_realtimeUpdate = enabled;
    }

    void doSetProfiler(bool recording, bool maxSpeed) {
        if (recording && !m_profilerRecording) {
            resetProfilerAccum();
        }
        m_profilerRecording = recording;
        m_profilerMaxSpeed = maxSpeed;
    }

    void doClearProfiler() {
        resetProfilerAccum();
        emit profilerUpdated(buildProfilerSnapshot());
    }

    void doRequestInstanceById(uint32_t instanceId) {
        if (m_sock == kInvalidSocket) return;
        BinWriter w;
        beginPacket(w, kCmdGetInstanceById);
        w.writeU32(1);
        w.writeU32(instanceId);
        finishPacket(w);
        std::vector<uint8_t> resp;
        if (!sendAndRecv(w, resp)) {
            handleConnectionLost();
            return;
        }
        BinReader r(resp.data(), resp.size());
        dispatchResponse(r);
    }

    void doRequestInstanceByAddr(uint64_t ptr) {
        if (m_sock == kInvalidSocket) return;
        BinWriter w;
        beginPacket(w, kCmdGetInstanceByAddr);
        w.writeU32(1);
        w.writeU64(ptr);
        finishPacket(w);
        std::vector<uint8_t> resp;
        if (!sendAndRecv(w, resp)) {
            handleConnectionLost();
            return;
        }
        BinReader r(resp.data(), resp.size());
        dispatchResponse(r);
    }

    void doRequestArray(uint64_t arrayPtr, int startRow) {
        if (m_sock == kInvalidSocket) return;
        BinWriter w;
        beginPacket(w, kCmdGetArray);
        w.writeU32(1);
        w.writeU64(arrayPtr);
        w.writeI32(startRow);
        finishPacket(w);
        std::vector<uint8_t> resp;
        if (!sendAndRecv(w, resp)) {
            handleConnectionLost();
            return;
        }
        BinReader r(resp.data(), resp.size());
        dispatchResponse(r);
    }

    void doRequestDs(GmsDsType dsType, int dsId, int startIndex) {
        if (m_sock == kInvalidSocket || dsType == GmsDsType::None) return;
        BinWriter w;
        beginPacket(w, kCmdGetDs);
        w.writeU32(1);
        w.writeU32(static_cast<uint32_t>(dsType));
        w.writeU32(static_cast<uint32_t>(dsId));
        w.writeU32(static_cast<uint32_t>(startIndex));
        finishPacket(w);
        std::vector<uint8_t> resp;
        if (!sendAndRecv(w, resp)) {
            handleConnectionLost();
            return;
        }
        BinReader r(resp.data(), resp.size());
        dispatchResponse(r);
    }

    void doRequestSelectedInstanceUnderCursor() {
        if (m_sock == kInvalidSocket) return;
        if (!sendFixedCommand(kCmdGetSelectedInstance)) {
            handleConnectionLost();
            return;
        }
        std::vector<uint8_t> resp;
        if (!recvFramedPacket(resp, 5000)) {
            handleConnectionLost();
            return;
        }
        BinReader r(resp.data(), resp.size());
        const uint32_t cmd = r.readU32();
        if (cmd == kCmdGetSelectedInstance && r.ok()) {
            const int32_t instId = r.readI32();
            emit selectedInstanceChanged(instId);
            if (instId >= 0) {
                doRequestInstanceById(static_cast<uint32_t>(instId));
            }
        }
    }

    void doPokeDsValue(GmsDsType dsType, int dsId, int idx1, int idx2, const GmsRValue& val) {
        if (m_sock == kInvalidSocket || dsType == GmsDsType::None) return;
        BinWriter w;
        beginPacket(w, kCmdPokeDs);
        w.writeU32(static_cast<uint32_t>(dsType));
        w.writeU32(static_cast<uint32_t>(dsId));
        w.writeU32(static_cast<uint32_t>(idx1));
        w.writeU32(static_cast<uint32_t>(idx2));
        if (val.baseType() == GmsRValue::kTypeString) {
            w.writeU32(GmsRValue::kTypeString);
            w.writeStr(val.strVal);
        } else {
            w.writeU32(GmsRValue::kTypeReal);
            w.writeF64(val.realVal);
        }
        finishPacket(w);
        std::vector<uint8_t> resp;
        if (!sendAndRecv(w, resp)) {
            handleConnectionLost();
            return;
        }
        // Re-fetch DS page so UI updates immediately
        doRequestDs(dsType, dsId, qMax(0, (idx1 / 50) * 50));
    }

signals:
    void stateChanged(gmide::GmsDebugState state, const QString& statusText);
    void layoutReady(const gmide::GmsDebugLayout& layout);
    void statsUpdated(int fps, uint32_t memUsedBytes, uint64_t memFreeBytes);
    void debugOutputReceived(const QString& text);
    void stateUpdated(const gmide::GmsDebugSnapshot& snapshot);
    void instanceFetched(uint32_t instanceId, const gmide::GmsDebugInstance& instance);
    void instanceByAddrFetched(uint64_t instancePtr, const gmide::GmsDebugInstance& instance);
    void arrayFetched(const gmide::GmsDebugArrayData& data);
    void dsFetched(const gmide::GmsDebugDsData& data);
    void selectedInstanceChanged(int instanceId);
    void profilerUpdated(const gmide::GmsProfilerSnapshot& snapshot);
    void connectionError(const QString& message);

private slots:
    void onPollTick() {
        if (m_sock == kInvalidSocket) {
            m_pollTimer->stop();
            return;
        }
        const GmsDebugState st = m_stateAtom.load(std::memory_order_relaxed);
        if (st == GmsDebugState::Running) {
            const qint64 interval = m_steppingFastPoll ? 35 : 450;
            if (!m_lastPingTimer.isValid() || m_lastPingTimer.elapsed() >= interval) {
                m_lastPingTimer.restart();
                sendPingBatch();
            }
        }
    }

private:
    void setState(GmsDebugState st, const QString& text) {
        m_stateAtom.store(st, std::memory_order_relaxed);
        emit stateChanged(st, text);
    }

    void closeConnection(bool resumeFirst) {
        m_pollTimer->stop();
        if (m_sock != kInvalidSocket) {
            if (resumeFirst) {
                sendFixedCommand(kCmdContinue);
            }
            closeSocketHandle(m_sock);
        }
    }

    void handleConnectionLost() {
        closeConnection(false);
        setState(GmsDebugState::Disconnected, tr("Target connection lost"));
    }

    static void beginPacket(BinWriter& w, uint32_t cmd) {
        w.writeU32(kPacketSig);
        w.writeI32(kFixedHeaderSize);
        w.writeU32(0); // patched with total byte size in finishPacket
        w.writeU32(cmd);
    }

    static void finishPacket(BinWriter& w) {
        w.patchU32(8, static_cast<uint32_t>(w.size()));
    }

    bool sendFixedCommand(uint32_t cmd,
                          uint32_t a1 = 0, uint32_t a2 = 0, uint32_t a3 = 0,
                          uint32_t a4 = 0, uint32_t a5 = 0, uint32_t a6 = 0, uint32_t a7 = 0) {
        if (m_sock == kInvalidSocket) return false;
        BinWriter w;
        w.writeU32(kPacketSig);
        w.writeI32(kFixedHeaderSize);
        w.writeI32(kFixedHeaderSize);
        w.writeU32(cmd);
        w.writeU32(a1);
        w.writeU32(a2);
        w.writeU32(a3);
        w.writeU32(a4);
        w.writeU32(a5);
        w.writeU32(a6);
        w.writeU32(a7);
        return sendAll(m_sock, w.data(), w.size());
    }

    bool sendBreakpointsInternal(const QVector<QPair<uint64_t, bool>>& updates) {
        BinWriter w;
        beginPacket(w, kCmdSetBreakpoints);
        w.writeU32(static_cast<uint32_t>(updates.size()));
        for (const auto& bp : updates) {
            w.writeU64(bp.first);
            w.writeU32(bp.second ? 1u : 0u);
        }
        finishPacket(w);
        return sendAll(m_sock, w.data(), w.size());
    }

    bool recvFramedPacket(std::vector<uint8_t>& outPayload, int timeoutMs = 5000) {
        if (m_sock == kInvalidSocket) return false;
        setSocketTimeouts(m_sock, timeoutMs, 2000);
        uint8_t hdr[8]{};
        if (!recvExact(m_sock, hdr, 8)) return false;
        uint32_t sig = 0;
        uint32_t totalLen = 0;
        std::memcpy(&sig, hdr, 4);
        std::memcpy(&totalLen, hdr + 4, 4);
        if (sig != kPacketSig || totalLen < 8 || totalLen > 128u * 1024u * 1024u) {
            return false;
        }
        const size_t payloadLen = static_cast<size_t>(totalLen - 8);
        outPayload.resize(payloadLen);
        if (payloadLen > 0 && !recvExact(m_sock, outPayload.data(), payloadLen)) {
            return false;
        }
        return true;
    }

    bool sendAndRecv(const BinWriter& w, std::vector<uint8_t>& resp, int timeoutMs = 5000) {
        if (m_sock == kInvalidSocket) return false;
        if (!sendAll(m_sock, w.data(), w.size())) return false;
        return recvFramedPacket(resp, timeoutMs);
    }

    void sendPingBatch() {
        ++m_pingId;
        uint32_t profileFlags = 0;
        if (m_profilerRecording) profileFlags |= 1u;
        if (m_profilerMaxSpeed) profileFlags |= 2u;

        BinWriter w;
        beginPacket(w, kCmdBatch);
        const uint32_t subCount = m_realtimeUpdate ? 2u : 1u;
        w.writeU32(subCount);
        // Sub-command 1: PING
        w.writeU32(kCmdPing);
        w.writeU32(m_pingId);
        w.writeU32(profileFlags);
        // Sub-command 2 (optional): GET_STATE while running
        if (m_realtimeUpdate) {
            w.writeU32(kCmdGetState);
            w.writeU32(kStateGlobals | kStateAllInstances);
        }
        finishPacket(w);

        std::vector<uint8_t> resp;
        if (!sendAndRecv(w, resp, 5000)) {
            handleConnectionLost();
            return;
        }

        m_pingReportedPaused = false;
        BinReader r(resp.data(), resp.size());
        dispatchResponse(r);

        if (m_pingReportedPaused) {
            m_steppingFastPoll = false;
            setState(GmsDebugState::Paused, tr("Target Stopped"));
            fetchPausedState();
        }
    }

    void fetchPausedState() {
        BinWriter w;
        beginPacket(w, kCmdBatch);
        w.writeU32(1u);
        w.writeU32(kCmdGetState);
        w.writeU32(kStateAllInstances | kStateRenderStates | kStateGlobals |
                   kStateLocals | kStateCurrentInstance | kStateCallStack);
        finishPacket(w);

        std::vector<uint8_t> resp;
        if (!sendAndRecv(w, resp, 5000)) {
            handleConnectionLost();
            return;
        }
        BinReader r(resp.data(), resp.size());
        dispatchResponse(r);
    }

    void dispatchResponse(BinReader& r) {
        const uint32_t topCmd = r.readU32();
        if (!r.ok()) return;
        if (topCmd == kCmdBatch) {
            const int32_t subCount = r.readI32();
            for (int32_t i = 0; i < subCount && r.ok(); ++i) {
                const uint32_t subCmd = r.readU32();
                dispatchSingle(subCmd, r);
            }
        } else {
            dispatchSingle(topCmd, r);
        }
    }

    void dispatchSingle(uint32_t cmd, BinReader& r) {
        switch (cmd) {
        case kCmdPing:
            parsePingResponse(r);
            break;
        case kCmdGetState:
            parseStateResponse(r);
            break;
        case kCmdGetInstanceById:
            parseInstancesByIdResponse(r);
            break;
        case kCmdGetInstanceByAddr:
            parseInstancesByAddrResponse(r);
            break;
        case kCmdGetArray:
            parseArrayResponse(r);
            break;
        case kCmdGetDs:
            parseDsResponse(r);
            break;
        default:
            break;
        }
    }

    // ------------------------------------------------------------------------
    // Parse GET_GAME_LAYOUT (cmd 2) — exact 1:1 port of GMDebug Class35
    // ------------------------------------------------------------------------
    bool parseGameLayout(const std::vector<uint8_t>& payload, QString* errOut = nullptr) {
        auto fail = [&](const QString& why) {
            if (errOut) *errOut = why;
            return false;
        };
        BinReader r(payload.data(), payload.size());
        const uint32_t cmd = r.readU32();
        if (cmd != kCmdGetGameLayout) return fail(QStringLiteral("bad cmd=%1 (size=%2)").arg(cmd).arg(payload.size()));
        (void)r.readU32(); // unused
        const uint32_t ver = r.readU32();
        m_layout.platformId = r.readI32();
        if (ver != kLayoutVersion) return fail(QStringLiteral("bad version=%1").arg(ver));

        // 1. CODE
        const uint32_t t1 = r.readU32();
        if (t1 != kTagCODE) return fail(QStringLiteral("bad CODE tag=0x%1 at pos=%2").arg(t1, 8, 16, QLatin1Char('0')).arg(r.pos()));
        const uint32_t codeCount = r.readU32();
        for (uint32_t i = 0; i < codeCount && r.ok(); ++i) {
            const int32_t idx = r.readI32();
            const QString name = r.readStrLatin1();
            const QByteArray vmBytes = r.readPaddedBlob();
            if (idx >= 0) {
                if (idx >= m_layout.scripts.size()) {
                    m_layout.scripts.resize(idx + 1);
                }
                auto& sc = m_layout.scripts[idx];
                sc.index = idx;
                sc.name = name;
                sc.displayName = name;
                sc.vmBytecode = vmBytes;
            }
        }

        // 2. OBJ_
        const uint32_t t2 = r.readU32();
        if (t2 != kTagOBJ_) return fail(QStringLiteral("bad OBJ_ tag=0x%1 at pos=%2").arg(t2, 8, 16, QLatin1Char('0')).arg(r.pos()));
        const uint32_t objCount = r.readU32();
        m_layout.objects.resize(static_cast<qsizetype>(objCount));
        for (uint32_t i = 0; i < objCount && r.ok(); ++i) {
            GmsDebugObject obj;
            obj.id = r.readI32();
            obj.flags = r.readU32();
            obj.spriteIndex = r.readI32();
            obj.maskIndex = r.readI32();
            obj.depth = r.readI32();
            obj.parent = r.readI32();
            obj.name = r.readStrLatin1();
            for (int evType = 0; evType <= 14; ++evType) {
                const uint32_t subCount = r.readU32();
                for (uint32_t k = 0; k < subCount && r.ok(); ++k) {
                    GmsDebugObjectEvent ev;
                    ev.eventType = evType;
                    ev.subEvent = r.readI32();
                    ev.scriptIndex = r.readI32();
                    ev.baseAddress = r.readU64();
                    ev.scriptName = r.readStrLatin1();
                    if (ev.scriptIndex >= 0 && ev.scriptIndex < m_layout.scripts.size()) {
                        auto& sc = m_layout.scripts[ev.scriptIndex];
                        sc.baseAddress = ev.baseAddress;
                        sc.name = ev.scriptName;
                        sc.kind = GmsCodeKind::ObjectEvent;
                    }
                    obj.events.push_back(std::move(ev));
                }
            }
            if (obj.id >= 0 && obj.id < m_layout.objects.size()) {
                m_layout.objects[obj.id] = std::move(obj);
            }
        }
        // Populate human-readable event display names now that all object names are loaded (for Collisions)
        for (auto& obj : m_layout.objects) {
            for (auto& ev : obj.events) {
                ev.displayName = formatGmsDebugEventName(ev.eventType, ev.subEvent, &m_layout);
                if (ev.scriptIndex >= 0 && ev.scriptIndex < m_layout.scripts.size()) {
                    m_layout.scripts[ev.scriptIndex].displayName =
                        obj.name + QLatin1Char('.') + ev.displayName;
                }
            }
        }

        // 3. SCRT
        const uint32_t t3 = r.readU32();
        if (t3 != kTagSCRT) return fail(QStringLiteral("bad SCRT tag=0x%1 at pos=%2").arg(t3, 8, 16, QLatin1Char('0')).arg(r.pos()));
        const uint32_t scrtCount = r.readU32();
        for (uint32_t i = 0; i < scrtCount && r.ok(); ++i) {
            const int32_t codeIdx = r.readI32();
            if (codeIdx >= 0) {
                const uint64_t baseAddr = r.readU64();
                (void)r.readU64(); // unused
                const QString dispName = r.readStrLatin1();
                if (codeIdx < m_layout.scripts.size()) {
                    auto& sc = m_layout.scripts[codeIdx];
                    sc.baseAddress = baseAddr;
                    sc.displayName = dispName;
                    sc.kind = GmsCodeKind::Script;
                }
            } else {
                (void)r.readStrLatin1();
            }
        }

        // 4. FUNC
        const uint32_t t4 = r.readU32();
        if (t4 != kTagFUNC) return fail(QStringLiteral("bad FUNC tag=0x%1 at pos=%2").arg(t4, 8, 16, QLatin1Char('0')).arg(r.pos()));
        const uint32_t builtinFuncCount = r.readU32();
        for (uint32_t i = 0; i < builtinFuncCount && r.ok(); ++i) (void)r.readStrLatin1();
        const uint32_t userFuncCount = r.readU32();
        for (uint32_t i = 0; i < userFuncCount && r.ok(); ++i) (void)r.readStrLatin1();

        // Global/builtin variable names table 1 + table 2
        m_layout.varNames.clear();
        for (int table = 0; table < 2; ++table) {
            const uint32_t varCount = r.readU32();
            for (uint32_t i = 0; i < varCount && r.ok(); ++i) {
                const int32_t key = r.readI32();
                const QString name = r.readStrLatin1();
                m_layout.varNames[key] = name;
            }
        }
        // Per-code local variable name tables
        m_layout.funcLocals.clear();
        const uint32_t localScopeCount = r.readU32();
        for (uint32_t i = 0; i < localScopeCount && r.ok(); ++i) {
            const QString codeName = r.readStrLatin1();
            auto& scopeMap = m_layout.funcLocals[codeName];
            const int32_t lcount = r.readI32();
            for (int32_t j = 0; j < lcount && r.ok(); ++j) {
                const int32_t lkey = r.readI32();
                const QString lname = r.readStrLatin1();
                scopeMap[lkey] = lname;
            }
        }
        (void)r.readU64(); // globalVarBase
        const uint32_t strCount = r.readU32();
        for (uint32_t i = 0; i < strCount && r.ok(); ++i) (void)r.readStrLatin1();

        // 5. CCOD
        const uint32_t t5 = r.readU32();
        if (t5 != kTagCCOD) return fail(QStringLiteral("bad CCOD tag=0x%1 at pos=%2").arg(t5, 8, 16, QLatin1Char('0')).arg(r.pos()));
        const uint32_t roomCount = r.readU32();
        m_layout.roomCreationCodes.clear();
        for (uint32_t i = 0; i < roomCount && r.ok(); ++i) {
            GmsDebugRoomCC rcc;
            rcc.roomName = r.readStrLatin1();
            const uint32_t roomCodeIdx = r.readU32();
            if (roomCodeIdx != UINT32_MAX) {
                const uint64_t baseAddr = r.readU64();
                if (roomCodeIdx < static_cast<uint32_t>(m_layout.scripts.size())) {
                    auto& sc = m_layout.scripts[static_cast<qsizetype>(roomCodeIdx)];
                    sc.baseAddress = baseAddr;
                    sc.displayName = rcc.roomName + QStringLiteral(".Creation code");
                    sc.kind = GmsCodeKind::RoomCreation;
                    rcc.scriptIndices.push_back(static_cast<int>(roomCodeIdx));
                }
            }
            const uint32_t instCcCount = r.readU32();
            for (uint32_t j = 0; j < instCcCount && r.ok(); ++j) {
                const uint32_t instCodeIdx = r.readU32();
                const uint64_t baseAddr = r.readU64();
                const QString instName = r.readStrLatin1();
                (void)r.readU32(); // unused
                if (instCodeIdx < static_cast<uint32_t>(m_layout.scripts.size())) {
                    auto& sc = m_layout.scripts[static_cast<qsizetype>(instCodeIdx)];
                    sc.baseAddress = baseAddr;
                    sc.displayName = instName;
                    sc.kind = GmsCodeKind::InstanceCreation;
                    rcc.scriptIndices.push_back(static_cast<int>(instCodeIdx));
                }
            }
            if (!rcc.scriptIndices.isEmpty()) {
                m_layout.roomCreationCodes.push_back(std::move(rcc));
            }
        }

        // 6. TMLN
        const uint32_t t6 = r.readU32();
        if (t6 != kTagTMLN) return fail(QStringLiteral("bad TMLN tag=0x%1 at pos=%2").arg(t6, 8, 16, QLatin1Char('0')).arg(r.pos()));
        const uint32_t tmlnCount = r.readU32();
        m_layout.timelines.clear();
        for (uint32_t i = 0; i < tmlnCount && r.ok(); ++i) {
            GmsDebugTimeline tl;
            tl.name = r.readStrLatin1();
            const uint32_t stepCount = r.readU32();
            for (uint32_t j = 0; j < stepCount && r.ok(); ++j) {
                const int32_t stepNum = r.readI32();
                const int32_t codeIdx = r.readI32();
                const uint64_t baseAddr = r.readU64();
                if (codeIdx >= 0 && codeIdx < m_layout.scripts.size()) {
                    auto& sc = m_layout.scripts[codeIdx];
                    sc.baseAddress = baseAddr;
                    sc.displayName = QStringLiteral("%1.Step %2").arg(tl.name).arg(stepNum);
                    sc.kind = GmsCodeKind::TimelineStep;
                    tl.scriptIndices.push_back(codeIdx);
                }
            }
            m_layout.timelines.push_back(std::move(tl));
        }

        // Index BaseAddress -> ScriptIndex
        m_layout.baseAddrToScriptIndex.clear();
        for (int i = 0; i < m_layout.scripts.size(); ++i) {
            if (m_layout.scripts[i].baseAddress != 0) {
                m_layout.baseAddrToScriptIndex[m_layout.scripts[i].baseAddress] = i;
            }
        }
        if (!r.ok()) return fail(QStringLiteral("reader overflow at pos=%1/%2").arg(r.pos()).arg(payload.size()));
        return true;
    }

    // ------------------------------------------------------------------------
    // Wire readers for RValue, Variable, Instance, Profiler, PING, GET_STATE
    // ------------------------------------------------------------------------
    GmsRValue readRValue(BinReader& r) {
        GmsRValue v;
        v.rawType = r.readU32();
        const uint32_t bt = v.baseType();
        switch (bt) {
        case GmsRValue::kTypeString:
            v.strVal = r.readStrUtf8();
            break;
        case GmsRValue::kTypeUndefined:
            v.strVal = QStringLiteral("<undefined>");
            break;
        case GmsRValue::kTypeInt32:
            v.i32Val = r.readI32();
            v.u64Val = static_cast<uint64_t>(static_cast<int64_t>(v.i32Val));
            v.realVal = static_cast<double>(v.i32Val);
            break;
        case GmsRValue::kTypeArray:
        case GmsRValue::kTypePtr:
        case GmsRValue::kTypeObject:
        case GmsRValue::kTypeInt64:
            v.u64Val = r.readU64();
            break;
        case GmsRValue::kTypeReal:
        case GmsRValue::kTypeBool:
            v.realVal = r.readF64();
            break;
        default:
            break;
        }
        return v;
    }

    QString lookupGlobalVarName(int32_t key) const {
        auto it = m_layout.varNames.constFind(key);
        if (it != m_layout.varNames.constEnd()) return it.value();
        return QStringLiteral("<var#%1>").arg(key);
    }

    QString lookupLocalVarName(const QString& scriptName, uint32_t rawId) const {
        const auto scopeIt = m_layout.funcLocals.constFind(scriptName);
        if (scopeIt != m_layout.funcLocals.constEnd()) {
            const auto& map = scopeIt.value();
            if (auto it = map.constFind(static_cast<int>(rawId)); it != map.constEnd()) {
                return it.value();
            }
            int wrapped = static_cast<int>(rawId) - 200000;
            while (wrapped < 200000) wrapped += 200000;
            if (auto it = map.constFind(wrapped); it != map.constEnd()) {
                return it.value();
            }
        }
        const auto yyIt = m_layout.yydebugLocals.constFind(scriptName);
        if (yyIt != m_layout.yydebugLocals.constEnd()) {
            const int idx = (rawId >= 200000u) ? static_cast<int>(rawId - 200000u) : static_cast<int>(rawId);
            if (idx >= 0 && idx < yyIt.value().size()) {
                return yyIt.value()[idx];
            }
        }
        return QStringLiteral("<local#%1>").arg(rawId);
    }

    GmsDebugInstance readInstance(BinReader& r, bool hasBuiltIns) {
        GmsDebugInstance inst;
        inst.valid = true;
        if (hasBuiltIns) {
            auto addF = [&](const char* name, double val) {
                GmsDebugVar v;
                v.name = QString::fromLatin1(name);
                v.value.rawType = GmsRValue::kTypeReal;
                v.value.realVal = val;
                inst.builtInVars.push_back(std::move(v));
            };
            auto addB = [&](const char* name, bool val) {
                GmsDebugVar v;
                v.name = QString::fromLatin1(name);
                v.value.rawType = GmsRValue::kTypeBool;
                v.value.realVal = val ? 1.0 : 0.0;
                inst.builtInVars.push_back(std::move(v));
            };

            // Exact 1:1 wire order from GMDebug Class71::method_3!
            inst.id = r.readU32();
            inst.objectIndex = r.readU32();
            const float x = r.readF32();
            const float y = r.readF32();
            const float direction = r.readF32();
            const float friction = r.readF32();
            const float gravity = r.readF32();
            const float gravity_direction = r.readF32();
            const float hspeed = r.readF32();
            const float vspeed = r.readF32();
            const float speed = r.readF32();
            const float xprevious = r.readF32();
            const float yprevious = r.readF32();
            const int32_t sprite_index = r.readI32();
            const float image_alpha = r.readF32();
            const float image_angle = r.readF32();
            const uint32_t image_blend = r.readU32();
            const float image_index = r.readF32();
            const int32_t image_number = r.readI32();
            const float image_speed = r.readF32();
            const float image_xscale = r.readF32();
            const float image_yscale = r.readF32();
            int32_t alarms[12];
            for (int a = 0; a < 12; ++a) alarms[a] = r.readI32();
            const int32_t path_index = r.readI32();
            const float path_position = r.readF32();
            const float path_positionprevious = r.readF32();
            const float path_endaction = r.readF32();
            const float path_scale = r.readF32();
            const float path_speed = r.readF32();
            const float path_orientation = r.readF32();
            const float xstart = r.readF32();
            const float ystart = r.readF32();
            const bool persistent = r.readBool32();
            const float depth = r.readF32();
            const bool visible = r.readBool32();
            const int32_t mask_index = r.readI32();
            const bool solid = r.readBool32();
            const int32_t bbox_top = r.readI32();
            const int32_t bbox_bottom = r.readI32();
            const int32_t bbox_left = r.readI32();
            const int32_t bbox_right = r.readI32();
            const float sprite_width = r.readF32();
            const float sprite_height = r.readF32();
            const float sprite_xoffset = r.readF32();
            const float sprite_yoffset = r.readF32();
            const bool phy_active = r.readBool32();
            const bool phy_fixed_rotation = r.readBool32();
            const float phy_angular_velocity = r.readF32();
            const float phy_linear_velocity_x = r.readF32();
            const float phy_linear_velocity_y = r.readF32();
            const float phy_speed_x = r.readF32();
            const float phy_speed_y = r.readF32();
            const float phy_position_x = r.readF32();
            const float phy_position_y = r.readF32();
            const float phy_rotation = r.readF32();
            const bool phy_bullet = r.readBool32();
            const float phy_com_x = r.readF32();
            const float phy_com_y = r.readF32();
            const bool phy_dynamic = r.readBool32();
            const bool phy_kinematic = r.readBool32();
            const float phy_inertia = r.readF32();
            const float phy_mass = r.readF32();
            const bool phy_sleeping = r.readBool32();
            const int32_t timeline_index = r.readI32();
            const bool timeline_running = r.readBool32();
            const float timeline_speed = r.readF32();
            const float timeline_position = r.readF32();
            const bool timeline_loop = r.readBool32();

            inst.builtInVars.reserve(68);
            addF("id", inst.id);
            addF("object_index", inst.objectIndex);
            addF("x", x);
            addF("y", y);
            addF("direction", direction);
            addF("friction", friction);
            addF("gravity", gravity);
            addF("gravity_direction", gravity_direction);
            addF("hspeed", hspeed);
            addF("vspeed", vspeed);
            addF("speed", speed);
            addF("xstart", xstart);
            addF("ystart", ystart);
            addF("xprevious", xprevious);
            addF("yprevious", yprevious);
            addF("bbox_top", bbox_top);
            addF("bbox_bottom", bbox_bottom);
            addF("bbox_left", bbox_left);
            addF("bbox_right", bbox_right);
            addF("sprite_index", sprite_index);
            addF("mask_index", mask_index);
            addF("image_alpha", image_alpha);
            addF("image_angle", image_angle);
            addF("image_blend", image_blend);
            addF("image_index", image_index);
            addF("image_number", image_number);
            addF("image_speed", image_speed);
            addF("image_xscale", image_xscale);
            addF("image_yscale", image_yscale);
            addF("sprite_width", sprite_width);
            addF("sprite_height", sprite_height);
            addF("sprite_xoffset", sprite_xoffset);
            addF("sprite_yoffset", sprite_yoffset);
            addF("depth", depth);
            addB("persistent", persistent);
            addB("solid", solid);
            addB("visible", visible);
            for (int a = 0; a < 12; ++a) {
                GmsDebugVar v;
                v.name = QStringLiteral("alarm[%1]").arg(a);
                v.value.rawType = GmsRValue::kTypeReal;
                v.value.realVal = alarms[a];
                inst.builtInVars.push_back(std::move(v));
            }
            addF("path_index", path_index);
            addF("path_position", path_position);
            addF("path_positionprevious", path_positionprevious);
            addF("path_endaction", path_endaction);
            addF("path_scale", path_scale);
            addF("path_speed", path_speed);
            addF("path_orientation", path_orientation);
            addB("phy_active", phy_active);
            addB("phy_fixed_rotation", phy_fixed_rotation);
            addF("phy_angular_velocity", phy_angular_velocity);
            addF("phy_linear_velocity_x", phy_linear_velocity_x);
            addF("phy_linear_velocity_y", phy_linear_velocity_y);
            addF("phy_speed_x", phy_speed_x);
            addF("phy_speed_y", phy_speed_y);
            addF("phy_position_x", phy_position_x);
            addF("phy_position_y", phy_position_y);
            addF("phy_rotation", phy_rotation);
            addB("phy_bullet", phy_bullet);
            addF("phy_com_x", phy_com_x);
            addF("phy_com_y", phy_com_y);
            addB("phy_dynamic", phy_dynamic);
            addB("phy_kinematic", phy_kinematic);
            addF("phy_inertia", phy_inertia);
            addF("phy_mass", phy_mass);
            addB("phy_sleeping", phy_sleeping);
            addF("timeline_index", timeline_index);
            addB("timeline_running", timeline_running);
            addF("timeline_speed", timeline_speed);
            addF("timeline_position", timeline_position);
            addB("timeline_loop", timeline_loop);

            const uint32_t varCount = r.readU32();
            inst.customVars.reserve(static_cast<qsizetype>(varCount));
            for (uint32_t i = 0; i < varCount && r.ok(); ++i) {
                const int32_t key = r.readI32();
                GmsDebugVar v;
                v.name = lookupGlobalVarName(key);
                v.value = readRValue(r);
                inst.customVars.push_back(std::move(v));
            }
            inst.objectName = m_layout.objectNameForId(static_cast<int>(inst.objectIndex));
        } else {
            const uint32_t varCount = r.readU32();
            inst.customVars.reserve(static_cast<qsizetype>(varCount));
            for (uint32_t i = 0; i < varCount && r.ok(); ++i) {
                GmsDebugVar v;
                v.name = r.readStrLatin1();
                v.value = readRValue(r);
                inst.customVars.push_back(std::move(v));
            }
        }
        return inst;
    }

    // ------------------------------------------------------------------------
    // Profiler wire parser (1:1 port of GMDebug Class11::method_8)
    // MUST consume exact bytes at the end of every PING response!
    // ------------------------------------------------------------------------
    struct ProfAccumNode {
        uint32_t id = 0;
        QString name;
        bool isEngine = false;
        uint32_t calls = 0;
        uint64_t timeUs = 0;
        QVector<QString> childKeys;
    };

    void resetProfilerAccum() {
        m_profFrameCount = 0;
        m_profFrameTimeTotal = 0.0f;
        m_profStepTimeTotal = 0.0f;
        m_profNodes.clear();
        m_profRootKeys.clear();
    }

    QString resolveProfNodeName(uint32_t id, bool& isEngine) const {
        if (id >= 100000u) {
            isEngine = false;
            const int scIdx = static_cast<int>(id - 100000u);
            if (scIdx >= 0 && scIdx < m_layout.scripts.size()) {
                return m_layout.scripts[scIdx].displayName;
            }
            return QStringLiteral("Script#%1").arg(scIdx);
        }
        isEngine = true;
        return engineProfilerName(id);
    }

    GmsProfilerNode buildProfTree(const QString& key) const {
        GmsProfilerNode out;
        auto it = m_profNodes.constFind(key);
        if (it == m_profNodes.constEnd()) return out;
        const auto& src = it.value();
        out.id = src.id;
        out.name = src.name;
        out.isEngine = src.isEngine;
        out.calls = src.calls;
        out.timeUs = src.timeUs;
        out.children.reserve(src.childKeys.size());
        for (const QString& ck : src.childKeys) {
            out.children.push_back(buildProfTree(ck));
        }
        return out;
    }

    GmsProfilerSnapshot buildProfilerSnapshot() const {
        GmsProfilerSnapshot snap;
        snap.frameCount = m_profFrameCount;
        snap.frameTimeTotalMs = m_profFrameTimeTotal;
        snap.stepTimeTotalMs = m_profStepTimeTotal;
        snap.roots.reserve(m_profRootKeys.size());
        for (const QString& rk : m_profRootKeys) {
            snap.roots.push_back(buildProfTree(rk));
        }
        return snap;
    }

    void parseProfilerTail(BinReader& r) {
        const uint32_t numFrames = r.readU32();
        if (!r.ok() || numFrames == 0) return;

        const float frameTime = r.readF32();
        const float stepTime = r.readF32();
        (void)r.readF32(); // unused
        m_profFrameCount += numFrames;
        m_profFrameTimeTotal += frameTime;
        m_profStepTimeTotal += stepTime;

        const int32_t nodeCount = r.readI32();
        if (nodeCount > 1 && r.ok()) {
            struct RawNode {
                uint32_t id, calls, timeUs;
                int32_t firstChild, nextSibling;
            };
            std::vector<RawNode> raw(static_cast<size_t>(nodeCount));
            for (int32_t i = 0; i < nodeCount && r.ok(); ++i) {
                raw[static_cast<size_t>(i)] = {
                    r.readU32(), r.readU32(), r.readU32(), r.readI32(), r.readI32()
                };
            }
            // Merge into accumulated tree (exact Class11::method_2)
            struct StackFrame { int32_t idx; QString parentKey; };
            std::vector<StackFrame> st;
            st.push_back({0, QString()});
            while (!st.empty()) {
                auto top = st.back();
                st.pop_back();
                int32_t child = raw[static_cast<size_t>(top.idx)].firstChild;
                while (child >= 0 && child < nodeCount) {
                    const auto& rn = raw[static_cast<size_t>(child)];
                    const QString key = top.parentKey.isEmpty()
                                            ? QString::number(rn.id, 16)
                                            : (top.parentKey + QLatin1Char('.') + QString::number(rn.id, 16));
                    auto it = m_profNodes.find(key);
                    if (it != m_profNodes.end()) {
                        it->calls += rn.calls;
                        it->timeUs += rn.timeUs;
                    } else {
                        ProfAccumNode node;
                        node.id = rn.id;
                        node.name = resolveProfNodeName(rn.id, node.isEngine);
                        node.calls = rn.calls;
                        node.timeUs = rn.timeUs;
                        m_profNodes.insert(key, std::move(node));
                        if (top.parentKey.isEmpty()) {
                            m_profRootKeys.push_back(key);
                        } else {
                            m_profNodes[top.parentKey].childKeys.push_back(key);
                        }
                    }
                    if (rn.firstChild >= 0) {
                        st.push_back({child, key});
                    }
                    child = rn.nextSibling;
                }
            }
        }

        // Consume optional per-frame graph history block
        const uint32_t hasHistory = r.readU32();
        if (hasHistory != 0 && r.ok()) {
            for (uint32_t f = 0; f < numFrames && r.ok(); ++f) {
                (void)r.readU32(); // frameTotal
                (void)r.readU32(); // stepTotal
                const int32_t cnt = r.readI32();
                if (cnt > 1) {
                    for (int32_t k = 0; k < cnt && r.ok(); ++k) {
                        (void)r.readU32();
                        (void)r.readU32();
                        (void)r.readU16();
                        (void)r.readU16();
                    }
                }
            }
        }

        emit profilerUpdated(buildProfilerSnapshot());
    }

    void parsePingResponse(BinReader& r) {
        const uint32_t isPaused = r.readU32();
        const uint32_t pingId = r.readU32();
        if (isPaused != 0) {
            m_pingReportedPaused = true;
        }
        if (pingId != m_pingId) {
            return;
        }
        const int32_t fps = qMax(0, r.readI32());
        const uint32_t memUsed = r.readU32();
        const uint64_t memFree = r.readU64();
        const QString dbgOut = r.readStrLatin1();
        parseProfilerTail(r);

        emit statsUpdated(fps, memUsed, memFree);
        if (!dbgOut.isEmpty()) {
            emit debugOutputReceived(dbgOut);
        }
    }

    void parseGlobals(BinReader& r, QVector<GmsDebugVar>& out) {
        const uint32_t count = r.readU32();
        out.clear();
        out.reserve(static_cast<qsizetype>(count));
        for (uint32_t i = 0; i < count && r.ok(); ++i) {
            const int32_t key = r.readI32();
            GmsDebugVar v;
            v.name = lookupGlobalVarName(key);
            v.value = readRValue(r);
            out.push_back(std::move(v));
        }
    }

    void parseDsCounts(BinReader& r, uint32_t (&counts)[6]) {
        // Order from Class39::smethod_26: list, stack, map, queue, priority, grid
        counts[0] = r.readU32(); // ds_list
        counts[2] = r.readU32(); // ds_stack
        counts[1] = r.readU32(); // ds_map
        counts[3] = r.readU32(); // ds_queue
        counts[4] = r.readU32(); // ds_priority
        counts[5] = r.readU32(); // ds_grid
    }

    void parseAllInstances(BinReader& r, QVector<QPair<uint32_t, uint32_t>>& out) {
        const uint32_t count = r.readU32();
        out.clear();
        out.reserve(static_cast<qsizetype>(count));
        for (uint32_t i = 0; i < count && r.ok(); ++i) {
            const uint32_t instId = r.readU32();
            const uint32_t objIdx = r.readU32();
            out.push_back({instId, objIdx});
        }
    }

    void parseStateResponse(BinReader& r) {
        GmsDebugSnapshot snap;
        const uint32_t isPaused = r.readU32();
        snap.isPaused = (isPaused != 0);

        if (!snap.isPaused) {
            // Running realtime update (Class39::smethod_18)
            parseGlobals(r, snap.globals);
            parseDsCounts(r, snap.dsCounts);
            parseAllInstances(r, snap.allInstances);
            emit stateUpdated(snap);
            return;
        }

        // Paused state update (Class39::smethod_19)
        snap.memUsedBytes = r.readU32();
        snap.memFreeBytes = r.readU64();
        emit statsUpdated(0, snap.memUsedBytes, snap.memFreeBytes);

        const uint64_t scriptBaseAddr = r.readU64();
        if (scriptBaseAddr != UINT64_MAX) {
            const uint32_t pcOffset = r.readU32();
            snap.selfInstanceId = r.readU32();
            snap.otherInstanceId = r.readU32();
            snap.currentPcOffset = pcOffset;
            snap.currentScriptIndex = m_layout.findScriptByBaseAddr(scriptBaseAddr);

            const GmsDebugScript* curScript =
                (snap.currentScriptIndex >= 0 && snap.currentScriptIndex < m_layout.scripts.size())
                    ? &m_layout.scripts[snap.currentScriptIndex]
                    : nullptr;
            if (curScript) {
                snap.currentLine0Based = curScript->lineForVmOffset(pcOffset);
            }

            // Locals (Class39::smethod_1)
            const uint32_t localCount = r.readU32();
            auto addMetaStr = [&](const char* name, const QString& val) {
                GmsDebugVar v;
                v.name = QString::fromLatin1(name);
                v.value.rawType = GmsRValue::kTypeString;
                v.value.strVal = val;
                v.readOnly = true;
                snap.locals.push_back(std::move(v));
            };
            auto addMetaReal = [&](const char* name, uint32_t val) {
                GmsDebugVar v;
                v.name = QString::fromLatin1(name);
                v.value.rawType = GmsRValue::kTypeReal;
                v.value.realVal = static_cast<double>(val);
                v.readOnly = true;
                snap.locals.push_back(std::move(v));
            };
            addMetaStr(".ScriptName", curScript ? curScript->displayName : QStringLiteral("<none>"));
            addMetaStr(".PC", QStringLiteral("%1").arg(pcOffset, 8, 16, QLatin1Char('0')).toUpper());
            addMetaReal(".Self", snap.selfInstanceId);
            addMetaReal(".Other", snap.otherInstanceId);

            const QString curScriptName = curScript ? curScript->name : QString();
            for (uint32_t i = 0; i < localCount && r.ok(); ++i) {
                const uint32_t rawId = r.readU32();
                GmsDebugVar v;
                v.name = lookupLocalVarName(curScriptName, rawId);
                v.value = readRValue(r);
                snap.locals.push_back(std::move(v));
            }

            // Current self instance
            const uint32_t hasSelf = r.readU32();
            if (hasSelf != 0) {
                snap.hasSelfInstance = true;
                snap.selfInstance = readInstance(r, true);
            }

            // Call Stack (Class39::smethod_21)
            const uint32_t topArgCount = r.readU32();
            if (topArgCount != UINT32_MAX) {
                GmsDebugCallFrame topFrame;
                topFrame.scriptIndex = snap.currentScriptIndex;
                topFrame.displayName = curScript ? curScript->displayName : QStringLiteral("<unknown>");
                topFrame.kind = curScript ? curScript->kind : GmsCodeKind::Unknown;
                topFrame.pcOffset = pcOffset;
                topFrame.line0Based = qMax(0, snap.currentLine0Based);
                topFrame.selfId = snap.selfInstanceId;
                topFrame.otherId = snap.otherInstanceId;
                for (uint32_t i = 0; i < topArgCount && r.ok(); ++i) {
                    const GmsRValue argVal = readRValue(r);
                    topFrame.args.push_back(argVal);
                    GmsDebugVar av;
                    av.name = QStringLiteral("argument%1").arg(i);
                    av.value = argVal;
                    snap.locals.push_back(av);
                }
                topFrame.locals = snap.locals;
                snap.callStack.push_back(std::move(topFrame));

                const uint32_t callerCount = r.readU32();
                for (uint32_t f = 0; f < callerCount && r.ok(); ++f) {
                    const uint64_t fBase = r.readU64();
                    const uint32_t fPc = r.readU32();
                    const uint32_t fSelf = r.readU32();
                    const uint32_t fOther = r.readU32();
                    const uint32_t fArgCount = r.readU32();

                    GmsDebugCallFrame frame;
                    frame.scriptIndex = m_layout.findScriptByBaseAddr(fBase);
                    const GmsDebugScript* fScript =
                        (frame.scriptIndex >= 0 && frame.scriptIndex < m_layout.scripts.size())
                            ? &m_layout.scripts[frame.scriptIndex]
                            : nullptr;
                    frame.displayName = fScript ? fScript->displayName : QStringLiteral("<unknown>");
                    frame.kind = fScript ? fScript->kind : GmsCodeKind::Unknown;
                    frame.pcOffset = fPc;
                    frame.line0Based = fScript ? fScript->lineForVmOffset(fPc) : 0;
                    frame.selfId = fSelf;
                    frame.otherId = fOther;

                    for (uint32_t a = 0; a < fArgCount && r.ok(); ++a) {
                        frame.args.push_back(readRValue(r));
                    }

                    const uint32_t fLocalCount = r.readU32();
                    auto addFMetaS = [&](const char* nm, const QString& val) {
                        GmsDebugVar v;
                        v.name = QString::fromLatin1(nm);
                        v.value.rawType = GmsRValue::kTypeString;
                        v.value.strVal = val;
                        v.readOnly = true;
                        frame.locals.push_back(std::move(v));
                    };
                    auto addFMetaR = [&](const char* nm, uint32_t val) {
                        GmsDebugVar v;
                        v.name = QString::fromLatin1(nm);
                        v.value.rawType = GmsRValue::kTypeReal;
                        v.value.realVal = static_cast<double>(val);
                        v.readOnly = true;
                        frame.locals.push_back(std::move(v));
                    };
                    addFMetaS(".ScriptName", frame.displayName);
                    addFMetaS(".PC", QStringLiteral("%1").arg(fPc, 8, 16, QLatin1Char('0')).toUpper());
                    addFMetaR(".Self", fSelf);
                    addFMetaR(".Other", fOther);

                    const QString fName = fScript ? fScript->name : QString();
                    for (uint32_t l = 0; l < fLocalCount && r.ok(); ++l) {
                        const uint32_t rawId = r.readU32();
                        GmsDebugVar lv;
                        lv.name = lookupLocalVarName(fName, rawId);
                        lv.value = readRValue(r);
                        frame.locals.push_back(std::move(lv));
                    }
                    for (int a = 0; a < frame.args.size(); ++a) {
                        GmsDebugVar av;
                        av.name = QStringLiteral("argument%1").arg(a);
                        av.value = frame.args[a];
                        frame.locals.push_back(std::move(av));
                    }
                    if (fScript) {
                        snap.callStack.push_back(std::move(frame));
                    }
                }
            }
        }

        // Globals
        parseGlobals(r, snap.globals);

        // Debug output
        snap.debugOutput = r.readStrLatin1();
        if (!snap.debugOutput.isEmpty()) {
            emit debugOutputReceived(snap.debugOutput);
        }

        // DS counts
        parseDsCounts(r, snap.dsCounts);

        // All instances
        parseAllInstances(r, snap.allInstances);

        // Render states (Class13::method_0)
        const uint32_t rsCount = r.readU32();
        for (uint32_t i = 0; i < rsCount && r.ok(); ++i) {
            const uint32_t val = r.readU32();
            QString rsName;
            const QString rsVal = formatRenderStateValue(i, val, rsName);
            if (!rsName.isEmpty()) {
                snap.renderStates.push_back({rsName, rsVal});
            }
        }

        // Textures list header (Class15::method_7) — MUST consume exact bytes!
        const int32_t texCount = r.readI32();
        if (texCount > 0 && r.ok()) {
            (void)r.readI32(); // activeTex
            const int32_t surfCount = r.readI32();
            for (int32_t i = 0; i < surfCount && r.ok(); ++i) {
                (void)r.readI32();
            }
        }

        // Runtime error string
        snap.runtimeError = r.readStrLatin1();

        emit stateUpdated(snap);
    }

    void parseInstancesByIdResponse(BinReader& r) {
        const int32_t count = r.readI32();
        for (int32_t i = 0; i < count && r.ok(); ++i) {
            const uint32_t reqId = r.readU32();
            const uint32_t exists = r.readU32();
            if (exists != 0) {
                GmsDebugInstance inst = readInstance(r, true);
                emit instanceFetched(inst.id, inst);
            } else {
                GmsDebugInstance empty;
                empty.id = reqId;
                empty.valid = false;
                emit instanceFetched(reqId, empty);
            }
        }
    }

    void parseInstancesByAddrResponse(BinReader& r) {
        const int32_t count = r.readI32();
        for (int32_t i = 0; i < count && r.ok(); ++i) {
            const uint64_t ptr = r.readU64();
            const uint32_t exists = r.readU32();
            if (exists != 0) {
                GmsDebugInstance inst = readInstance(r, false);
                emit instanceByAddrFetched(ptr, inst);
            } else {
                GmsDebugInstance empty;
                empty.valid = false;
                emit instanceByAddrFetched(ptr, empty);
            }
        }
    }

    void parseArrayResponse(BinReader& r) {
        const int32_t count = r.readI32();
        for (int32_t i = 0; i < count && r.ok(); ++i) {
            GmsDebugArrayData data;
            data.arrayPtr = r.readU64();
            data.totalRows = r.readI32();
            data.startRow = r.readI32();
            const int32_t numRows = r.readI32();
            for (int32_t j = 0; j < numRows && r.ok(); ++j) {
                const int32_t colCount = r.readI32();
                QVector<GmsRValue> row;
                row.reserve(qMax(0, colCount));
                for (int32_t k = 0; k < colCount && r.ok(); ++k) {
                    row.push_back(readRValue(r));
                }
                data.rows.push_back({data.startRow + j, std::move(row)});
            }
            emit arrayFetched(data);
        }
    }

    void parseDsResponse(BinReader& r) {
        const int32_t count = r.readI32();
        for (int32_t i = 0; i < count && r.ok(); ++i) {
            GmsDebugDsData d;
            d.dsType = static_cast<GmsDsType>(r.readU32());
            d.dsId = r.readI32();
            d.startIndex = r.readI32();
            const uint32_t totalSize = r.readU32();
            d.totalSize = totalSize;
            d.valid = (totalSize != UINT32_MAX);
            if (!d.valid) {
                emit dsFetched(d);
                continue;
            }
            switch (d.dsType) {
            case GmsDsType::List:
            case GmsDsType::Stack:
            case GmsDsType::Queue: {
                const uint32_t n = r.readU32();
                d.items.reserve(static_cast<qsizetype>(n));
                for (uint32_t k = 0; k < n && r.ok(); ++k) {
                    d.items.push_back(readRValue(r));
                }
                break;
            }
            case GmsDsType::Map: {
                const uint32_t n = r.readU32();
                d.mapEntries.reserve(static_cast<qsizetype>(n));
                for (uint32_t k = 0; k < n && r.ok(); ++k) {
                    GmsRValue key = readRValue(r);
                    GmsRValue val = readRValue(r);
                    d.mapEntries.push_back({std::move(key), std::move(val)});
                }
                break;
            }
            case GmsDsType::Priority: {
                const uint32_t n = r.readU32();
                d.items.reserve(static_cast<qsizetype>(n));
                d.priorities.reserve(static_cast<qsizetype>(n));
                for (uint32_t k = 0; k < n && r.ok(); ++k) {
                    d.items.push_back(readRValue(r));
                    d.priorities.push_back(r.readF64());
                }
                break;
            }
            case GmsDsType::Grid: {
                d.gridHeight = r.readU32();
                const uint32_t nCols = r.readU32();
                for (uint32_t col = 0; col < nCols && r.ok(); ++col) {
                    QVector<GmsRValue> colVals;
                    colVals.reserve(static_cast<qsizetype>(d.gridHeight));
                    for (uint32_t row = 0; row < d.gridHeight && r.ok(); ++row) {
                        colVals.push_back(readRValue(r));
                    }
                    d.gridCols.push_back({d.startIndex + static_cast<int>(col), std::move(colVals)});
                }
                break;
            }
            default:
                break;
            }
            emit dsFetched(d);
        }
    }

    std::atomic<GmsDebugState>& m_stateAtom;
    std::shared_ptr<std::atomic<bool>> m_abortConnect;
    SocketHandle m_sock = kInvalidSocket;
    QTimer* m_pollTimer = nullptr;
    QElapsedTimer m_lastPingTimer;

    GmsDebugLayout m_layout;
    uint32_t m_pingId = 0;
    bool m_pingReportedPaused = false;
    bool m_steppingFastPoll = false;
    bool m_realtimeUpdate = false;
    bool m_profilerRecording = false;
    bool m_profilerMaxSpeed = false;

    uint32_t m_profFrameCount = 0;
    float m_profFrameTimeTotal = 0.0f;
    float m_profStepTimeTotal = 0.0f;
    QHash<QString, ProfAccumNode> m_profNodes;
    QVector<QString> m_profRootKeys;
};

// ============================================================================
// GmsDebugClient public façade
// ============================================================================
GmsDebugClient::GmsDebugClient(QObject* parent)
    : QObject(parent),
      m_abortConnect(std::make_shared<std::atomic<bool>>(false)) {
    qRegisterMetaType<GmsDebugState>("gmide::GmsDebugState");
    qRegisterMetaType<GmsStepMode>("gmide::GmsStepMode");
    qRegisterMetaType<GmsDsType>("gmide::GmsDsType");
    qRegisterMetaType<GmsRValue>("gmide::GmsRValue");
    qRegisterMetaType<GmsDebugLayout>("gmide::GmsDebugLayout");
    qRegisterMetaType<GmsDebugSnapshot>("gmide::GmsDebugSnapshot");
    qRegisterMetaType<GmsDebugInstance>("gmide::GmsDebugInstance");
    qRegisterMetaType<GmsDebugArrayData>("gmide::GmsDebugArrayData");
    qRegisterMetaType<GmsDebugDsData>("gmide::GmsDebugDsData");
    qRegisterMetaType<GmsProfilerSnapshot>("gmide::GmsProfilerSnapshot");

    m_worker = new GmsDebugWorker(m_state, m_abortConnect);
    m_worker->moveToThread(&m_workerThread);

    connect(&m_workerThread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &GmsDebugWorker::stateChanged, this, &GmsDebugClient::stateChanged, Qt::QueuedConnection);
    connect(m_worker, &GmsDebugWorker::layoutReady, this, &GmsDebugClient::layoutReady, Qt::QueuedConnection);
    connect(m_worker, &GmsDebugWorker::statsUpdated, this, &GmsDebugClient::statsUpdated, Qt::QueuedConnection);
    connect(m_worker, &GmsDebugWorker::debugOutputReceived, this, &GmsDebugClient::debugOutputReceived, Qt::QueuedConnection);
    connect(m_worker, &GmsDebugWorker::stateUpdated, this, &GmsDebugClient::stateUpdated, Qt::QueuedConnection);
    connect(m_worker, &GmsDebugWorker::instanceFetched, this, &GmsDebugClient::instanceFetched, Qt::QueuedConnection);
    connect(m_worker, &GmsDebugWorker::instanceByAddrFetched, this, &GmsDebugClient::instanceByAddrFetched, Qt::QueuedConnection);
    connect(m_worker, &GmsDebugWorker::arrayFetched, this, &GmsDebugClient::arrayFetched, Qt::QueuedConnection);
    connect(m_worker, &GmsDebugWorker::dsFetched, this, &GmsDebugClient::dsFetched, Qt::QueuedConnection);
    connect(m_worker, &GmsDebugWorker::selectedInstanceChanged, this, &GmsDebugClient::selectedInstanceChanged, Qt::QueuedConnection);
    connect(m_worker, &GmsDebugWorker::profilerUpdated, this, &GmsDebugClient::profilerUpdated, Qt::QueuedConnection);
    connect(m_worker, &GmsDebugWorker::connectionError, this, &GmsDebugClient::connectionError, Qt::QueuedConnection);

    m_workerThread.start();
}

GmsDebugClient::~GmsDebugClient() {
    m_abortConnect->store(true, std::memory_order_relaxed);
    if (m_worker) {
        QMetaObject::invokeMethod(m_worker, "doDisconnect", Qt::BlockingQueuedConnection);
    }
    m_workerThread.quit();
    m_workerThread.wait(3000);
}

void GmsDebugClient::connectToTarget(const QString& host,
                                     int port,
                                     const QString& yydebugPath,
                                     const QVector<QPair<QString, int>>& initialBreakpoints) {
    m_abortConnect->store(false, std::memory_order_relaxed);
    QMetaObject::invokeMethod(m_worker, [w = m_worker, host, port, yydebugPath, initialBreakpoints]() {
        w->doConnect(host, port, yydebugPath, initialBreakpoints);
    }, Qt::QueuedConnection);
}

void GmsDebugClient::disconnectFromTarget() {
    m_abortConnect->store(true, std::memory_order_relaxed);
    QMetaObject::invokeMethod(m_worker, "doDisconnect", Qt::QueuedConnection);
}

void GmsDebugClient::pauseTarget() {
    QMetaObject::invokeMethod(m_worker, "doPause", Qt::QueuedConnection);
}

void GmsDebugClient::resumeTarget() {
    QMetaObject::invokeMethod(m_worker, "doResume", Qt::QueuedConnection);
}

void GmsDebugClient::restartTarget() {
    QMetaObject::invokeMethod(m_worker, "doRestart", Qt::QueuedConnection);
}

void GmsDebugClient::stepTarget(GmsStepMode mode) {
    QMetaObject::invokeMethod(m_worker, [w = m_worker, mode]() { w->doStep(mode); }, Qt::QueuedConnection);
}

void GmsDebugClient::sendBreakpoints(const QVector<QPair<uint64_t, bool>>& updates) {
    QMetaObject::invokeMethod(m_worker, [w = m_worker, updates]() { w->doSendBreakpoints(updates); }, Qt::QueuedConnection);
}

void GmsDebugClient::setRealtimeUpdate(bool enabled) {
    QMetaObject::invokeMethod(m_worker, [w = m_worker, enabled]() { w->doSetRealtimeUpdate(enabled); }, Qt::QueuedConnection);
}

void GmsDebugClient::setProfilerRecording(bool recording, bool maxSpeed) {
    QMetaObject::invokeMethod(m_worker, [w = m_worker, recording, maxSpeed]() {
        w->doSetProfiler(recording, maxSpeed);
    }, Qt::QueuedConnection);
}

void GmsDebugClient::clearProfilerData() {
    QMetaObject::invokeMethod(m_worker, "doClearProfiler", Qt::QueuedConnection);
}

void GmsDebugClient::requestInstanceById(uint32_t instanceId) {
    QMetaObject::invokeMethod(m_worker, [w = m_worker, instanceId]() {
        w->doRequestInstanceById(instanceId);
    }, Qt::QueuedConnection);
}

void GmsDebugClient::requestInstanceByAddr(uint64_t instancePtr) {
    QMetaObject::invokeMethod(m_worker, [w = m_worker, instancePtr]() {
        w->doRequestInstanceByAddr(instancePtr);
    }, Qt::QueuedConnection);
}

void GmsDebugClient::requestArray(uint64_t arrayPtr, int startRow) {
    QMetaObject::invokeMethod(m_worker, [w = m_worker, arrayPtr, startRow]() {
        w->doRequestArray(arrayPtr, startRow);
    }, Qt::QueuedConnection);
}

void GmsDebugClient::requestDs(GmsDsType dsType, int dsId, int startIndex) {
    QMetaObject::invokeMethod(m_worker, [w = m_worker, dsType, dsId, startIndex]() {
        w->doRequestDs(dsType, dsId, startIndex);
    }, Qt::QueuedConnection);
}

void GmsDebugClient::requestSelectedInstanceUnderCursor() {
    QMetaObject::invokeMethod(m_worker, "doRequestSelectedInstanceUnderCursor", Qt::QueuedConnection);
}

void GmsDebugClient::pokeDsValue(GmsDsType dsType, int dsId, int index1, int index2, const GmsRValue& value) {
    QMetaObject::invokeMethod(m_worker, [w = m_worker, dsType, dsId, index1, index2, value]() {
        w->doPokeDsValue(dsType, dsId, index1, index2, value);
    }, Qt::QueuedConnection);
}

} // namespace gmide

#include "GmsDebugClient.moc"
