#include "formats/ArchiveExtractor.h"

#include <QByteArray>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

extern "C" {
#include "7z.h"
#include "7zAlloc.h"
#include "7zCrc.h"
}

namespace gmide {

namespace {

std::once_flag g_crcInitOnce;
void ensureCrcTable() {
    std::call_once(g_crcInitOnce, []() { CrcGenerateTable(); });
}

// Normalizes archive-relative path and rejects Zip Slip / absolute path traversal.
bool sanitizeRelativePath(QString raw, QString& outClean) {
    raw.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (raw.startsWith(QLatin1Char('/'))) {
        raw.remove(0, 1);
    }
    if (raw.isEmpty()) {
        outClean.clear();
        return true;
    }
    // Reject Windows drive letters like "C:..."
    if (raw.size() >= 2 && raw[1] == QLatin1Char(':')) {
        return false;
    }
    const QStringList parts = raw.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    QStringList safe;
    safe.reserve(parts.size());
    for (const QString& p : parts) {
        if (p == QStringLiteral(".")) continue;
        if (p == QStringLiteral("..")) return false;
        safe.append(p);
    }
    outClean = safe.join(QLatin1Char('/'));
    return true;
}

bool writeExtractedFile(const QString& destRoot,
                        const QString& relPath,
                        const char* data,
                        qsizetype size,
                        QString* errorOut) {
    if (relPath.isEmpty()) return true;
    const QString fullPath = QDir(destRoot).filePath(relPath);
    const QFileInfo fi(fullPath);
    if (!QDir().mkpath(fi.absolutePath())) {
        if (errorOut) *errorOut = QStringLiteral("Unable to create directory: %1").arg(fi.absolutePath());
        return false;
    }
    QSaveFile f(fullPath);
    if (!f.open(QIODevice::WriteOnly)) {
        if (errorOut) *errorOut = QStringLiteral("Unable to write extracted file: %1").arg(fullPath);
        return false;
    }
    if (size > 0 && f.write(data, size) != size) {
        if (errorOut) *errorOut = QStringLiteral("Failed writing extracted file: %1").arg(fullPath);
        return false;
    }
    if (!f.commit()) {
        if (errorOut) *errorOut = QStringLiteral("Failed committing extracted file: %1").arg(fullPath);
        return false;
    }
    return true;
}

// ============================================================================
// 7-Zip (.7z) extraction over in-memory QByteArray (UTF-16 filename + Unicode safe)
// ============================================================================
struct MemoryLookStream {
    ILookInStream vt;
    const Byte* data = nullptr;
    size_t size = 0;
    size_t pos = 0;
};

SRes memStreamLook(ILookInStreamPtr pp, const void** buf, size_t* size) {
    auto* p = const_cast<MemoryLookStream*>(reinterpret_cast<const MemoryLookStream*>(pp));
    size_t rem = (p->pos < p->size) ? (p->size - p->pos) : 0;
    if (*size > rem) *size = rem;
    *buf = p->data + p->pos;
    return SZ_OK;
}

SRes memStreamSkip(ILookInStreamPtr pp, size_t offset) {
    auto* p = const_cast<MemoryLookStream*>(reinterpret_cast<const MemoryLookStream*>(pp));
    p->pos = std::min(p->size, p->pos + offset);
    return SZ_OK;
}

SRes memStreamRead(ILookInStreamPtr pp, void* buf, size_t* size) {
    auto* p = const_cast<MemoryLookStream*>(reinterpret_cast<const MemoryLookStream*>(pp));
    size_t rem = (p->pos < p->size) ? (p->size - p->pos) : 0;
    if (*size > rem) *size = rem;
    if (*size > 0) {
        std::memcpy(buf, p->data + p->pos, *size);
        p->pos += *size;
    }
    return SZ_OK;
}

SRes memStreamSeek(ILookInStreamPtr pp, Int64* pos, ESzSeek origin) {
    auto* p = const_cast<MemoryLookStream*>(reinterpret_cast<const MemoryLookStream*>(pp));
    Int64 next = 0;
    switch (origin) {
    case SZ_SEEK_SET: next = *pos; break;
    case SZ_SEEK_CUR: next = static_cast<Int64>(p->pos) + *pos; break;
    case SZ_SEEK_END: next = static_cast<Int64>(p->size) + *pos; break;
    default: return SZ_ERROR_PARAM;
    }
    if (next < 0) return SZ_ERROR_PARAM;
    p->pos = static_cast<size_t>(std::min<Int64>(next, static_cast<Int64>(p->size)));
    *pos = static_cast<Int64>(p->pos);
    return SZ_OK;
}

QString sresDescription(SRes r) {
    switch (r) {
    case SZ_ERROR_DATA: return QStringLiteral("Corrupted compressed data");
    case SZ_ERROR_MEM: return QStringLiteral("Out of memory");
    case SZ_ERROR_CRC: return QStringLiteral("CRC verification failed");
    case SZ_ERROR_UNSUPPORTED: return QStringLiteral("Unsupported 7-Zip compression method or encrypted archive");
    case SZ_ERROR_NO_ARCHIVE: return QStringLiteral("Not a valid 7-Zip archive");
    case SZ_ERROR_ARCHIVE: return QStringLiteral("Corrupted 7-Zip archive header");
    case SZ_ERROR_INPUT_EOF: return QStringLiteral("Unexpected end of archive");
    default: return QStringLiteral("7-Zip error code %1").arg(r);
    }
}

bool extract7z(const QByteArray& bytes, const QString& destDir, QString* errorOut) {
    ensureCrcTable();

    MemoryLookStream stream{};
    stream.vt.Look = memStreamLook;
    stream.vt.Skip = memStreamSkip;
    stream.vt.Read = memStreamRead;
    stream.vt.Seek = memStreamSeek;
    stream.data = reinterpret_cast<const Byte*>(bytes.constData());
    stream.size = static_cast<size_t>(bytes.size());
    stream.pos = 0;

    ISzAlloc allocImp = {SzAlloc, SzFree};
    ISzAlloc allocTempImp = {SzAllocTemp, SzFreeTemp};

    CSzArEx db;
    SzArEx_Init(&db);
    SRes res = SzArEx_Open(&db, &stream.vt, &allocImp, &allocTempImp);
    if (res != SZ_OK) {
        SzArEx_Free(&db, &allocImp);
        if (errorOut) *errorOut = sresDescription(res);
        return false;
    }

    UInt32 blockIndex = 0xFFFFFFFFu;
    Byte* outBuffer = nullptr;
    size_t outBufferSize = 0;
    std::vector<UInt16> nameBuf;
    bool ok = true;

    for (UInt32 i = 0; i < db.NumFiles; ++i) {
        const size_t nameLen = SzArEx_GetFileNameUtf16(&db, i, nullptr);
        if (nameBuf.size() < nameLen) {
            nameBuf.resize(nameLen);
        }
        SzArEx_GetFileNameUtf16(&db, i, nameBuf.data());
        const QString rawName = QString::fromUtf16(reinterpret_cast<const char16_t*>(nameBuf.data()));

        QString relPath;
        if (!sanitizeRelativePath(rawName, relPath)) {
            if (errorOut) *errorOut = QStringLiteral("Unsafe path in archive: %1").arg(rawName);
            ok = false;
            break;
        }
        if (relPath.isEmpty()) continue;

        if (SzArEx_IsDir(&db, i)) {
            QDir(destDir).mkpath(relPath);
            continue;
        }

        size_t offset = 0;
        size_t outSizeProcessed = 0;
        res = SzArEx_Extract(&db, &stream.vt, i,
                             &blockIndex, &outBuffer, &outBufferSize,
                             &offset, &outSizeProcessed,
                             &allocImp, &allocTempImp);
        if (res != SZ_OK) {
            if (errorOut) {
                *errorOut = QStringLiteral("Failed extracting '%1': %2").arg(relPath, sresDescription(res));
            }
            ok = false;
            break;
        }

        if (!writeExtractedFile(destDir,
                                relPath,
                                reinterpret_cast<const char*>(outBuffer + offset),
                                static_cast<qsizetype>(outSizeProcessed),
                                errorOut)) {
            ok = false;
            break;
        }
    }

    ISzAlloc_Free(&allocImp, outBuffer);
    SzArEx_Free(&db, &allocImp);
    return ok;
}

// ============================================================================
// Self-contained RFC 1951 Raw DEFLATE + PKZIP (.zip) extractor
// ============================================================================
struct BitReader {
    const uint8_t* data = nullptr;
    size_t size = 0;
    size_t bytePos = 0;
    uint32_t bitBuf = 0;
    int bitCount = 0;
    bool overflow = false;

