#pragma once

#include <QString>

namespace gmide {

// Self-contained cross-platform archive extractor supporting:
//   - 7-Zip (.7z) archives (standard GMS 1.4 .gmez / .gmz format, via public-domain LZMA SDK)
//   - PKZIP (.zip) archives (Store + RFC 1951 Deflate, used by community/third-party .gmez tools)
// Automatically detects format by magic bytes and rejects path-traversal entries.
class ArchiveExtractor {
public:
    static bool extractToDirectory(const QString& archivePath,
                                   const QString& destDir,
                                   QString* errorOut = nullptr);
};

} // namespace gmide