    void fill(int need) {
        while (bitCount < need && bytePos < size) {
            bitBuf |= static_cast<uint32_t>(data[bytePos++]) << bitCount;
            bitCount += 8;
        }
    }

    uint32_t readBits(int n) {
        if (n == 0) return 0;
        fill(n);
        if (bitCount < n) {
            overflow = true;
            return 0;
        }
        const uint32_t v = bitBuf & ((1u << n) - 1u);
        bitBuf >>= n;
        bitCount -= n;
        return v;
    }

    void alignByte() {
        const int drop = bitCount & 7;
        bitBuf >>= drop;
        bitCount -= drop;
    }

    bool readExactBytes(uint8_t* dst, size_t n) {
        alignByte();
        while (bitCount >= 8 && n > 0) {
            *dst++ = static_cast<uint8_t>(bitBuf & 0xFFu);
            bitBuf >>= 8;
            bitCount -= 8;
            --n;
        }
        if (bytePos + n > size) {
            overflow = true;
            return false;
        }
        if (n > 0) {
            std::memcpy(dst, data + bytePos, n);
            bytePos += n;
        }
        return true;
    }
};

struct HuffmanTree {
    static constexpr int kMaxBits = 15;
    std::array<int, kMaxBits + 1> count{};
    std::vector<uint16_t> symbols;

    bool build(const uint8_t* lengths, int numSymbols) {
        count.fill(0);
        for (int i = 0; i < numSymbols; ++i) {
            if (lengths[i] > kMaxBits) return false;
            count[lengths[i]]++;
        }
        if (count[0] == numSymbols) {
            symbols.clear();
            return true;
        }
        int left = 1;
        for (int b = 1; b <= kMaxBits; ++b) {
            left <<= 1;
            left -= count[b];
            if (left < 0) return false;
        }
        std::array<int, kMaxBits + 1> offs{};
        int total = 0;
        for (int b = 1; b <= kMaxBits; ++b) {
            offs[b] = total;
            total += count[b];
        }
        symbols.assign(static_cast<size_t>(total), 0);
        for (int i = 0; i < numSymbols; ++i) {
            if (lengths[i] != 0) {
                symbols[static_cast<size_t>(offs[lengths[i]]++)] = static_cast<uint16_t>(i);
            }
        }
        return true;
    }

    int decode(BitReader& br) const {
        int code = 0;
        int first = 0;
        int index = 0;
        for (int b = 1; b <= kMaxBits; ++b) {
            code |= static_cast<int>(br.readBits(1));
            if (br.overflow) return -1;
            const int cnt = count[b];
            if (code - cnt < first) {
                return symbols[static_cast<size_t>(index + (code - first))];
            }
            index += cnt;
            first = (first + cnt) << 1;
            code <<= 1;
        }
        return -1;
    }
};

bool inflateRawDeflate(const uint8_t* src, size_t srcLen, QByteArray& out, size_t expectedSizeHint) {
    static constexpr uint16_t kLenBase[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
    };
    static constexpr uint8_t kLenExtra[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
    };
    static constexpr uint16_t kDistBase[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
        8193, 12289, 16385, 24577
    };
    static constexpr uint8_t kDistExtra[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
    };
    static constexpr uint8_t kCodeLenOrder[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };

    out.clear();
    if (expectedSizeHint > 0 && expectedSizeHint < (128u * 1024u * 1024u)) {
        out.reserve(static_cast<qsizetype>(expectedSizeHint));
    }

    BitReader br;
    br.data = src;
    br.size = srcLen;

    uint32_t bfinal = 0;
    do {
        bfinal = br.readBits(1);
        const uint32_t btype = br.readBits(2);
        if (br.overflow) return false;

        if (btype == 0) {
            uint8_t hdr[4];
            if (!br.readExactBytes(hdr, 4)) return false;
            const uint16_t len = static_cast<uint16_t>(hdr[0] | (hdr[1] << 8));
            const uint16_t nlen = static_cast<uint16_t>(hdr[2] | (hdr[3] << 8));
            if (static_cast<uint16_t>(len ^ 0xFFFFu) != nlen) return false;
            const qsizetype oldSz = out.size();
            out.resize(oldSz + len);
            if (!br.readExactBytes(reinterpret_cast<uint8_t*>(out.data() + oldSz), len)) {
                return false;
            }
        } else if (btype == 1 || btype == 2) {
            HuffmanTree litTree;
            HuffmanTree distTree;
            if (btype == 1) {
                std::array<uint8_t, 288> litLens{};
                for (int i = 0; i <= 143; ++i) litLens[i] = 8;
                for (int i = 144; i <= 255; ++i) litLens[i] = 9;
                for (int i = 256; i <= 279; ++i) litLens[i] = 7;
                for (int i = 280; i <= 287; ++i) litLens[i] = 8;
                std::array<uint8_t, 32> distLens{};
                distLens.fill(5);
                if (!litTree.build(litLens.data(), 288) || !distTree.build(distLens.data(), 32)) {
                    return false;
                }
            } else {
                const int hlit = static_cast<int>(br.readBits(5)) + 257;
                const int hdist = static_cast<int>(br.readBits(5)) + 1;
                const int hclen = static_cast<int>(br.readBits(4)) + 4;
                if (br.overflow || hlit > 286 || hdist > 30) return false;

                std::array<uint8_t, 19> clLens{};
                for (int i = 0; i < hclen; ++i) {
                    clLens[kCodeLenOrder[i]] = static_cast<uint8_t>(br.readBits(3));
                }
                if (br.overflow) return false;
                HuffmanTree clTree;
                if (!clTree.build(clLens.data(), 19)) return false;

                std::vector<uint8_t> lengths(static_cast<size_t>(hlit + hdist), 0);
                int idx = 0;
                while (idx < hlit + hdist) {
                    const int sym = clTree.decode(br);
                    if (sym < 0) return false;
                    if (sym < 16) {
                        lengths[static_cast<size_t>(idx++)] = static_cast<uint8_t>(sym);
                    } else if (sym == 16) {
                        if (idx == 0) return false;
                        const int rep = static_cast<int>(br.readBits(2)) + 3;
                        const uint8_t prev = lengths[static_cast<size_t>(idx - 1)];
                        if (br.overflow || idx + rep > hlit + hdist) return false;
                        for (int r = 0; r < rep; ++r) lengths[static_cast<size_t>(idx++)] = prev;
                    } else if (sym == 17) {
                        const int rep = static_cast<int>(br.readBits(3)) + 3;
                        if (br.overflow || idx + rep > hlit + hdist) return false;
                        for (int r = 0; r < rep; ++r) lengths[static_cast<size_t>(idx++)] = 0;
                    } else if (sym == 18) {
                        const int rep = static_cast<int>(br.readBits(7)) + 11;
                        if (br.overflow || idx + rep > hlit + hdist) return false;
                        for (int r = 0; r < rep; ++r) lengths[static_cast<size_t>(idx++)] = 0;
                    } else {
                        return false;
                    }
                }
                if (!litTree.build(lengths.data(), hlit) ||
                    !distTree.build(lengths.data() + hlit, hdist)) {
                    return false;
                }
            }

            for (;;) {
                const int sym = litTree.decode(br);
                if (sym < 0) return false;
                if (sym < 256) {
                    out.append(static_cast<char>(sym));
                } else if (sym == 256) {
                    break;
                } else if (sym <= 285) {
                    const int li = sym - 257;
                    const uint32_t length = kLenBase[li] + br.readBits(kLenExtra[li]);
                    const int dsym = distTree.decode(br);
                    if (dsym < 0 || dsym >= 30 || br.overflow) return false;
                    const uint32_t dist = kDistBase[dsym] + br.readBits(kDistExtra[dsym]);
                    if (br.overflow || dist == 0 || dist > static_cast<uint32_t>(out.size())) {
                        return false;
                    }
                    const qsizetype oldSz = out.size();
                    out.resize(oldSz + static_cast<qsizetype>(length));
                    char* dst = out.data() + oldSz;
                    const char* copySrc = dst - dist;
                    for (uint32_t k = 0; k < length; ++k) {
                        dst[k] = copySrc[k];
                    }
                } else {
                    return false;
                }
            }
        } else {
            return false;
        }
    } while (!bfinal);

    return true;
}

uint16_t readU16LE(const char* p) {
    uint16_t v = 0;
    std::memcpy(&v, p, 2);
    return qFromLittleEndian(v);
}

uint32_t readU32LE(const char* p) {
    uint32_t v = 0;
    std::memcpy(&v, p, 4);
    return qFromLittleEndian(v);
}

bool extractZip(const QByteArray& bytes, const QString& destDir, QString* errorOut) {
    ensureCrcTable();
    const qsizetype total = bytes.size();
    if (total < 22) {
        if (errorOut) *errorOut = QStringLiteral("Invalid ZIP archive (file too small).");
        return false;
    }

    const char* raw = bytes.constData();
    // Locate End of Central Directory record (0x06054B50)
    const qsizetype minOff = qMax<qsizetype>(0, total - 65557);
    qsizetype eocdOff = -1;
    for (qsizetype off = total - 22; off >= minOff; --off) {
        if (readU32LE(raw + off) == 0x06054B50u) {
            const uint16_t commentLen = readU16LE(raw + off + 20);
            if (off + 22 + commentLen == total) {
                eocdOff = off;
                break;
            }
        }
    }
    if (eocdOff < 0) {
        if (errorOut) *errorOut = QStringLiteral("Invalid ZIP archive (missing End of Central Directory).");
        return false;
    }

    const uint16_t entryCount = readU16LE(raw + eocdOff + 10);
    const uint32_t cdSize = readU32LE(raw + eocdOff + 12);
    const uint32_t cdOff = readU32LE(raw + eocdOff + 16);
    if (static_cast<qsizetype>(cdOff) + static_cast<qsizetype>(cdSize) > total) {
        if (errorOut) *errorOut = QStringLiteral("Corrupted ZIP central directory bounds.");
        return false;
    }

    qsizetype pos = static_cast<qsizetype>(cdOff);
    for (uint16_t i = 0; i < entryCount; ++i) {
        if (pos + 46 > total || readU32LE(raw + pos) != 0x02014B50u) {
            if (errorOut) *errorOut = QStringLiteral("Corrupted ZIP central directory entry.");
            return false;
        }
        const uint16_t flags = readU16LE(raw + pos + 8);
        const uint16_t method = readU16LE(raw + pos + 10);
        const uint32_t expectedCrc = readU32LE(raw + pos + 16);
        const uint32_t compSize = readU32LE(raw + pos + 20);
        const uint32_t uncompSize = readU32LE(raw + pos + 24);
        const uint16_t nameLen = readU16LE(raw + pos + 28);
        const uint16_t extraLen = readU16LE(raw + pos + 30);
        const uint16_t commentLen = readU16LE(raw + pos + 32);
        const uint32_t localOff = readU32LE(raw + pos + 42);

        if (pos + 46 + nameLen + extraLen + commentLen > total) {
            if (errorOut) *errorOut = QStringLiteral("Truncated ZIP entry metadata.");
            return false;
        }

        const QByteArray nameBytes(raw + pos + 46, nameLen);
        const QString rawName = (flags & 0x0800u) ? QString::fromUtf8(nameBytes) : QString::fromLatin1(nameBytes);
        pos += 46 + nameLen + extraLen + commentLen;

        if ((flags & 0x0001u) != 0) {
            if (errorOut) *errorOut = QStringLiteral("Encrypted ZIP entries are not supported: %1").arg(rawName);
            return false;
        }

        const bool isDir = rawName.endsWith(QLatin1Char('/')) || rawName.endsWith(QLatin1Char('\\'));
        QString relPath;
        if (!sanitizeRelativePath(rawName, relPath)) {
            if (errorOut) *errorOut = QStringLiteral("Unsafe path in ZIP archive: %1").arg(rawName);
            return false;
        }
        if (relPath.isEmpty()) continue;

        if (isDir) {
            QDir(destDir).mkpath(relPath);
            continue;
        }

        if (static_cast<qsizetype>(localOff) + 30 > total || readU32LE(raw + localOff) != 0x04034B50u) {
            if (errorOut) *errorOut = QStringLiteral("Corrupted ZIP local file header for '%1'.").arg(relPath);
            return false;
        }
        const uint16_t localNameLen = readU16LE(raw + localOff + 26);
        const uint16_t localExtraLen = readU16LE(raw + localOff + 28);
        const qsizetype dataStart = static_cast<qsizetype>(localOff) + 30 + localNameLen + localExtraLen;
        if (dataStart + static_cast<qsizetype>(compSize) > total) {
            if (errorOut) *errorOut = QStringLiteral("Truncated ZIP payload for '%1'.").arg(relPath);
            return false;
        }

        QByteArray fileData;
        if (method == 0) {
            fileData = QByteArray::fromRawData(raw + dataStart, static_cast<qsizetype>(compSize));
        } else if (method == 8) {
            if (!inflateRawDeflate(reinterpret_cast<const uint8_t*>(raw + dataStart),
                                   compSize,
                                   fileData,
                                   uncompSize)) {
                if (errorOut) *errorOut = QStringLiteral("Failed decompressing ZIP entry '%1'.").arg(relPath);
                return false;
            }
        } else {
            if (errorOut) {
                *errorOut = QStringLiteral("Unsupported ZIP compression method (%1) for '%2'.")
                                .arg(method)
                                .arg(relPath);
            }
            return false;
        }

        if (static_cast<uint32_t>(fileData.size()) != uncompSize) {
            if (errorOut) *errorOut = QStringLiteral("Size mismatch extracting ZIP entry '%1'.").arg(relPath);
            return false;
        }
        const uint32_t actualCrc = CrcCalc(fileData.constData(), static_cast<size_t>(fileData.size()));
        if (actualCrc != expectedCrc) {
            if (errorOut) *errorOut = QStringLiteral("CRC-32 mismatch extracting ZIP entry '%1'.").arg(relPath);
            return false;
        }

        if (!writeExtractedFile(destDir, relPath, fileData.constData(), fileData.size(), errorOut)) {
            return false;
        }
    }

    return true;
}

} // namespace

bool ArchiveExtractor::extractToDirectory(const QString& archivePath,
                                          const QString& destDir,
                                          QString* errorOut) {
    QFile f(archivePath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (errorOut) *errorOut = QStringLiteral("Unable to open archive: %1").arg(archivePath);
        return false;
    }
    const QByteArray bytes = f.readAll();
    if (bytes.size() < 6) {
        if (errorOut) *errorOut = QStringLiteral("Archive file is empty or truncated.");
        return false;
    }
    if (!QDir().mkpath(destDir)) {
        if (errorOut) *errorOut = QStringLiteral("Unable to create extraction directory: %1").arg(destDir);
        return false;
    }

    static constexpr unsigned char k7zMagic[6] = {0x37, 0x7A, 0xBC, 0xAF, 0x27, 0x1C};
    if (std::memcmp(bytes.constData(), k7zMagic, 6) == 0) {
        return extract7z(bytes, destDir, errorOut);
    }

    if (bytes.size() >= 4 &&
        static_cast<unsigned char>(bytes[0]) == 0x50 &&
        static_cast<unsigned char>(bytes[1]) == 0x4B &&
        ((static_cast<unsigned char>(bytes[2]) == 0x03 && static_cast<unsigned char>(bytes[3]) == 0x04) ||
         (static_cast<unsigned char>(bytes[2]) == 0x05 && static_cast<unsigned char>(bytes[3]) == 0x06))) {
        return extractZip(bytes, destDir, errorOut);
    }

    if (errorOut) {
        *errorOut = QStringLiteral("Unsupported archive format (expected a 7-Zip or ZIP .gmez package).");
    }
    return false;
}

bool ArchiveExtractor::createZipFromDirectory(const QString& sourceDir,
                                              const QString& zipPath,
                                              QString* errorOut) {
    ensureCrcTable();

    const QDir rootDir(sourceDir);
    if (!rootDir.exists()) {
        if (errorOut) *errorOut = QStringLiteral("Source directory does not exist: %1").arg(sourceDir);
        return false;
    }

    QStringList relFiles;
    QDirIterator it(sourceDir, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString absPath = it.next();
        QString rel = rootDir.relativeFilePath(absPath);
        rel.replace(QLatin1Char('\\'), QLatin1Char('/'));
        if (!rel.isEmpty()) relFiles.append(rel);
    }
    relFiles.sort(Qt::CaseInsensitive);

    const QFileInfo outInfo(zipPath);
    if (!QDir().mkpath(outInfo.absolutePath())) {
        if (errorOut) *errorOut = QStringLiteral("Unable to create output directory for ZIP: %1").arg(zipPath);
        return false;
    }

    QSaveFile out(zipPath);
    if (!out.open(QIODevice::WriteOnly)) {
        if (errorOut) *errorOut = QStringLiteral("Unable to open ZIP for writing: %1").arg(zipPath);
        return false;
    }

    auto appendU16 = [](QByteArray& buf, uint16_t v) {
        char b[2];
        qToLittleEndian(v, b);
        buf.append(b, 2);
    };
    auto appendU32 = [](QByteArray& buf, uint32_t v) {
        char b[4];
        qToLittleEndian(v, b);
        buf.append(b, 4);
    };

    struct CentralEntry {
        QByteArray nameUtf8;
        uint16_t method = 0;
        uint16_t dosTime = 0;
        uint16_t dosDate = 0;
        uint32_t crc32 = 0;
        uint32_t compSize = 0;
        uint32_t uncompSize = 0;
        uint32_t localHeaderOffset = 0;
    };
    std::vector<CentralEntry> entries;
    entries.reserve(static_cast<size_t>(relFiles.size()));

    uint64_t offset = 0;
    for (const QString& rel : relFiles) {
        const QString absPath = rootDir.filePath(rel);
        QFile f(absPath);
        if (!f.open(QIODevice::ReadOnly)) {
            if (errorOut) *errorOut = QStringLiteral("Unable to read file for ZIP: %1").arg(absPath);
            return false;
        }
        const QByteArray raw = f.readAll();
        const uint32_t uncompSize = static_cast<uint32_t>(raw.size());
        const uint32_t crc = CrcCalc(raw.constData(), static_cast<size_t>(raw.size()));

        // Convert mtime to MS-DOS date/time
        const QDateTime dt = QFileInfo(absPath).lastModified().toLocalTime();
        const QDate d = dt.date();
        const QTime t = dt.time();
        const uint16_t dosDate = static_cast<uint16_t>(
            ((qBound(1980, d.year(), 2107) - 1980) << 9) | (d.month() << 5) | d.day());
        const uint16_t dosTime = static_cast<uint16_t>(
            (t.hour() << 11) | (t.minute() << 5) | (t.second() / 2));

        uint16_t method = 0; // Store
        QByteArray payload = raw;
        if (raw.size() > 32) {
            // qCompress outputs [4-byte BE size][2-byte zlib hdr][raw DEFLATE][4-byte Adler32]
            const QByteArray z = qCompress(raw, 6);
            if (z.size() > 10) {
                const int rawDeflateLen = z.size() - 10;
                if (rawDeflateLen < raw.size()) {
                    method = 8; // Deflate
                    payload = QByteArray(z.constData() + 6, rawDeflateLen);
                }
            }
        }

        if (offset > 0xFFFFFFFFull) {
            if (errorOut) *errorOut = QStringLiteral("ZIP archive exceeds 4 GiB standard limit.");
            return false;
        }

        CentralEntry ce;
        ce.nameUtf8 = rel.toUtf8();
        ce.method = method;
        ce.dosTime = dosTime;
        ce.dosDate = dosDate;
        ce.crc32 = crc;
        ce.compSize = static_cast<uint32_t>(payload.size());
        ce.uncompSize = uncompSize;
        ce.localHeaderOffset = static_cast<uint32_t>(offset);

        QByteArray lfh;
        lfh.reserve(30 + ce.nameUtf8.size());
        appendU32(lfh, 0x04034B50u); // Local file header signature
        appendU16(lfh, 20);          // Version needed to extract (2.0)
        appendU16(lfh, 0x0800u);     // General purpose bit flag (UTF-8 filename)
        appendU16(lfh, ce.method);
        appendU16(lfh, ce.dosTime);
        appendU16(lfh, ce.dosDate);
        appendU32(lfh, ce.crc32);
        appendU32(lfh, ce.compSize);
        appendU32(lfh, ce.uncompSize);
        appendU16(lfh, static_cast<uint16_t>(ce.nameUtf8.size()));
        appendU16(lfh, 0);           // Extra field length
        lfh.append(ce.nameUtf8);

        if (out.write(lfh) != lfh.size() || out.write(payload) != payload.size()) {
            if (errorOut) *errorOut = QStringLiteral("Failed writing ZIP entry: %1").arg(rel);
            return false;
        }
        offset += static_cast<uint64_t>(lfh.size()) + static_cast<uint64_t>(payload.size());
        entries.push_back(std::move(ce));
    }

    const uint64_t cdOffset = offset;
    QByteArray cd;
    for (const auto& ce : entries) {
        appendU32(cd, 0x02014B50u); // Central file header signature
        appendU16(cd, 20);          // Version made by
        appendU16(cd, 20);          // Version needed to extract
        appendU16(cd, 0x0800u);     // UTF-8 filename flag
        appendU16(cd, ce.method);
        appendU16(cd, ce.dosTime);
        appendU16(cd, ce.dosDate);
        appendU32(cd, ce.crc32);
        appendU32(cd, ce.compSize);
        appendU32(cd, ce.uncompSize);
        appendU16(cd, static_cast<uint16_t>(ce.nameUtf8.size()));
        appendU16(cd, 0);           // Extra length
        appendU16(cd, 0);           // Comment length
        appendU16(cd, 0);           // Disk number start
        appendU16(cd, 0);           // Internal file attributes
        appendU32(cd, 0);           // External file attributes
        appendU32(cd, ce.localHeaderOffset);
        cd.append(ce.nameUtf8);
    }

    QByteArray eocd;
    appendU32(eocd, 0x06054B50u); // End of central directory signature
    appendU16(eocd, 0);           // Disk number
    appendU16(eocd, 0);           // Start disk
    appendU16(eocd, static_cast<uint16_t>(entries.size()));
    appendU16(eocd, static_cast<uint16_t>(entries.size()));
    appendU32(eocd, static_cast<uint32_t>(cd.size()));
    appendU32(eocd, static_cast<uint32_t>(cdOffset));
    appendU16(eocd, 0);           // Comment length

    if (out.write(cd) != cd.size() || out.write(eocd) != eocd.size() || !out.commit()) {
        if (errorOut) *errorOut = QStringLiteral("Failed committing ZIP archive: %1").arg(zipPath);
        return false;
    }
    return true;
}

} // namespace gmide
