#include "compiler/backends/gms14/Gms14IffBackend.h"
#include "compiler/assets/AudioTranscoder.h"
#include "compiler/assets/ShaderTranspiler.h"
#include "compiler/assets/TexturePacker.h"
#include "compiler/backends/gms14/GmlVmCodegen.h"
#include "compiler/backends/gms14/IffWriter.h"
#include "compiler/frontend/DnDTranspiler.h"
#include "compiler/frontend/GmlBuiltins.h"
#include "compiler/frontend/GmlLexer.h"
#include "compiler/frontend/GmlParser.h"
#include "formats/FontAtlasBaker.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QThread>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace gmide::compiler {

namespace {

bool parseOptBool(const GmsConfig* cfg, const QString& key, bool def) {
    if (!cfg) return def;
    const QString v = cfg->optionValue(key);
    if (v.isEmpty()) return def;
    const QString low = v.trimmed().toLower();
    if (low == QStringLiteral("true") || low == QStringLiteral("-1") || low == QStringLiteral("1")) return true;
    if (low == QStringLiteral("false") || low == QStringLiteral("0")) return false;
    return def;
}

int parseOptInt(const GmsConfig* cfg, const QString& key, int def) {
    if (!cfg) return def;
    const QString v = cfg->optionValue(key);
    if (v.isEmpty()) return def;
    bool ok = false;
    const int n = v.trimmed().toInt(&ok);
    return ok ? n : def;
}

QString parseOptStr(const GmsConfig* cfg, const QString& key, const QString& def) {
    if (!cfg) return def;
    const QString v = cfg->optionValue(key);
    return v.isEmpty() ? def : v;
}

uint32_t swapRedBlueKeepAlpha(uint32_t c) noexcept {
    return (c & 0xFF00FF00u) | ((c & 0x000000FFu) << 16) | ((c & 0x00FF0000u) >> 16);
}

QString sanitizeGameName(const QString& raw) {
    QString out;
    out.reserve(raw.size());
    for (const QChar ch : raw) {
        if (ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('-')) {
            out.append(ch);
        } else if (ch.isSpace()) {
            out.append(QLatin1Char('_'));
        }
    }
    return out.isEmpty() ? QStringLiteral("game") : out;
}

// Builds 1-bit MSB-first collision mask matching GMS 1.4 GMSprite::CreateMask / MergeMask
std::vector<uint8_t> buildCollisionMask(const QImage& frame, int width, int height,
                                        int bboxLeft, int bboxRight, int bboxTop, int bboxBottom,
                                        int colKind, int tolerance) {
    const int stride = (width + 7) / 8;
    std::vector<uint8_t> mask(static_cast<size_t>(stride) * static_cast<size_t>(height), 0);
    if (width <= 0 || height <= 0 || frame.isNull()) {
        return mask;
    }

    const QImage argb = (frame.format() == QImage::Format_ARGB32)
                            ? frame
                            : frame.convertToFormat(QImage::Format_ARGB32);

    const int left = std::clamp(bboxLeft, 0, std::min(width, argb.width()) - 1);
    const int right = std::clamp(bboxRight, left, std::min(width, argb.width()) - 1);
    const int top = std::clamp(bboxTop, 0, std::min(height, argb.height()) - 1);
    const int bottom = std::clamp(bboxBottom, top, std::min(height, argb.height()) - 1);

    if (colKind == 0 || colKind == 4) {
        // Precise alpha mask
        for (int y = top; y <= bottom; ++y) {
            const auto* row = reinterpret_cast<const uint32_t*>(argb.constScanLine(y));
            uint8_t* dstRow = mask.data() + static_cast<size_t>(y) * static_cast<size_t>(stride);
            for (int x = left; x <= right; ++x) {
                const int alpha = static_cast<int>((row[x] >> 24) & 0xFFu);
                if (alpha > tolerance) {
                    dstRow[x >> 3] |= static_cast<uint8_t>(1u << (7 - (x & 7)));
                }
            }
        }
    } else if (colKind == 2) {
        // Ellipse
        const float cx = static_cast<float>((bboxLeft + bboxRight) / 2);
        const float cy = static_cast<float>((bboxBottom + bboxTop) / 2);
        const float rx = cx - static_cast<float>(bboxLeft) + 0.5f;
        const float ry = cy - static_cast<float>(bboxTop) + 0.5f;
        if (rx > 0.0f && ry > 0.0f) {
            for (int y = top; y <= bottom; ++y) {
                const float dy = (static_cast<float>(y) - cy) / ry;
                uint8_t* dstRow = mask.data() + static_cast<size_t>(y) * static_cast<size_t>(stride);
                for (int x = left; x <= right; ++x) {
                    const float dx = (static_cast<float>(x) - cx) / rx;
                    if (dx * dx + dy * dy <= 1.0f) {
                        dstRow[x >> 3] |= static_cast<uint8_t>(1u << (7 - (x & 7)));
                    }
                }
            }
        }
    } else if (colKind == 3) {
        // Diamond
        const float cx = static_cast<float>((bboxLeft + bboxRight) / 2);
        const float cy = static_cast<float>((bboxBottom + bboxTop) / 2);
        const float rx = cx - static_cast<float>(bboxLeft) + 0.5f;
        const float ry = cy - static_cast<float>(bboxTop) + 0.5f;
        if (rx > 0.0f && ry > 0.0f) {
            for (int y = top; y <= bottom; ++y) {
                const float dy = std::abs((static_cast<float>(y) - cy) / ry);
                uint8_t* dstRow = mask.data() + static_cast<size_t>(y) * static_cast<size_t>(stride);
                for (int x = left; x <= right; ++x) {
                    const float dx = std::abs((static_cast<float>(x) - cx) / rx);
                    if (dx + dy <= 1.0f) {
                        dstRow[x >> 3] |= static_cast<uint8_t>(1u << (7 - (x & 7)));
                    }
                }
            }
        }
    } else {
        // Rectangle / Rotated Rectangle (colKind 1 or 5)
        for (int y = top; y <= bottom; ++y) {
            uint8_t* dstRow = mask.data() + static_cast<size_t>(y) * static_cast<size_t>(stride);
            for (int x = left; x <= right; ++x) {
                dstRow[x >> 3] |= static_cast<uint8_t>(1u << (7 - (x & 7)));
            }
        }
    }
    return mask;
}

void mergeCollisionMask(std::vector<uint8_t>& base, const std::vector<uint8_t>& other) {
    const size_t n = std::min(base.size(), other.size());
    for (size_t i = 0; i < n; ++i) {
        base[i] |= other[i];
    }
}

void collectTreeLeafOrder(const ResourceTreeNode& node, QStringList& outNames) {
    for (const auto& ch : node.children) {
        if (ch.isGroup) {
            collectTreeLeafOrder(ch, outNames);
        } else if (!ch.name.isEmpty()) {
            outNames.append(ch.name);
        }
    }
}

int mapSpriteCollisionType(int colKind) noexcept {
    // Matches GMS 1.4 GMSprite::CollisionType:
    //   0 = AXIS_ALIGNED_RECT, 1 = PRECISE, 2 = ROTATED_RECT
    if (colKind == 1) return 0;
    if (colKind == 5) return 2;
    return 1;
}

// Fast pre-scan for `globalvar` and `enum` declarations so they resolve regardless of script/event order
void prescanGlobalDecls(std::string_view src, CompileSymbolTable& symbols) {
    if (src.find("globalvar") == std::string_view::npos && src.find("enum") == std::string_view::npos) {
        return;
    }
    QVector<CompileDiagnostic> dummyDiags;
    const auto toks = GmlLexer::tokenize(src, QString(), dummyDiags);
    for (size_t i = 0; i + 1 < toks.size(); ++i) {
        if (toks[i].kind == TokenKind::KwGlobalVar) {
            size_t j = i + 1;
            while (j < toks.size() && toks[j].kind == TokenKind::Identifier) {
                symbols.globalVars.insert(std::string(toks[j].lexeme));
                ++j;
                if (j < toks.size() && toks[j].kind == TokenKind::Comma) {
                    ++j;
                } else {
                    break;
                }
            }
            i = j;
        } else if (toks[i].kind == TokenKind::KwEnum &&
                   i + 2 < toks.size() &&
                   toks[i + 1].kind == TokenKind::Identifier &&
                   toks[i + 2].kind == TokenKind::LBrace) {
            const std::string enumName(toks[i + 1].lexeme);
            auto& members = symbols.enums[enumName];
            int64_t nextVal = 0;
            size_t j = i + 3;
            while (j < toks.size() && toks[j].kind != TokenKind::RBrace && toks[j].kind != TokenKind::Eof) {
                if (toks[j].kind == TokenKind::Identifier) {
                    const std::string mname(toks[j].lexeme);
                    ++j;
                    if (j + 1 < toks.size() && toks[j].kind == TokenKind::Assign) {
                        ++j;
                        bool neg = false;
                        if (j < toks.size() && toks[j].kind == TokenKind::Minus) {
                            neg = true;
                            ++j;
                        }
                        if (j < toks.size() && toks[j].kind == TokenKind::Number) {
                            const int64_t v = toks[j].isInt64 ? toks[j].int64Value
                                                              : static_cast<int64_t>(toks[j].numberValue);
                            nextVal = neg ? -v : v;
                            ++j;
                        }
                    }
                    members[mname] = nextVal++;
                }
                if (j < toks.size() && toks[j].kind == TokenKind::Comma) {
                    ++j;
                } else {
                    break;
                }
            }
            i = j;
        }
    }
}

struct CompiledScriptEntry {
    QString name;
    int32_t codeIdx = -1;
};

struct CompiledEventEntry {
    int32_t subType = 0;
    int32_t codeIdx = -1;
};

struct CompiledMomentEntry {
    int32_t step = 0;
    int32_t codeIdx = -1;
};

bool maskAllowsTarget(const QMap<QString, qint64>& masks, const QString& cfgName, qint64 targetMask) {
    if (masks.isEmpty()) return true;
    auto it = masks.constFind(cfgName);
    if (it == masks.constEnd()) {
        it = masks.constFind(QStringLiteral("Default"));
    }
    if (it == masks.constEnd()) return true;
    return (it.value() & targetMask) != 0;
}

QString resolveExtensionSourceFile(const Project& project, const ExtensionResource& ext, const QString& filename) {
    if (!ext.payloadSourceDir.isEmpty()) {
        const QString p = QDir(ext.payloadSourceDir).filePath(filename);
        if (QFileInfo::exists(p)) return p;
    }
    if (!project.filePath.isEmpty()) {
        const QDir projDir = QFileInfo(project.filePath).absoluteDir();
        const QString p1 = projDir.filePath(QStringLiteral("extensions/%1/%2").arg(ext.name, filename));
        if (QFileInfo::exists(p1)) return p1;
        const QString p2 = projDir.filePath(QStringLiteral("extensions/%1").arg(filename));
        if (QFileInfo::exists(p2)) return p2;
    }
    return {};
}

} // namespace

bool Gms14IffBackend::supportsDialect(ProjectDialect dialect) const {
    return dialect == ProjectDialect::GMS14;
}

CompileResult Gms14IffBackend::compile(const Project& project, const CompileOptions& options) {
    QElapsedTimer totalTimer;
    totalTimer.start();

    CompileResult result;
    auto log = [&](const QString& msg) {
        if (options.onLog) options.onLog(msg);
    };

    const QString gameName = sanitizeGameName(options.gameName.isEmpty() ? project.projectName : options.gameName);
    const QString cfgName = options.configName.isEmpty() ? project.activeConfigName : options.configName;
    const GmsConfig* activeCfg = nullptr;
    int activeCfgIndex = 0;
    for (int ci = 0; ci < project.gmsConfigs.size(); ++ci) {
        if (project.gmsConfigs[ci].name == cfgName) {
            activeCfg = &project.gmsConfigs[ci];
            activeCfgIndex = ci;
            break;
        }
    }
    if (!activeCfg && !project.gmsConfigs.isEmpty()) {
        activeCfg = &project.gmsConfigs.first();
        activeCfgIndex = 0;
    }

    const QString outDir = options.outputDir.isEmpty() ? QDir::currentPath() : options.outputDir;
    QDir().mkpath(outDir);

    // ------------------------------------------------------------------------
    // 1. Gather dense resource arrays & O(1) name -> dense index maps
    // ------------------------------------------------------------------------
    QElapsedTimer assetTimer;
    assetTimer.start();

    QVector<const SpriteResource*> sprites;
    QVector<const SoundResource*> sounds;
    QVector<const BackgroundResource*> backgrounds;
    QVector<const PathResource*> paths;
    QVector<const ScriptResource*> scripts;
    QVector<const ShaderResource*> shaders;
    QVector<FontResource> fonts; // Value copies so unbaked fonts can be baked cleanly
    QVector<const TimelineResource*> timelines;
    QVector<const ObjectResource*> objects;
    QVector<const RoomResource*> rooms;

    std::unordered_map<std::string, int32_t> spriteIndex;
    std::unordered_map<std::string, int32_t> bgIndex;
    std::unordered_map<std::string, int32_t> objIndex;
    std::unordered_map<std::string, int32_t> roomIndex;

    for (int i = 0; i < project.sprites.slotCount(); ++i) {
        if (const auto* r = project.sprites.atSlot(i)) {
            spriteIndex[r->name.toStdString()] = static_cast<int32_t>(sprites.size());
            sprites.append(r);
        }
    }
    for (int i = 0; i < project.sounds.slotCount(); ++i) {
        if (const auto* r = project.sounds.atSlot(i)) sounds.append(r);
    }
    for (int i = 0; i < project.backgrounds.slotCount(); ++i) {
        if (const auto* r = project.backgrounds.atSlot(i)) {
            bgIndex[r->name.toStdString()] = static_cast<int32_t>(backgrounds.size());
            backgrounds.append(r);
        }
    }
    for (int i = 0; i < project.paths.slotCount(); ++i) {
        if (const auto* r = project.paths.atSlot(i)) paths.append(r);
    }
    for (int i = 0; i < project.scripts.slotCount(); ++i) {
        if (const auto* r = project.scripts.atSlot(i)) scripts.append(r);
    }
    for (int i = 0; i < project.shaders.slotCount(); ++i) {
        if (const auto* r = project.shaders.atSlot(i)) shaders.append(r);
    }
    auto isCancelled = [&]() -> bool {
        return options.cancelRequested && options.cancelRequested->load(std::memory_order_relaxed);
    };

    for (int i = 0; i < project.fonts.slotCount(); ++i) {
        if (const auto* r = project.fonts.atSlot(i)) {
            FontResource copy = *r;
            if (copy.atlasDirty || copy.atlasImage.isNull() || copy.glyphs.isEmpty()) {
                if (qApp && QThread::currentThread() != qApp->thread()) {
                    QMetaObject::invokeMethod(qApp, [&copy]() {
                        FontAtlasBaker::bake(copy);
                    }, Qt::BlockingQueuedConnection);
                } else {
                    FontAtlasBaker::bake(copy);
                }
            }
            fonts.append(std::move(copy));
        }
    }
    for (int i = 0; i < project.timelines.slotCount(); ++i) {
        if (const auto* r = project.timelines.atSlot(i)) timelines.append(r);
    }
    for (int i = 0; i < project.objects.slotCount(); ++i) {
        if (const auto* r = project.objects.atSlot(i)) {
            objIndex[r->name.toStdString()] = static_cast<int32_t>(objects.size());
            objects.append(r);
        }
    }
    for (int i = 0; i < project.rooms.slotCount(); ++i) {
        if (const auto* r = project.rooms.atSlot(i)) {
            roomIndex[r->name.toStdString()] = static_cast<int32_t>(rooms.size());
            rooms.append(r);
        }
    }

    if (rooms.isEmpty()) {
        result.diagnostics.append({DiagnosticSeverity::Error, QString(), 0, 0,
                                   QStringLiteral("Project must contain at least one room to build.")});
        return result;
    }

    // Room order matches Resource Tree depth-first order (exact GMS 1.4 starting room behavior)
    QVector<int32_t> roomOrder;
    QSet<int32_t> seenRooms;
    if (const auto* rmTree = project.findCategoryTree(ResourceCategory::Rooms)) {
        QStringList leafNames;
        collectTreeLeafOrder(*rmTree, leafNames);
        for (const QString& nm : leafNames) {
            auto it = roomIndex.find(nm.toStdString());
            if (it != roomIndex.end() && !seenRooms.contains(it->second)) {
                roomOrder.append(it->second);
                seenRooms.insert(it->second);
            }
        }
    }
    for (int32_t i = 0; i < rooms.size(); ++i) {
        if (!seenRooms.contains(i)) {
            roomOrder.append(i);
        }
    }

    auto findIdx = [](const std::unordered_map<std::string, int32_t>& m, const QString& name, int32_t defVal) -> int32_t {
        if (name.isEmpty()) return defVal;
        auto it = m.find(name.toStdString());
        return (it != m.end()) ? it->second : defVal;
    };

    // ------------------------------------------------------------------------
    // 2. Register all sprite frames, backgrounds & font atlases into TexturePacker
    // ------------------------------------------------------------------------
    TexturePacker packer;
    QVector<QVector<int>> spriteFrameTpags(sprites.size());
    for (int i = 0; i < sprites.size(); ++i) {
        const SpriteResource* sp = sprites[i];
        TextureItemOptions topts;
        topts.textureGroup = sp->textureGroups.isEmpty() ? 0 : sp->textureGroups.first();
        topts.cropTransparent = true;
        topts.borderH = 2;
        topts.borderV = 2;
        topts.repeatBorder = true;
        topts.tileH = sp->hTile;
        topts.tileV = sp->vTile;
        topts.separatePage = sp->for3D;

        spriteFrameTpags[i].reserve(sp->frames.size());
        for (const QImage& fr : sp->frames) {
            spriteFrameTpags[i].append(packer.addImage(fr, topts));
        }
    }

    QVector<int> bgTpags(backgrounds.size(), -1);
    for (int i = 0; i < backgrounds.size(); ++i) {
        const BackgroundResource* bg = backgrounds[i];
        TextureItemOptions topts;
        topts.textureGroup = bg->textureGroups.isEmpty() ? 0 : bg->textureGroups.first();
        topts.cropTransparent = !bg->isTileset; // Tilesets MUST keep exact (xo, yo) coordinates
        topts.borderH = 2;
        topts.borderV = 2;
        topts.repeatBorder = true;
        topts.tileH = bg->hTile;
        topts.tileV = bg->vTile;
        topts.separatePage = bg->for3D;
        bgTpags[i] = packer.addImage(bg->image, topts);
    }

    QVector<int> fontTpags(fonts.size(), -1);
    for (int i = 0; i < fonts.size(); ++i) {
        const FontResource& fn = fonts[i];
        TextureItemOptions topts;
        topts.textureGroup = fn.texGroups.isEmpty() ? 0 : fn.texGroups.first();
        topts.cropTransparent = false; // Glyph coordinates reference atlas origin directly
        topts.borderH = 1;
        topts.borderV = 1;
        topts.repeatBorder = false;
        fontTpags[i] = packer.addImage(fn.atlasImage, topts);
    }

    QElapsedTimer texTimer;
    texTimer.start();
    const int texPageLimit = parseOptInt(activeCfg, QStringLiteral("option_windows_texture_page"),
                                         options.texturePageSize > 0 ? options.texturePageSize : 2048);
    if (!packer.pack(texPageLimit, options.maxThreads, options.cacheDir)) {
        result.diagnostics.append({DiagnosticSeverity::Error, QString(), 0, 0,
                                   QStringLiteral("Texture packing failed.")});
        return result;
    }
    result.texturePackMs = texTimer.elapsed();
    result.texturePageCount = packer.pages().size();
    result.tpagEntryCount = packer.tpagEntries().size();

    if (isCancelled()) {
        result.diagnostics.append({DiagnosticSeverity::Info, QString(), 0, 0, QStringLiteral("Build cancelled.")});
        result.elapsedMs = totalTimer.elapsed();
        return result;
    }

    if (options.verbose) {
        log(QStringLiteral("Packed %1 unique image(s) -> %2 TPAG entry(ies) across %3 texture page(s) in %4 ms%5.")
                .arg(packer.uniqueRectCount())
                .arg(result.tpagEntryCount)
                .arg(result.texturePageCount)
                .arg(result.texturePackMs)
                .arg(packer.wasCacheHit() ? QStringLiteral(" (cache hit)") : QString()));
    }

    // ------------------------------------------------------------------------
    // 3. In-process parallel audio transcoding (WAV/OGG/MP3/FLAC) & Audio Groups
    // ------------------------------------------------------------------------
    QElapsedTimer audioTimer;
    audioTimer.start();

    const bool useNewAudio = parseOptBool(activeCfg, QStringLiteral("option_use_new_audio"), true);
    const bool targetLinux = options.targetMachine.compare(QStringLiteral("ubuntu"), Qt::CaseInsensitive) == 0 ||
                             options.targetMachine.compare(QStringLiteral("linux"), Qt::CaseInsensitive) == 0;

    int audioGroupCount = std::max(1, parseOptInt(activeCfg, QStringLiteral("option_audioGroupCount"), 1));
    for (const SoundResource* snd : sounds) {
        if (useNewAudio && snd->audioGroup >= audioGroupCount) {
            audioGroupCount = snd->audioGroup + 1;
        }
    }
    QStringList audioGroupNames;
    audioGroupNames.reserve(audioGroupCount);
    for (int g = 0; g < audioGroupCount; ++g) {
        const QString defName = (g == 0) ? QStringLiteral("audiogroup_default")
                                         : QStringLiteral("audiogroup_%1").arg(g);
        audioGroupNames.append(parseOptStr(activeCfg, QStringLiteral("option_audioGroupName%1").arg(g), defName));
    }

    auto pickCfgParam = [&](const QVector<int>& vec, int fallback) -> int {
        if (vec.isEmpty()) return fallback;
        return vec[std::clamp(activeCfgIndex, 0, static_cast<int>(vec.size()) - 1)];
    };

    std::vector<AudioTranscodeRequest> audioReqs(static_cast<size_t>(sounds.size()));
    std::vector<AudioTranscodeResult> audioRes(static_cast<size_t>(sounds.size()));
    for (int i = 0; i < sounds.size(); ++i) {
        const SoundResource* snd = sounds[i];
        auto& req = audioReqs[static_cast<size_t>(i)];
        req.soundName = snd->name;
        req.sourceExtension = snd->extension.isEmpty() ? QStringLiteral(".wav") : snd->extension;
        req.sourceBytes = snd->data;
        req.sampleRate = pickCfgParam(snd->sampleRates, 44100);
        const int chType = pickCfgParam(snd->channelTypes, 0);
        req.channels = (chType == 1) ? 2 : 1;
        req.bitDepth = pickCfgParam(snd->bitDepths, 16);
        req.bitRateKbps = pickCfgParam(snd->bitRates, 192);
        req.cacheDir = options.cacheDir;

        if (AudioTranscoder::isMidi(snd->data)) {
            req.targetFormat = AudioTargetFormat::Passthrough;
        } else if (snd->streamed) {
            if (useNewAudio || targetLinux) {
                req.targetFormat = AudioTargetFormat::OggVorbis;
            } else {
                // Legacy Windows streamed audio keeps MP3 as-is, or encodes OGG fallback if non-MP3
                req.targetFormat = AudioTranscoder::isMp3(snd->data)
                                       ? AudioTargetFormat::Passthrough
                                       : AudioTargetFormat::OggVorbis;
            }
        } else if (snd->compressed) {
            req.targetFormat = (useNewAudio || targetLinux)
                                   ? AudioTargetFormat::OggVorbis
                                   : (AudioTranscoder::isMp3(snd->data) ? AudioTargetFormat::Passthrough
                                                                        : AudioTargetFormat::WavPcm);
        } else {
            req.targetFormat = AudioTargetFormat::WavPcm;
        }
    }

    const int audioHw = std::max(1, static_cast<int>(std::thread::hardware_concurrency()));
    const int audioWorkers = std::min<int>(sounds.size(), options.maxThreads > 0 ? options.maxThreads : audioHw);
    if (audioWorkers <= 1) {
        for (size_t i = 0; i < audioReqs.size(); ++i) {
            audioRes[i] = AudioTranscoder::transcode(audioReqs[i]);
        }
    } else {
        std::atomic<size_t> nextSnd{0};
        std::vector<std::thread> threads;
        threads.reserve(static_cast<size_t>(audioWorkers));
        for (int t = 0; t < audioWorkers; ++t) {
            threads.emplace_back([&]() {
                while (true) {
                    const size_t idx = nextSnd.fetch_add(1, std::memory_order_relaxed);
                    if (idx >= audioReqs.size()) break;
                    audioRes[idx] = AudioTranscoder::transcode(audioReqs[idx]);
                }
            });
        }
        for (auto& th : threads) th.join();
    }

    QVector<QVector<QByteArray>> groupAudoPayloads(audioGroupCount);
    QVector<int32_t> soundAudioIds(sounds.size(), -1);
    QVector<int32_t> soundKinds(sounds.size(), 0);
    QVector<int32_t> soundGroups(sounds.size(), 0);
    QVector<QString> soundOutNames(sounds.size());

    int audioTranscodedCount = 0;
    int audioFastPathCount = 0;
    int audioCacheHitCount = 0;

    for (int i = 0; i < sounds.size(); ++i) {
        const SoundResource* snd = sounds[i];
        const auto& ar = audioRes[static_cast<size_t>(i)];
        if (!ar.errorMessage.isEmpty()) {
            result.diagnostics.append({DiagnosticSeverity::Warning, snd->name, 0, 0, ar.errorMessage});
        }
        if (ar.cacheHit) ++audioCacheHitCount;
        else if (ar.fastPathBypass) ++audioFastPathCount;
        else ++audioTranscodedCount;

        const QByteArray& finalBytes = ar.ok ? ar.outputBytes : snd->data;
        const QString finalExt = ar.outputExtension.isEmpty()
                                     ? (snd->extension.isEmpty() ? QStringLiteral(".wav") : snd->extension)
                                     : ar.outputExtension;

        QString normOrig = snd->origName;
        normOrig.replace(QLatin1Char('\\'), QLatin1Char('/'));
        QString baseName = QFileInfo(normOrig).completeBaseName();
        if (baseName.isEmpty()) baseName = snd->name;
        QString fileName = baseName + (finalExt.startsWith(QLatin1Char('.')) ? finalExt : (QLatin1Char('.') + finalExt));
        if (targetLinux && snd->streamed) {
            // YoYo Games Linux Runner's COggAudio lowercases external streamed audio filenames
            // when opening assets/<file>, so mixed-case files fail to load on case-sensitive Linux FS.
            fileName = fileName.toLower();
        }

        const int grp = useNewAudio ? std::clamp(snd->audioGroup, 0, audioGroupCount - 1) : 0;
        soundGroups[i] = grp;
        soundOutNames[i] = fileName;

        if (snd->streamed) {
            soundKinds[i] = useNewAudio ? 100 : 1;
            soundAudioIds[i] = -1;
            if (!finalBytes.isEmpty()) {
                QSaveFile outF(QDir(outDir).filePath(fileName));
                if (outF.open(QIODevice::WriteOnly)) {
                    outF.write(finalBytes);
                    outF.commit();
                }
            }
        } else {
            if (useNewAudio) {
                soundKinds[i] = snd->uncompressOnLoad ? 103 : (snd->compressed ? 102 : 101);
            } else {
                soundKinds[i] = 0;
            }
            if (!finalBytes.isEmpty()) {
                soundAudioIds[i] = static_cast<int32_t>(groupAudoPayloads[grp].size());
                groupAudoPayloads[grp].append(finalBytes);
            }
        }
    }

    if (options.verbose && !sounds.isEmpty()) {
        log(QStringLiteral("Processed %1 sound(s) in %2 ms [%3 transcoded | %4 fast-path | %5 cache hit].")
                .arg(sounds.size())
                .arg(audioTimer.elapsed())
                .arg(audioTranscodedCount)
                .arg(audioFastPathCount)
                .arg(audioCacheHitCount));
    }

    // ------------------------------------------------------------------------
    // 3a-bis. Compile / transpile all shaders in parallel (GLSL ES -> HLSL9 via
    //         in-process glslang AST emitter + 64-bit content-hashed disk cache)
    // ------------------------------------------------------------------------
    QElapsedTimer shaderTimer;
    shaderTimer.start();
    std::vector<CompiledShader> compiledShaders(static_cast<size_t>(shaders.size()));
    if (!shaders.isEmpty()) {
        const int hw = std::max(1, static_cast<int>(std::thread::hardware_concurrency()));
        const int shaderWorkers = std::min<int>(hw, static_cast<int>(shaders.size()));
        if (shaderWorkers <= 1) {
            for (int i = 0; i < shaders.size(); ++i) {
                const ShaderResource* sh = shaders[i];
                compiledShaders[static_cast<size_t>(i)] = ShaderTranspiler::compileGms14(
                    sh->name, sh->type, sh->vertexCode, sh->fragmentCode, options.cacheDir);
            }
        } else {
            std::atomic<size_t> nextShd{0};
            std::vector<std::thread> threads;
            threads.reserve(static_cast<size_t>(shaderWorkers));
            for (int t = 0; t < shaderWorkers; ++t) {
                threads.emplace_back([&]() {
                    while (true) {
                        const size_t idx = nextShd.fetch_add(1, std::memory_order_relaxed);
                        if (idx >= static_cast<size_t>(shaders.size())) break;
                        const ShaderResource* sh = shaders[static_cast<int>(idx)];
                        compiledShaders[idx] = ShaderTranspiler::compileGms14(
                            sh->name, sh->type, sh->vertexCode, sh->fragmentCode, options.cacheDir);
                    }
                });
            }
            for (auto& th : threads) th.join();
        }

        int shdTranspiled = 0, shdPassthrough = 0, shdCacheHit = 0;
        bool shaderFailed = false;
        for (int i = 0; i < shaders.size(); ++i) {
            const auto& cs = compiledShaders[static_cast<size_t>(i)];
            if (!cs.error.isEmpty()) {
                result.diagnostics.append({DiagnosticSeverity::Error, cs.name, 0, 0, cs.error});
                shaderFailed = true;
            } else if (cs.cacheHit) {
                ++shdCacheHit;
            } else if (cs.transpiled) {
                ++shdTranspiled;
            } else {
                ++shdPassthrough;
            }
        }
        if (options.verbose) {
            log(QStringLiteral("Compiled %1 shader(s) in %2 ms [%3 transpiled | %4 passthrough | %5 cache hit].")
                    .arg(shaders.size())
                    .arg(shaderTimer.elapsed())
                    .arg(shdTranspiled)
                    .arg(shdPassthrough)
                    .arg(shdCacheHit));
        }
        if (shaderFailed) {
            result.elapsedMs = totalTimer.elapsed();
            return result;
        }
    }

    result.assetPackMs = assetTimer.elapsed();
    if (isCancelled()) {
        result.diagnostics.append({DiagnosticSeverity::Info, QString(), 0, 0, QStringLiteral("Build cancelled.")});
        result.elapsedMs = totalTimer.elapsed();
        return result;
    }

    // ------------------------------------------------------------------------
    // 3b. Compile all GML scripts, DnD object events, timelines, room/instance
    //     creation codes, and .gml extension scripts into GMS 1.4 VM Bytecode v16
    // ------------------------------------------------------------------------
    QElapsedTimer codeTimer;
    codeTimer.start();

    struct PendingGmlScript {
        QString name;
        QString code;
    };

    // Split a GML source that uses GMS 1.4 `#define ScriptName` multi-script sections
    // (matches GMAssetCompiler Class11.cs / Class23.cs for both project scripts and extension .gml files).
    auto splitDefineScripts = [](const QString& defaultName, const QString& text, bool isExtension,
                                 QVector<PendingGmlScript>& out) {
        const QStringList lines = text.split(QLatin1Char('\n'));
        bool hasDefine = false;
        for (const QString& rawLine : lines) {
            const QString trimmed = rawLine.trimmed();
            if (trimmed.startsWith(QStringLiteral("#define")) &&
                (trimmed.size() == 7 || trimmed[7].isSpace())) {
                hasDefine = true;
                break;
            }
        }
        if (!hasDefine) {
            if (!isExtension && !defaultName.isEmpty()) {
                out.append({defaultName, text});
            }
            return;
        }
        QString curName;
        QString curBody;
        bool startedDefine = false;
        for (const QString& rawLine : lines) {
            const QString trimmed = rawLine.trimmed();
            if (trimmed.startsWith(QStringLiteral("#define")) &&
                (trimmed.size() == 7 || trimmed[7].isSpace())) {
                if (startedDefine) {
                    if (!curName.isEmpty()) {
                        out.append({curName, curBody});
                    }
                } else if (!isExtension && !defaultName.isEmpty() && !curBody.trimmed().isEmpty()) {
                    out.append({defaultName, curBody});
                }
                const QStringList parts = trimmed.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
                curName = (parts.size() >= 2) ? parts[1] : QString();
                curBody.clear();
                startedDefine = true;
            } else {
                curBody += rawLine + QLatin1Char('\n');
            }
        }
        if (startedDefine && !curName.isEmpty()) {
            out.append({curName, curBody});
        }
    };

    // Expand all project scripts (including `#define` sub-scripts such as EaseLinear.gml / TweenGMS)
    QVector<PendingGmlScript> expandedScripts;
    expandedScripts.reserve(scripts.size());
    for (const ScriptResource* sc : scripts) {
        splitDefineScripts(sc->name, sc->code, false, expandedScripts);
    }

    CompileSymbolTable symbols;
    for (int i = 0; i < sprites.size(); ++i)     symbols.resources[sprites[i]->name.toStdString()] = i;
    for (int i = 0; i < sounds.size(); ++i)      symbols.resources[sounds[i]->name.toStdString()] = i;
    for (int i = 0; i < backgrounds.size(); ++i) symbols.resources[backgrounds[i]->name.toStdString()] = i;
    for (int i = 0; i < paths.size(); ++i)       symbols.resources[paths[i]->name.toStdString()] = i;
    for (int i = 0; i < expandedScripts.size(); ++i) {
        const std::string nm = expandedScripts[i].name.toStdString();
        symbols.resources[nm] = i;
        symbols.scriptNames.insert(nm);
    }
    for (int i = 0; i < shaders.size(); ++i)   symbols.resources[shaders[i]->name.toStdString()] = i;
    for (int i = 0; i < fonts.size(); ++i)     symbols.resources[fonts[i].name.toStdString()] = i;
    for (int i = 0; i < timelines.size(); ++i) symbols.resources[timelines[i]->name.toStdString()] = i;
    for (int i = 0; i < objects.size(); ++i)   symbols.resources[objects[i]->name.toStdString()] = i;
    for (int i = 0; i < rooms.size(); ++i)     symbols.resources[rooms[i]->name.toStdString()] = i;

    // Assign globally unique instance IDs (>= 100000) and tile IDs (>= 10000000) across all rooms
    // (matching GMRoom.CurrentInstanceID / CurrentTileID) and register named room instances in GML scope.
    QVector<QVector<uint32_t>> compiledInstIds(rooms.size());
    QVector<QVector<uint32_t>> compiledTileIds(rooms.size());
    uint32_t nextInstId = 100000u;
    uint32_t nextTileId = 10000000u;
    std::unordered_set<uint32_t> usedInstIds;
    std::unordered_set<uint32_t> usedTileIds;
    for (int ri = 0; ri < rooms.size(); ++ri) {
        const RoomResource* rm = rooms[ri];
        compiledInstIds[ri].resize(rm->instances.size());
        for (int k = 0; k < rm->instances.size(); ++k) {
            const auto& inst = rm->instances[k];
            uint32_t id = inst.id;
            if (id < 100000u || usedInstIds.count(id)) {
                while (usedInstIds.count(nextInstId)) ++nextInstId;
                id = nextInstId++;
            } else if (id >= nextInstId) {
                nextInstId = id + 1;
            }
            usedInstIds.insert(id);
            compiledInstIds[ri][k] = id;
            if (!inst.name.trimmed().isEmpty()) {
                symbols.resources[inst.name.trimmed().toStdString()] = static_cast<int32_t>(id);
            }
        }
        compiledTileIds[ri].resize(rm->tiles.size());
        for (int k = 0; k < rm->tiles.size(); ++k) {
            const auto& tl = rm->tiles[k];
            uint32_t id = tl.id;
            if (id < 10000000u || usedTileIds.count(id)) {
                while (usedTileIds.count(nextTileId)) ++nextTileId;
                id = nextTileId++;
            } else if (id >= nextTileId) {
                nextTileId = id + 1;
            }
            usedTileIds.insert(id);
            compiledTileIds[ri][k] = id;
        }
    }

    // Register user macros (All Configurations, then active config overrides, then extension constants)
    for (const auto& mc : project.macros) {
        if (!mc.name.trimmed().isEmpty()) {
            symbols.macros[mc.name.trimmed().toStdString()] = mc.value.toStdString();
        }
    }
    if (activeCfg) {
        for (const auto& mc : activeCfg->configMacros) {
            if (!mc.name.trimmed().isEmpty()) {
                symbols.macros[mc.name.trimmed().toStdString()] = mc.value.toStdString();
            }
        }
    }
    for (const auto& ext : project.gmsExtensions) {
        if (!maskAllowsTarget(ext.configCopyToMask, cfgName, options.targetMask)) continue;
        for (const auto& ef : ext.files) {
            if (!maskAllowsTarget(ef.configCopyToMask, cfgName, options.targetMask)) continue;
            for (const auto& ec : ef.constants) {
                if (!ec.name.trimmed().isEmpty()) {
                    symbols.macros[ec.name.trimmed().toStdString()] = ec.value.toStdString();
                }
            }
            for (const auto& fn : ef.functions) {
                symbols.extensionFuncNames.insert(fn.name.toStdString());
            }
        }
    }

    // Collect extension .gml #define scripts (kind == 2)
    QVector<PendingGmlScript> extGmlScripts;
    for (const auto& ext : project.gmsExtensions) {
        if (!maskAllowsTarget(ext.configCopyToMask, cfgName, options.targetMask)) continue;
        for (const auto& ef : ext.files) {
            if (ef.kind != 2) continue;
            if (!maskAllowsTarget(ef.configCopyToMask, cfgName, options.targetMask)) continue;
            const QString gmlPath = resolveExtensionSourceFile(project, ext, ef.filename);
            if (gmlPath.isEmpty()) continue;
            QFile gf(gmlPath);
            if (!gf.open(QIODevice::ReadOnly | QIODevice::Text)) continue;
            const QString text = QString::fromUtf8(gf.readAll());
            splitDefineScripts(QFileInfo(ef.filename).completeBaseName(), text, true, extGmlScripts);
        }
    }
    for (int i = 0; i < extGmlScripts.size(); ++i) {
        const std::string nm = extGmlScripts[i].name.toStdString();
        const int32_t idx = static_cast<int32_t>(expandedScripts.size() + i);
        symbols.resources[nm] = idx;
        symbols.scriptNames.insert(nm);
    }

    // Register functions & fallback constants from extensions excluded by CopyToMask for this target
    // (e.g. Windows-only DLL extensions when building for Linux/macOS) so GML calls compile to safe
    // no-op stubs instead of unresolved FUNC entries that crash the runner at load time.
    for (const auto& ext : project.gmsExtensions) {
        const bool extAllowed = maskAllowsTarget(ext.configCopyToMask, cfgName, options.targetMask);
        for (const auto& ef : ext.files) {
            const bool fileAllowed = extAllowed && maskAllowsTarget(ef.configCopyToMask, cfgName, options.targetMask);
            if (fileAllowed) continue;
            for (const auto& ec : ef.constants) {
                const std::string cname = ec.name.trimmed().toStdString();
                if (!cname.empty() && symbols.macros.find(cname) == symbols.macros.end()) {
                    symbols.macros[cname] = ec.value.toStdString();
                }
            }
            auto registerStub = [&](const std::string& fnName) {
                if (fnName.empty()) return;
                if (symbols.extensionFuncNames.count(fnName) || symbols.scriptNames.count(fnName)) return;
                symbols.stubbedExtensionFuncNames.insert(fnName);
            };
            for (const auto& fn : ef.functions) {
                registerStub(fn.name.trimmed().toStdString());
            }
            if (ef.kind == 2) {
                const QString gmlPath = resolveExtensionSourceFile(project, ext, ef.filename);
                if (!gmlPath.isEmpty()) {
                    QFile gf(gmlPath);
                    if (gf.open(QIODevice::ReadOnly | QIODevice::Text)) {
                        QVector<PendingGmlScript> excludedScripts;
                        splitDefineScripts(QFileInfo(ef.filename).completeBaseName(),
                                           QString::fromUtf8(gf.readAll()), true, excludedScripts);
                        for (const auto& es : excludedScripts) {
                            registerStub(es.name.toStdString());
                        }
                    }
                }
            }
        }
    }

    // Prepare transpiled GML sources for all object events, timeline moments, and rooms
    struct PendingObjEvent {
        int objIdx = 0;
        int evType = 0;
        int32_t subType = 0;
        QString code;
    };
    QVector<PendingObjEvent> pendingObjEvents;
    for (int i = 0; i < objects.size(); ++i) {
        const ObjectResource* obj = objects[i];
        for (const auto& ev : obj->events) {
            if (ev.eventType < 0 || ev.eventType >= 13 || ev.actions.isEmpty()) continue;
            int32_t subType = ev.eventNumb;
            if (ev.eventType == 4) {
                subType = findIdx(objIndex, ev.eventObjName, -1);
                if (subType < 0) continue;
            }
            const QString gml = DnDTranspiler::transpileActions(ev.actions);
            if (!gml.isEmpty()) {
                pendingObjEvents.append({i, ev.eventType, subType, gml});
            }
        }
    }

    struct PendingTlMoment {
        int tlIdx = 0;
        int32_t step = 0;
        QString code;
    };
    QVector<PendingTlMoment> pendingTlMoments;
    for (int i = 0; i < timelines.size(); ++i) {
        const TimelineResource* tl = timelines[i];
        for (const auto& mom : tl->moments) {
            if (mom.actions.isEmpty()) continue;
            const QString gml = DnDTranspiler::transpileActions(mom.actions);
            if (!gml.isEmpty()) {
                pendingTlMoments.append({i, mom.step, gml});
            }
        }
    }

    // Pre-scan all sources for globalvar & enum declarations
    for (const auto& sc : expandedScripts) {
        const QByteArray u = sc.code.toUtf8();
        prescanGlobalDecls(std::string_view(u.constData(), static_cast<size_t>(u.size())), symbols);
    }
    for (const auto& es : extGmlScripts) {
        const QByteArray u = es.code.toUtf8();
        prescanGlobalDecls(std::string_view(u.constData(), static_cast<size_t>(u.size())), symbols);
    }
    for (const auto& pe : pendingObjEvents) {
        const QByteArray u = pe.code.toUtf8();
        prescanGlobalDecls(std::string_view(u.constData(), static_cast<size_t>(u.size())), symbols);
    }
    for (const auto& pm : pendingTlMoments) {
        const QByteArray u = pm.code.toUtf8();
        prescanGlobalDecls(std::string_view(u.constData(), static_cast<size_t>(u.size())), symbols);
    }
    for (const RoomResource* rm : rooms) {
        if (!rm->creationCode.isEmpty()) {
            const QByteArray u = rm->creationCode.toUtf8();
            prescanGlobalDecls(std::string_view(u.constData(), static_cast<size_t>(u.size())), symbols);
        }
        for (const auto& inst : rm->instances) {
            if (!inst.creationCode.isEmpty()) {
                const QByteArray u = inst.creationCode.toUtf8();
                prescanGlobalDecls(std::string_view(u.constData(), static_cast<size_t>(u.size())), symbols);
            }
        }
    }

    // Stage all code compilation jobs deterministically, then compile in parallel for large projects
    struct CodeJob {
        std::string entryName;
        QString diagName;
        QByteArray sourceUtf8;
    };
    std::vector<CodeJob> jobs;
    jobs.reserve(static_cast<size_t>(expandedScripts.size() + extGmlScripts.size() +
                                     pendingObjEvents.size() + pendingTlMoments.size() + rooms.size()));

    auto enqueueJob = [&](std::string entryName, QString diagName, const QString& code) -> int32_t {
        const int32_t idx = static_cast<int32_t>(jobs.size());
        jobs.push_back({std::move(entryName), std::move(diagName), code.toUtf8()});
        return idx;
    };

    // 1. Project scripts (including expanded `#define` sub-scripts; always emit a CODE entry so calls resolve)
    QVector<CompiledScriptEntry> compiledScripts;
    compiledScripts.reserve(expandedScripts.size() + extGmlScripts.size());
    for (const auto& sc : expandedScripts) {
        const int32_t cid = enqueueJob("gml_Script_" + sc.name.toStdString(), sc.name, sc.code);
        compiledScripts.append({sc.name, cid});
    }

    // 2. Object events
    std::vector<std::array<std::vector<CompiledEventEntry>, 13>> objCompiledEvents(static_cast<size_t>(objects.size()));
    for (const auto& pe : pendingObjEvents) {
        const QString objName = objects[pe.objIdx]->name;
        const std::string entryName =
            QStringLiteral("gml_Object_%1_%2_%3").arg(objName).arg(pe.evType).arg(pe.subType).toStdString();
        const QString diagName = QStringLiteral("%1 (ev %2:%3)").arg(objName).arg(pe.evType).arg(pe.subType);
        const int32_t cid = enqueueJob(entryName, diagName, pe.code);
        objCompiledEvents[static_cast<size_t>(pe.objIdx)][static_cast<size_t>(pe.evType)].push_back({pe.subType, cid});
    }

    // 3. Timeline moments
    std::vector<std::vector<CompiledMomentEntry>> tlCompiledMoments(static_cast<size_t>(timelines.size()));
    for (const auto& pm : pendingTlMoments) {
        const QString tlName = timelines[pm.tlIdx]->name;
        auto& vec = tlCompiledMoments[static_cast<size_t>(pm.tlIdx)];
        const std::string entryName =
            QStringLiteral("Timeline_%1_%2").arg(tlName).arg(vec.size()).toStdString();
        const QString diagName = QStringLiteral("%1 (step %2)").arg(tlName).arg(pm.step);
        const int32_t cid = enqueueJob(entryName, diagName, pm.code);
        vec.push_back({pm.step, cid});
    }

    // 4. Room & instance creation codes
    QVector<int32_t> roomCodeIdx(rooms.size(), -1);
    QVector<QVector<int32_t>> instCodeIdx(rooms.size());
    std::vector<std::string> instDebugNames;
    for (int i = 0; i < rooms.size(); ++i) {
        const RoomResource* rm = rooms[i];
        if (!rm->creationCode.trimmed().isEmpty()) {
            const std::string entryName = "gml_Room_" + rm->name.toStdString() + "_Create";
            roomCodeIdx[i] = enqueueJob(entryName, rm->name + QStringLiteral(" (Creation Code)"), rm->creationCode);
        }
        instCodeIdx[i].fill(-1, rm->instances.size());
        for (int k = 0; k < rm->instances.size(); ++k) {
            const auto& inst = rm->instances[k];
            if (!inst.creationCode.trimmed().isEmpty()) {
                const std::string entryName =
                    QStringLiteral("gml_RoomCC_%1_%2_Create").arg(rm->name).arg(jobs.size()).toStdString();
                instCodeIdx[i][k] = enqueueJob(
                    entryName, QStringLiteral("%1 (%2)").arg(rm->name, inst.name), inst.creationCode);
                instDebugNames.push_back(inst.name.toStdString());
            }
        }
    }

    // 5. Extension .gml scripts
    for (const auto& es : extGmlScripts) {
        const int32_t cid = enqueueJob("gml_Script_" + es.name.toStdString(), es.name, es.code);
        compiledScripts.append({es.name, cid});
    }

    // Execute all GML parse + VM codegen jobs (parallel across cores for >= 48 units)
    const size_t totalJobs = jobs.size();
    std::vector<CompiledCodeUnit> codeUnits(totalJobs);
    std::vector<QVector<CompileDiagnostic>> jobDiags(totalJobs);

    auto runOneJob = [&](size_t j) {
        const auto& job = jobs[j];
        GmlProgram prog;
        if (GmlParser::parse(std::string_view(job.sourceUtf8.constData(), static_cast<size_t>(job.sourceUtf8.size())),
                             job.diagName, symbols, prog, jobDiags[j])) {
            GmlVmCodegen::compile(prog, job.entryName, job.diagName, symbols, options.shortCircuit,
                                  codeUnits[j], jobDiags[j]);
        }
    };

    const int hw = std::max(1, static_cast<int>(std::thread::hardware_concurrency()));
    const int workerCount = (totalJobs >= 48)
                                ? std::min<int>(static_cast<int>(totalJobs / 16), options.maxThreads > 0 ? options.maxThreads : hw)
                                : 1;
    if (workerCount <= 1) {
        for (size_t j = 0; j < totalJobs; ++j) {
            const auto& job = jobs[j];
            GmlProgram prog;
            if (GmlParser::parse(std::string_view(job.sourceUtf8.constData(), static_cast<size_t>(job.sourceUtf8.size())),
                                 job.diagName, symbols, prog, jobDiags[j])) {
                GmlVmCodegen::compile(prog, job.entryName, job.diagName, symbols, options.shortCircuit,
                                      codeUnits[j], jobDiags[j]);
            }
        }
    } else {
        std::atomic<size_t> nextJob{0};
        std::vector<std::thread> threads;
        threads.reserve(static_cast<size_t>(workerCount));
        for (int t = 0; t < workerCount; ++t) {
            threads.emplace_back([&]() {
                while (true) {
                    const size_t j = nextJob.fetch_add(1, std::memory_order_relaxed);
                    if (j >= totalJobs) break;
                    runOneJob(j);
                }
            });
        }
        for (auto& th : threads) th.join();
    }

    for (size_t j = 0; j < totalJobs; ++j) {
        for (const auto& d : jobDiags[j]) {
            result.diagnostics.append(d);
        }
    }

    result.codeCompileMs = codeTimer.elapsed();

    // Abort if any GML compile errors occurred
    for (const auto& d : result.diagnostics) {
        if (d.severity == DiagnosticSeverity::Error) {
            return result;
        }
    }

    // Collect all referenced function names (used to determine active extensions)
    std::unordered_set<std::string> calledFuncs;
    for (const auto& u : codeUnits) {
        for (const auto& fp : u.funcPatches) {
            calledFuncs.insert(fp.name);
        }
    }

    if (options.verbose) {
        log(QStringLiteral("Compiled %1 GML code unit(s) into VM v16 bytecode in %2 ms.")
                .arg(codeUnits.size())
                .arg(result.codeCompileMs));
    }

    if (isCancelled()) {
        result.diagnostics.append({DiagnosticSeverity::Info, QString(), 0, 0, QStringLiteral("Build cancelled.")});
        result.elapsedMs = totalTimer.elapsed();
        return result;
    }

    // ------------------------------------------------------------------------
    // 4. Emit complete GMS 1.4.1763 IFF FORM buffer in RAM
    // ------------------------------------------------------------------------
    QElapsedTimer iffTimer;
    iffTimer.start();

    IffWriter iff(4 * 1024 * 1024);
    auto& buf = iff.buf();

    // Create dense patch handles for every TPAG entry
    std::vector<uint32_t> tpagHandles(static_cast<size_t>(packer.tpagEntries().size()));
    for (size_t i = 0; i < tpagHandles.size(); ++i) {
        tpagHandles[i] = iff.createPatchTarget();
    }

    // Compute GEN8 roomMaxId, roomMaxTileId, and default window dimensions (WADSaver::method_39)
    // Note: RoomMaxId / RoomMaxTileId are one past the highest emitted room instance/tile ID.
    uint32_t maxInstId = std::max<uint32_t>(project.lastInstanceId, nextInstId);
    uint32_t maxTileId = std::max<uint32_t>(project.lastTileId, nextTileId);

    int32_t defWinW = 640;
    int32_t defWinH = 480;
    if (!roomOrder.isEmpty()) {
        const RoomResource* firstRm = rooms[roomOrder.first()];
        int32_t minX = 0, minY = 0, maxX = firstRm->width, maxY = firstRm->height;
        if (firstRm->enableViews) {
            bool firstVisible = true;
            for (int v = 0; v < 8; ++v) {
                const auto& vw = firstRm->views[v];
                if (!vw.visible) continue;
                if (firstVisible) {
                    minX = vw.xPort;
                    minY = vw.yPort;
                    maxX = vw.xPort + vw.wPort;
                    maxY = vw.yPort + vw.hPort;
                    firstVisible = false;
                } else {
                    minX = std::min(minX, vw.xPort);
                    minY = std::min(minY, vw.yPort);
                    maxX = std::max(maxX, vw.xPort + vw.wPort);
                    maxY = std::max(maxY, vw.yPort + vw.hPort);
                }
            }
        }
        defWinW = std::max<int32_t>(1, maxX - minX);
        defWinH = std::max<int32_t>(1, maxY - minY);
    }

    const bool optFullscreen = !options.noFullscreen &&
                               parseOptBool(activeCfg, QStringLiteral("option_windows_start_fullscreen"), false);
    const bool optInterpolate = parseOptBool(activeCfg, QStringLiteral("option_windows_interpolate_pixels"), false);
    const bool optBorderless = parseOptBool(activeCfg, QStringLiteral("option_windows_borderless"), false);
    const bool optShowCursor = parseOptBool(activeCfg, QStringLiteral("option_windows_show_cursor"), true);
    const bool optSizeable = parseOptBool(activeCfg, QStringLiteral("option_windows_resize_window"), false);
    const bool optStayOnTop = parseOptBool(activeCfg, QStringLiteral("option_windows_stay_on_top"), false);
    const bool optScreenKey = parseOptBool(activeCfg, QStringLiteral("option_windows_allow_fullscreen_switching"), false);
    const bool optVsync = parseOptBool(activeCfg, QStringLiteral("option_windows_vsync"), false);
    const bool optDisplayErrors = parseOptBool(activeCfg, QStringLiteral("option_displayerrors"), true);
    const bool optWriteErrors = parseOptBool(activeCfg, QStringLiteral("option_writeerrors"), false);
    const bool optAbortErrors = parseOptBool(activeCfg, QStringLiteral("option_aborterrors"), false);
    const bool optVarErrors = parseOptBool(activeCfg, QStringLiteral("option_variableerrors"), false);
    const bool optFreeze = parseOptBool(activeCfg, QStringLiteral("option_freeze"), false);
    const bool optQuitKey = parseOptBool(activeCfg, QStringLiteral("option_quitkey"), true);
    const bool optSaveKey = parseOptBool(activeCfg, QStringLiteral("option_savekey"), false);
    const bool optScreenShotKey = parseOptBool(activeCfg, QStringLiteral("option_screenshotkey"), false);
    const bool optCloseSec = parseOptBool(activeCfg, QStringLiteral("option_closeesc"), true);
    const bool optFastCol = parseOptBool(activeCfg, QStringLiteral("option_fastcollision"), false);
    const bool optFastColCompat = parseOptBool(activeCfg, QStringLiteral("option_fastcollision_compat"), false);
    const int optScale = parseOptInt(activeCfg, QStringLiteral("option_windows_scale"), -1);
    const int optWindowColor = parseOptInt(activeCfg, QStringLiteral("option_windows_color_outside_room"), 0);
    const int optSleepMargin = parseOptInt(activeCfg, QStringLiteral("option_windows_sleep_margin"), 1);
    const QString optDisplayName = parseOptStr(activeCfg, QStringLiteral("option_display_name"), project.projectName);

    iff.beginForm();

    // --- 1. GEN8 ---
    iff.beginChunk("GEN8");
    buf.writeI32(((!options.debugMode) ? 1 : 0) | 0x1000); // Bytecode v16
    iff.writeStringRef(project.projectName);
    iff.writeStringRef(cfgName.isEmpty() ? QStringLiteral("Default") : cfgName);
    buf.writeU32(maxInstId);
    buf.writeU32(maxTileId);
    buf.writeU32(project.gameId);
    buf.writeZeros(16); // Legacy DirectPlay GUID
    iff.writeStringRef(gameName);
    buf.writeI32(options.versionMajor);
    buf.writeI32(options.versionMinor);
    buf.writeI32(options.versionRelease);
    buf.writeI32(options.versionBuild);
    buf.writeI32(defWinW);
    buf.writeI32(defWinH);

    int32_t gen8Info = 0x0400; // Studio Professional edition bit
    if (optFullscreen) gen8Info |= 0x0001;
    if (optVsync) gen8Info |= 0x0002;
    if (optInterpolate) gen8Info |= 0x0008;
    if (optScale != 0) gen8Info |= 0x0010;
    if (optShowCursor) gen8Info |= 0x0020;
    if (optSizeable) gen8Info |= 0x0040;
    if (optScreenKey) gen8Info |= 0x0080;
    if (optBorderless) gen8Info |= 0x4000;
    buf.writeI32(gen8Info);
    buf.writeI32(0);    // License CRC
    buf.writeZeros(16); // License MD5
    buf.writeI64(QDateTime::currentSecsSinceEpoch());
    iff.writeStringRef(optDisplayName);
    buf.writeU64(static_cast<uint64_t>(options.targetMask)); // ActiveTargets
    buf.writeU64(0);                                         // FunctionClassifications
    buf.writeI32(0);                                         // SteamAppId
    buf.writeI32(options.debuggerPort);
    buf.writeI32(roomOrder.size());
    for (int32_t rmIdx : roomOrder) {
        buf.writeI32(rmIdx);
    }

    // --- 2. OPTN ---
    iff.beginChunk("OPTN");
    buf.writeU32(0x80000000u);
    buf.writeI32(2);
    uint64_t optFlags = 0;
    if (optFullscreen) optFlags |= (1ull << 0);
    if (optInterpolate) optFlags |= (1ull << 1);
    if (useNewAudio) optFlags |= (1ull << 2);
    if (optBorderless) optFlags |= (1ull << 3);
    if (optShowCursor) optFlags |= (1ull << 4);
    if (optSizeable) optFlags |= (1ull << 5);
    if (optStayOnTop) optFlags |= (1ull << 6);
    if (optScreenKey) optFlags |= (1ull << 9);
    if (optQuitKey) optFlags |= (1ull << 11);
    if (optSaveKey) optFlags |= (1ull << 12);
    if (optScreenShotKey) optFlags |= (1ull << 13);
    if (optCloseSec) optFlags |= (1ull << 14);
    if (optFreeze) optFlags |= (1ull << 15);
    if (optDisplayErrors) optFlags |= (1ull << 19);
    if (optWriteErrors) optFlags |= (1ull << 20);
    if (optAbortErrors) optFlags |= (1ull << 21);
    if (optVarErrors) optFlags |= (1ull << 22);
    if (optFastCol) optFlags |= (1ull << 26);
    if (optFastColCompat) optFlags |= (1ull << 27);
    buf.writeU64(optFlags);
    buf.writeI32(optScale);
    buf.writeI32(optWindowColor);
    buf.writeI32(0); // ColorDepth
    buf.writeI32(0); // Resolution
    buf.writeI32(0); // Frequency
    buf.writeI32(optVsync ? 1 : 0);
    buf.writeI32(0); // Priority
    buf.writeI32(0); // BackImage TPAG
    buf.writeI32(0); // FrontImage TPAG
    buf.writeI32(0); // LoadImage TPAG
    buf.writeI32(255); // LoadAlpha
    buf.writeI32(2); // System constants @@SleepMargin & @@DrawColour
    iff.writeStringRef("@@SleepMargin");
    iff.writeStringRef(QString::number(optSleepMargin));
    iff.writeStringRef("@@DrawColour");
    iff.writeStringRef("4294967295");

    // --- 3. LANG ---
    iff.beginChunk("LANG");
    buf.writeI32(1);
    buf.writeI32(0);
    buf.writeI32(0);

    // --- 4. EXTN ---
    iff.beginChunk("EXTN");
    {
        struct ActiveExtFile {
            const ExtensionFile* file = nullptr;
            QString resolvedSource;
        };
        struct ActiveExt {
            const ExtensionResource* ext = nullptr;
            std::vector<ActiveExtFile> files;
        };

        std::vector<ActiveExt> activeExts;
        for (const auto& ext : project.gmsExtensions) {
            if (!maskAllowsTarget(ext.configCopyToMask, cfgName, options.targetMask)) continue;
            ActiveExt ae;
            ae.ext = &ext;
            for (const auto& ef : ext.files) {
                if (!maskAllowsTarget(ef.configCopyToMask, cfgName, options.targetMask)) continue;
                const QString srcPath = resolveExtensionSourceFile(project, ext, ef.filename);
                // Generic extension files (kind == 4) are copied to outputDir even without exported GML functions.
                if (ef.kind == 4) {
                    if (!srcPath.isEmpty()) {
                        const QString dstPath = QDir(outDir).filePath(ef.filename);
                        QDir().mkpath(QFileInfo(dstPath).absolutePath());
                        if (QFile::exists(dstPath)) QFile::remove(dstPath);
                        QFile::copy(srcPath, dstPath);
                    }
                    continue;
                }
                bool used = !ef.initFunction.trimmed().isEmpty() || !ef.finalFunction.trimmed().isEmpty();
                if (!used) {
                    for (const auto& fn : ef.functions) {
                        if (calledFuncs.find(fn.name.toStdString()) != calledFuncs.end()) {
                            used = true;
                            break;
                        }
                    }
                }
                if (!used) continue;
                ae.files.push_back({&ef, srcPath});
            }
            if (!ae.files.empty()) {
                activeExts.push_back(std::move(ae));
            }
        }

        int32_t nextExtFuncId = 0;
        const auto extPtrs = iff.beginPointerList(static_cast<uint32_t>(activeExts.size()));
        for (size_t ei = 0; ei < activeExts.size(); ++ei) {
            buf.patchOffsetHere(extPtrs[ei]);
            const auto& ae = activeExts[ei];
            iff.writeStringRef("");
            iff.writeStringRef(ae.ext->name);
            iff.writeStringRef(ae.ext->className);

            const auto fPtrs = iff.beginPointerList(static_cast<uint32_t>(ae.files.size()));
            for (size_t fi = 0; fi < ae.files.size(); ++fi) {
                buf.patchOffsetHere(fPtrs[fi]);
                const ExtensionFile* ef = ae.files[fi].file;
                iff.writeStringRef(ef->filename);
                iff.writeStringRef(ef->finalFunction);
                iff.writeStringRef(ef->initFunction);
                buf.writeI32(ef->kind);
                if (ef->kind != 2) {
                    const auto fnPtrs = iff.beginPointerList(static_cast<uint32_t>(ef->functions.size()));
                    for (int k = 0; k < ef->functions.size(); ++k) {
                        buf.patchOffsetHere(fnPtrs[k]);
                        const auto& fn = ef->functions[k];
                        iff.writeStringRef(fn.name);
                        buf.writeI32(++nextExtFuncId);
                        buf.writeI32(fn.kind);
                        buf.writeI32(fn.returnType);
                        iff.writeStringRef(fn.externalName.isEmpty() ? fn.name : fn.externalName);
                        buf.writeI32(fn.argTypes.size());
                        for (int at : fn.argTypes) {
                            buf.writeI32(at);
                        }
                    }
                } else {
                    buf.writeI32(0);
                }

                // Copy native DLL/binary extension file to output directory
                if (ef->kind != 2 && !ae.files[fi].resolvedSource.isEmpty()) {
                    const QString dstPath = QDir(outDir).filePath(ef->filename);
                    QDir().mkpath(QFileInfo(dstPath).absolutePath());
                    if (QFile::exists(dstPath)) QFile::remove(dstPath);
                    QFile::copy(ae.files[fi].resolvedSource, dstPath);
                }
            }
        }

        // Exact WADSaver::method_19 XOR-chained 16-byte ProductID tail per emitted extension
        static constexpr uint8_t kDefaultXorKey[16] = {
            0, 129, 130, 131, 132, 133, 134, 135, 136, 137, 138, 139, 140, 141, 142, 143
        };
        uint8_t prevKey[16];
        std::memcpy(prevKey, kDefaultXorKey, 16);
        for (const auto& ae : activeExts) {
            const QByteArray raw = QByteArray::fromHex(ae.ext->productId.trimmed().toLatin1());
            if (raw.size() == 16) {
                uint8_t enc[16];
                for (int b = 0; b < 16; ++b) {
                    enc[b] = static_cast<uint8_t>(raw[b]) ^ prevKey[b];
                }
                buf.writeRaw(enc, 16);
                std::memcpy(prevKey, enc, 16);
            } else {
                buf.writeRaw(kDefaultXorKey, 16);
            }
        }
    }

    // --- 5. SOND ---
    iff.beginChunk("SOND");
    {
        const auto ptrs = iff.beginPointerList(static_cast<uint32_t>(sounds.size()));
        for (int i = 0; i < sounds.size(); ++i) {
            buf.patchOffsetHere(ptrs[i]);
            const SoundResource* snd = sounds[i];
            iff.writeStringRef(snd->name);
            buf.writeI32(soundKinds[i]);
            iff.writeStringRef(snd->extension.isEmpty() ? QStringLiteral(".wav") : snd->extension);
            iff.writeStringRef(soundOutNames[i]);
            buf.writeI32(snd->effects);
            buf.writeF32(static_cast<float>(snd->volume));
            buf.writeF32(static_cast<float>(snd->pan));
            if (useNewAudio) {
                buf.writeI32(soundGroups[i]);
            } else {
                buf.writeBool32(snd->preload);
            }
            buf.writeI32(soundAudioIds[i]);
        }
    }

    // --- 6. AGRP ---
    iff.beginChunk("AGRP");
    {
        const auto ptrs = iff.beginPointerList(static_cast<uint32_t>(audioGroupNames.size()));
        for (int g = 0; g < audioGroupNames.size(); ++g) {
            buf.patchOffsetHere(ptrs[g]);
            iff.writeStringRef(audioGroupNames[g]);
        }
    }

    // --- 7. SPRT ---
    iff.beginChunk("SPRT");
    {
        const auto ptrs = iff.beginPointerList(static_cast<uint32_t>(sprites.size()));
        for (int i = 0; i < sprites.size(); ++i) {
            buf.alignTo(4);
            buf.patchOffsetHere(ptrs[i]);
            const SpriteResource* sp = sprites[i];
            const int w = sp->frames.isEmpty() ? 0 : sp->frames.first().width();
            const int h = sp->frames.isEmpty() ? 0 : sp->frames.first().height();
            iff.writeStringRef(sp->name);
            buf.writeI32(w);
            buf.writeI32(h);
            buf.writeI32(sp->bboxLeft);
            buf.writeI32(sp->bboxRight);
            buf.writeI32(sp->bboxBottom);
            buf.writeI32(sp->bboxTop);
            buf.writeBool32(false); // Transparent (legacy GM8 flag, false in GMS 1.4)
            buf.writeBool32(false); // Smooth
            buf.writeBool32(false); // Preload
            buf.writeI32(sp->bboxMode);
            buf.writeI32(mapSpriteCollisionType(sp->colKind));
            buf.writeI32(sp->originX);
            buf.writeI32(sp->originY);

            // Frame TPAG references
            const auto& frameTpags = spriteFrameTpags[i];
            buf.writeI32(frameTpags.size());
            for (int tIdx : frameTpags) {
                if (tIdx >= 0 && static_cast<size_t>(tIdx) < tpagHandles.size()) {
                    iff.writePatchRef(tpagHandles[tIdx]);
                } else {
                    buf.writeI32(0);
                }
            }

            // 1-bit collision masks
            if (w <= 0 || h <= 0 || sp->frames.isEmpty()) {
                buf.writeI32(0);
            } else if (sp->separateMasks) {
                buf.writeI32(sp->frames.size());
                for (const QImage& fr : sp->frames) {
                    const auto m = buildCollisionMask(fr, w, h, sp->bboxLeft, sp->bboxRight,
                                                      sp->bboxTop, sp->bboxBottom, sp->colKind, sp->alphaTolerance);
                    buf.writeRaw(m.data(), m.size());
                }
            } else {
                buf.writeI32(1);
                auto merged = buildCollisionMask(sp->frames[0], w, h, sp->bboxLeft, sp->bboxRight,
                                                 sp->bboxTop, sp->bboxBottom, sp->colKind, sp->alphaTolerance);
                for (int f = 1; f < sp->frames.size(); ++f) {
                    const auto next = buildCollisionMask(sp->frames[f], w, h, sp->bboxLeft, sp->bboxRight,
                                                         sp->bboxTop, sp->bboxBottom, sp->colKind, sp->alphaTolerance);
                    mergeCollisionMask(merged, next);
                }
                buf.writeRaw(merged.data(), merged.size());
            }
        }
    }

    // --- 8. BGND ---
    iff.beginChunk("BGND");
    {
        const auto ptrs = iff.beginPointerList(static_cast<uint32_t>(backgrounds.size()));
        for (int i = 0; i < backgrounds.size(); ++i) {
            buf.patchOffsetHere(ptrs[i]);
            const BackgroundResource* bg = backgrounds[i];
            iff.writeStringRef(bg->name);
            buf.writeBool32(false);
            buf.writeBool32(false);
            buf.writeBool32(false);
            const int tIdx = bgTpags[i];
            if (tIdx >= 0 && static_cast<size_t>(tIdx) < tpagHandles.size()) {
                iff.writePatchRef(tpagHandles[tIdx]);
            } else {
                buf.writeI32(0);
            }
        }
    }

    // --- 9. PATH ---
    iff.beginChunk("PATH");
    {
        const auto ptrs = iff.beginPointerList(static_cast<uint32_t>(paths.size()));
        for (int i = 0; i < paths.size(); ++i) {
            buf.patchOffsetHere(ptrs[i]);
            const PathResource* pt = paths[i];
            iff.writeStringRef(pt->name);
            buf.writeI32(pt->kind);
            buf.writeBool32(pt->closed);
            buf.writeI32(pt->precision);
            buf.writeI32(pt->points.size());
            for (const auto& p : pt->points) {
                buf.writeF32(static_cast<float>(p.x));
                buf.writeF32(static_cast<float>(p.y));
                buf.writeF32(static_cast<float>(p.speed));
            }
        }
    }

    // --- 10. SCPT ---
    iff.beginChunk("SCPT");
    {
        const auto ptrs = iff.beginPointerList(static_cast<uint32_t>(compiledScripts.size()));
        for (int i = 0; i < compiledScripts.size(); ++i) {
            buf.patchOffsetHere(ptrs[i]);
            iff.writeStringRef(compiledScripts[i].name);
            buf.writeI32(compiledScripts[i].codeIdx);
        }
    }

    // --- 11. GLOB ---
    iff.beginChunk("GLOB");
    buf.writeI32(0);

    // --- 12. SHDR ---
    iff.beginChunk("SHDR");
    {
        const auto ptrs = iff.beginPointerList(static_cast<uint32_t>(shaders.size()));
        for (int i = 0; i < shaders.size(); ++i) {
            buf.patchOffsetHere(ptrs[i]);
            const CompiledShader& cs = compiledShaders[static_cast<size_t>(i)];
            iff.writeStringRef(cs.name);
            buf.writeU32(static_cast<uint32_t>(cs.shaderType) | 0x80000000u);
            iff.writeStringRef(cs.glslesVertex);
            iff.writeStringRef(cs.glslesFragment);
            iff.writeStringRef(cs.glslVertex);
            iff.writeStringRef(cs.glslFragment);
            iff.writeStringRef(cs.hlsl9Vertex);
            iff.writeStringRef(cs.hlsl9Fragment);
            buf.writeI32(0); // HLSL11 VS offset
            buf.writeI32(0); // HLSL11 PS offset
            buf.writeI32(cs.vsAttributes.size());
            for (const QString& a : cs.vsAttributes) {
                iff.writeStringRef(a);
            }
            buf.writeI32(2); // Version = 2
            buf.writeZeros(12 * 4); // PSSL / CG / CG_PS3 offset+length pairs
        }
    }

    // --- 13. FONT ---
    iff.beginChunk("FONT");
    {
        const auto ptrs = iff.beginPointerList(static_cast<uint32_t>(fonts.size()));
        for (int i = 0; i < fonts.size(); ++i) {
            buf.patchOffsetHere(ptrs[i]);
            const FontResource& fn = fonts[i];
            iff.writeStringRef(fn.name);
            iff.writeStringRef(fn.fontName);
            buf.writeI32(fn.size);
            buf.writeBool32(fn.bold);
            buf.writeBool32(fn.italic);

            QVector<FontGlyph> sortedGlyphs = fn.glyphs;
            std::sort(sortedGlyphs.begin(), sortedGlyphs.end(),
                      [](const FontGlyph& a, const FontGlyph& b) { return a.character < b.character; });
            const int fallbackFirst = fn.ranges.isEmpty() ? 32 : fn.ranges.first().start;
            const int fallbackLast = fn.ranges.isEmpty() ? 127 : fn.ranges.last().end;
            const int firstChar = sortedGlyphs.isEmpty() ? fallbackFirst : sortedGlyphs.first().character;
            const int lastChar = sortedGlyphs.isEmpty() ? fallbackLast : sortedGlyphs.last().character;

            buf.writeI32((firstChar & 0xFFFF) | ((fn.charset & 0xFF) << 16) | ((fn.aa & 0xFF) << 24));
            buf.writeI32(lastChar);

            const int tIdx = fontTpags[i];
            if (tIdx >= 0 && static_cast<size_t>(tIdx) < tpagHandles.size()) {
                iff.writePatchRef(tpagHandles[tIdx]);
            } else {
                buf.writeI32(0);
            }
            buf.writeF32(1.0f); // ScaleX
            buf.writeF32(1.0f); // ScaleY

            const auto gPtrs = iff.beginPointerList(static_cast<uint32_t>(sortedGlyphs.size()));
            for (int g = 0; g < sortedGlyphs.size(); ++g) {
                buf.patchOffsetHere(gPtrs[g]);
                const auto& gl = sortedGlyphs[g];
                buf.writeI16(static_cast<int16_t>(gl.character));
                buf.writeI16(static_cast<int16_t>(gl.x));
                buf.writeI16(static_cast<int16_t>(gl.y));
                buf.writeI16(static_cast<int16_t>(gl.w));
                buf.writeI16(static_cast<int16_t>(gl.h));
                buf.writeI16(static_cast<int16_t>(gl.shift));
                buf.writeI16(static_cast<int16_t>(gl.offset));
                buf.writeI16(0); // Kerning count
            }
        }
        // Mandatory 512-byte ASCII-to-UTF16LE lookup table (exact WADSaver::method_30 tail)
        for (int c = 0; c < 256; ++c) {
            buf.writeU16(static_cast<uint16_t>(c < 128 ? c : 0x003F));
        }
    }

    // Helper matching GMS 1.4 WADSaver::method_32 for single compiled ACT_CODE action
    auto emitCompiledEventAction = [&](int32_t codeIdx) {
        const auto aPtrs = iff.beginPointerList(1);
        buf.patchOffsetHere(aPtrs[0]);
        buf.writeI32(1);   // LibID
        buf.writeI32(603); // ID (ACT_CODE)
        buf.writeI32(7);   // Kind = ACT_CODE
        buf.writeBool32(false);
        buf.writeBool32(false);
        buf.writeBool32(false);
        buf.writeI32(2);   // ExeType = EXE_CODE
        iff.writeStringRef("");
        buf.writeI32(codeIdx);
        buf.writeI32(0);   // ArgumentCount
        buf.writeI32(-1);  // Who = self
        buf.writeBool32(false);
        buf.writeBool32(false);
        buf.writeI32(0);
    };

    // --- 14. TMLN ---
    iff.beginChunk("TMLN");
    {
        const auto ptrs = iff.beginPointerList(static_cast<uint32_t>(timelines.size()));
        for (int i = 0; i < timelines.size(); ++i) {
            buf.patchOffsetHere(ptrs[i]);
            const TimelineResource* tl = timelines[i];
            iff.writeStringRef(tl->name);
            const auto& moments = tlCompiledMoments[static_cast<size_t>(i)];
            buf.writeI32(static_cast<int32_t>(moments.size()));
            std::vector<uint32_t> momentHandles(moments.size());
            for (size_t m = 0; m < moments.size(); ++m) {
                momentHandles[m] = iff.createPatchTarget();
                buf.writeI32(moments[m].step);
                iff.writePatchRef(momentHandles[m]);
            }
            for (size_t m = 0; m < moments.size(); ++m) {
                iff.resolvePatchTargetHere(momentHandles[m]);
                emitCompiledEventAction(moments[m].codeIdx);
            }
        }
    }

    // --- 15. OBJT ---
    iff.beginChunk("OBJT");
    {
        const auto ptrs = iff.beginPointerList(static_cast<uint32_t>(objects.size()));
        for (int i = 0; i < objects.size(); ++i) {
            buf.patchOffsetHere(ptrs[i]);
            const ObjectResource* obj = objects[i];
            iff.writeStringRef(obj->name);
            buf.writeI32(findIdx(spriteIndex, obj->spriteName, -1));
            buf.writeBool32(obj->visible);
            buf.writeBool32(obj->solid);
            buf.writeI32(obj->depth);
            buf.writeBool32(obj->persistent);
            buf.writeI32(findIdx(objIndex, obj->parentName, -100)); // -100 = no parent
            buf.writeI32(findIdx(spriteIndex, obj->maskName, -1));
            buf.writeBool32(obj->physicsObject);
            buf.writeBool32(obj->physicsSensor);
            buf.writeI32(obj->physicsShape);
            buf.writeF32(static_cast<float>(obj->physicsDensity));
            buf.writeF32(static_cast<float>(obj->physicsRestitution));
            buf.writeI32(obj->physicsGroup);
            buf.writeF32(static_cast<float>(obj->physicsLinearDamping));
            buf.writeF32(static_cast<float>(obj->physicsAngularDamping));
            buf.writeI32(obj->physicsShapePoints.size());
            buf.writeF32(static_cast<float>(obj->physicsFriction));
            buf.writeBool32(obj->physicsAwake);
            buf.writeBool32(obj->physicsKinematic);
            for (const QPointF& vtx : obj->physicsShapePoints) {
                buf.writeF32(static_cast<float>(vtx.x()));
                buf.writeF32(static_cast<float>(vtx.y()));
            }

            // 13 event-type buckets (0..12 inclusive per GMObject.cs line 383)
            const auto& buckets = objCompiledEvents[static_cast<size_t>(i)];
            const auto evTypePtrs = iff.beginPointerList(13);
            for (int et = 0; et < 13; ++et) {
                buf.patchOffsetHere(evTypePtrs[et]);
                const auto& evs = buckets[static_cast<size_t>(et)];
                const auto evPtrs = iff.beginPointerList(static_cast<uint32_t>(evs.size()));
                for (size_t k = 0; k < evs.size(); ++k) {
                    buf.patchOffsetHere(evPtrs[k]);
                    buf.writeI32(evs[k].subType);
                    emitCompiledEventAction(evs[k].codeIdx);
                }
            }
        }
    }

    // --- 16. ROOM ---
    iff.beginChunk("ROOM");
    {
        const auto ptrs = iff.beginPointerList(static_cast<uint32_t>(rooms.size()));
        for (int i = 0; i < rooms.size(); ++i) {
            buf.patchOffsetHere(ptrs[i]);
            const RoomResource* rm = rooms[i];
            iff.writeStringRef(rm->name);
            iff.writeStringRef(rm->caption);
            buf.writeI32(rm->width);
            buf.writeI32(rm->height);
            buf.writeI32(rm->speed);
            buf.writeBool32(rm->persistent);
            buf.writeU32(rm->bgColor);
            buf.writeBool32(rm->showBgColor);
            buf.writeI32(roomCodeIdx[i]);

            const int32_t rmFlags = (rm->enableViews ? 1 : 0) |
                                    (rm->clearViewBackground ? 2 : 0) |
                                    (!rm->clearDisplayBuffer ? 4 : 0);
            buf.writeI32(rmFlags);

            const uint32_t bgsPtr = buf.reserveU32();
            const uint32_t viewsPtr = buf.reserveU32();
            const uint32_t instsPtr = buf.reserveU32();
            const uint32_t tilesPtr = buf.reserveU32();

            buf.writeBool32(rm->physicsWorld);
            buf.writeI32(rm->physicsTop);
            buf.writeI32(rm->physicsLeft);
            buf.writeI32(rm->physicsRight);
            buf.writeI32(rm->physicsBottom);
            buf.writeF32(static_cast<float>(rm->physicsGravityX));
            buf.writeF32(static_cast<float>(rm->physicsGravityY));
            buf.writeF32(static_cast<float>(rm->physicsPixToMeters));

            // Backgrounds (8 slots)
            buf.patchOffsetHere(bgsPtr);
            {
                const auto bPtrs = iff.beginPointerList(8);
                for (int b = 0; b < 8; ++b) {
                    buf.patchOffsetHere(bPtrs[b]);
                    const auto& bg = rm->backgrounds[b];
                    buf.writeBool32(bg.visible);
                    buf.writeBool32(bg.foreground);
                    buf.writeI32(findIdx(bgIndex, bg.bgName, -1));
                    buf.writeI32(bg.x);
                    buf.writeI32(bg.y);
                    buf.writeBool32(bg.tileH);
                    buf.writeBool32(bg.tileV);
                    buf.writeI32(bg.hSpeed);
                    buf.writeI32(bg.vSpeed);
                    buf.writeBool32(bg.stretch);
                }
            }

            // Views (8 slots)
            buf.patchOffsetHere(viewsPtr);
            {
                const auto vPtrs = iff.beginPointerList(8);
                for (int v = 0; v < 8; ++v) {
                    buf.patchOffsetHere(vPtrs[v]);
                    const auto& vw = rm->views[v];
                    buf.writeBool32(vw.visible);
                    buf.writeI32(vw.xView);
                    buf.writeI32(vw.yView);
                    buf.writeI32(vw.wView);
                    buf.writeI32(vw.hView);
                    buf.writeI32(vw.xPort);
                    buf.writeI32(vw.yPort);
                    buf.writeI32(vw.wPort);
                    buf.writeI32(vw.hPort);
                    buf.writeI32(vw.hBorder);
                    buf.writeI32(vw.vBorder);
                    buf.writeI32(vw.hSpeed);
                    buf.writeI32(vw.vSpeed);
                    buf.writeI32(findIdx(objIndex, vw.followObjName, -1));
                }
            }

            // Instances
            buf.patchOffsetHere(instsPtr);
            {
                const auto iPtrs = iff.beginPointerList(static_cast<uint32_t>(rm->instances.size()));
                for (int k = 0; k < rm->instances.size(); ++k) {
                    buf.patchOffsetHere(iPtrs[k]);
                    const auto& inst = rm->instances[k];
                    buf.writeI32(inst.x);
                    buf.writeI32(inst.y);
                    buf.writeI32(findIdx(objIndex, inst.objName, -1));
                    buf.writeU32(compiledInstIds[i][k]);
                    buf.writeI32(instCodeIdx[i][k]);
                    buf.writeF32(static_cast<float>(inst.scaleX));
                    buf.writeF32(static_cast<float>(inst.scaleY));
                    buf.writeU32(swapRedBlueKeepAlpha(inst.colour));
                    buf.writeF32(static_cast<float>(inst.rotation));
                    buf.writeI32(-1); // PreCreate code (GMS 1.4.1763)
                }
            }

            // Tiles
            buf.patchOffsetHere(tilesPtr);
            {
                const auto tPtrs = iff.beginPointerList(static_cast<uint32_t>(rm->tiles.size()));
                for (int k = 0; k < rm->tiles.size(); ++k) {
                    buf.patchOffsetHere(tPtrs[k]);
                    const auto& tl = rm->tiles[k];
                    buf.writeI32(tl.x);
                    buf.writeI32(tl.y);
                    buf.writeI32(findIdx(bgIndex, tl.bgName, -1));
                    buf.writeI32(tl.xo);
                    buf.writeI32(tl.yo);
                    buf.writeI32(tl.w);
                    buf.writeI32(tl.h);
                    buf.writeI32(tl.depth);
                    buf.writeU32(compiledTileIds[i][k]);
                    buf.writeF32(static_cast<float>(tl.scaleX));
                    buf.writeF32(static_cast<float>(tl.scaleY));
                    buf.writeU32(swapRedBlueKeepAlpha(tl.colour));
                }
            }
        }
    }

    // --- 17. DAFL (empty chunk; included files written externally to outputDir) ---
    iff.beginChunk("DAFL");
    int copiedIncludedFiles = 0;
    const QDir projRootDir = project.filePath.isEmpty() ? QDir() : QFileInfo(project.filePath).absoluteDir();
    for (const auto& inc : project.includedFiles) {
        if (!maskAllowsTarget(inc.configCopyToMask, cfgName, options.targetMask)) {
            continue;
        }
        QString rel = inc.filePath.isEmpty() ? (inc.origName.isEmpty() ? inc.name : inc.origName) : inc.filePath;
        rel.replace(QLatin1Char('\\'), QLatin1Char('/'));
        if (rel.startsWith(QLatin1Char('/'))) rel.remove(0, 1);
        if (rel.startsWith(QStringLiteral("datafiles/"), Qt::CaseInsensitive)) rel.remove(0, 10);
        if (rel.isEmpty()) continue;

        QByteArray payload = inc.data;
        bool hasPayload = !payload.isEmpty() || inc.exists;
        if (payload.isEmpty() && !project.filePath.isEmpty()) {
            QString diskSrc = projRootDir.filePath(QStringLiteral("datafiles/") + rel);
            if (!QFileInfo::exists(diskSrc) && !inc.origName.isEmpty()) {
                diskSrc = projRootDir.filePath(QStringLiteral("datafiles/") + inc.origName);
            }
            if (QFileInfo::exists(diskSrc)) {
                QFile sf(diskSrc);
                if (sf.open(QIODevice::ReadOnly)) {
                    payload = sf.readAll();
                    hasPayload = true;
                }
            }
        }
        if (!hasPayload) continue;

        const QString dst = QDir(outDir).filePath(rel);
        QDir().mkpath(QFileInfo(dst).absolutePath());
        QSaveFile f(dst);
        if (f.open(QIODevice::WriteOnly)) {
            if (!payload.isEmpty()) {
                f.write(payload);
            }
            if (f.commit()) {
                ++copiedIncludedFiles;
            }
        }
    }
    if (options.verbose && copiedIncludedFiles > 0) {
        log(QStringLiteral("Copied %1 included file(s) to output directory.").arg(copiedIncludedFiles));
    }

    // --- 18. TPAG ---
    iff.beginChunk("TPAG");
    {
        const auto& entries = packer.tpagEntries();
        const auto ptrs = iff.beginPointerList(static_cast<uint32_t>(entries.size()));
        for (int i = 0; i < entries.size(); ++i) {
            buf.patchOffsetHere(ptrs[i]);
            iff.resolvePatchTargetHere(tpagHandles[i]);
            const auto& e = entries[i];
            buf.writeI16(e.sourceX);
            buf.writeI16(e.sourceY);
            buf.writeI16(e.sourceW);
            buf.writeI16(e.sourceH);
            buf.writeI16(e.targetX);
            buf.writeI16(e.targetY);
            buf.writeI16(e.targetW);
            buf.writeI16(e.targetH);
            buf.writeI16(e.boundingW);
            buf.writeI16(e.boundingH);
            buf.writeI16(e.texturePageIndex);
        }
    }

    // --- 19. CODE (GMS 1.4.1763 Class149::vmethod_6 exact layout) ---
    std::vector<uint32_t> unitOutputBase(codeUnits.size(), 0);
    iff.beginChunk("CODE");
    {
        const auto ptrs = iff.beginPointerList(static_cast<uint32_t>(codeUnits.size()));
        if (!codeUnits.empty()) {
            // Emit all bytecode blobs contiguously before entry headers & patch push.s STRG indices
            for (size_t i = 0; i < codeUnits.size(); ++i) {
                unitOutputBase[i] = buf.pos32();
                const auto& u = codeUnits[i];
                buf.writeRaw(u.bytecode.data(), u.bytecode.size());
                for (const auto& sp : u.stringPatches) {
                    const uint32_t strIdx = iff.internString(sp.value);
                    buf.patchU32(unitOutputBase[i] + sp.operandOffset, strIdx);
                }
            }
            buf.alignTo(4);

            for (size_t i = 0; i < codeUnits.size(); ++i) {
                buf.patchOffsetHere(ptrs[i]);
                const auto& u = codeUnits[i];
                iff.writeStringRef(u.name);
                buf.writeI32(static_cast<int32_t>(u.bytecode.size()));
                const int16_t numLocals = static_cast<int16_t>(u.localVars.size());
                const uint16_t flags = (numLocals == 0) ? 4u : 0u;
                buf.writeI16(numLocals);
                buf.writeI16(static_cast<int16_t>((u.numArguments & 0x1FFF) | (flags << 13)));
                const int32_t relOffset = static_cast<int32_t>(unitOutputBase[i]) - static_cast<int32_t>(buf.pos32());
                buf.writeI32(relOffset);
                buf.writeI32(0); // Sub-function offset
            }
        }
    }

    // --- 20. VARI (GMS 1.4.1763 Class149::vmethod_5 exact layout & 28-bit linked list) ---
    struct VariEntry {
        std::string name;
        int32_t instanceType = -1;
        int32_t varId = 0;
        std::vector<uint32_t> absOffsets;
    };
    struct CodeLocalPair {
        int32_t localId = 0;
        std::string name;
    };
    std::vector<std::vector<CodeLocalPair>> codeLocals(codeUnits.size());

    iff.beginChunk("VARI");
    {
        std::vector<VariEntry> variEntries;
        std::unordered_map<std::string, size_t> variMap;
        int32_t nextInstOrGlobalId = 0;
        int32_t maxLocals = 0;

        for (size_t ci = 0; ci < codeUnits.size(); ++ci) {
            int32_t localCounter = 0;
            for (const auto& vp : codeUnits[ci].varPatches) {
                std::string key;
                key.reserve(vp.name.size() + 16);
                key.push_back(static_cast<char>('0' + static_cast<int>(vp.scope)));
                key.push_back(':');
                if (vp.scope == VmVarScope::Local) {
                    key += std::to_string(ci);
                    key.push_back(':');
                }
                key += vp.name;

                auto it = variMap.find(key);
                size_t entryIdx = 0;
                if (it == variMap.end()) {
                    entryIdx = variEntries.size();
                    variMap.emplace(std::move(key), entryIdx);
                    VariEntry ve;
                    ve.name = vp.name;
                    if (vp.scope == VmVarScope::Global) {
                        ve.instanceType = -5;
                        ve.varId = nextInstOrGlobalId++;
                    } else if (vp.scope == VmVarScope::Local) {
                        ve.instanceType = -7;
                        ve.varId = localCounter++;
                        codeLocals[ci].push_back({ve.varId, vp.name});
                    } else {
                        ve.instanceType = -1;
                        if (GmlBuiltins::isAnyBuiltinVariable(vp.name)) {
                            ve.varId = -6;
                        } else {
                            ve.varId = nextInstOrGlobalId++;
                        }
                    }
                    variEntries.push_back(std::move(ve));
                } else {
                    entryIdx = it->second;
                }

                if (vp.byteOffset >= 0) {
                    variEntries[entryIdx].absOffsets.push_back(
                        unitOutputBase[ci] + static_cast<uint32_t>(vp.byteOffset));
                }
            }
            if (localCounter > maxLocals) {
                maxLocals = localCounter;
            }
        }

        buf.writeI32(nextInstOrGlobalId);
        buf.writeI32(nextInstOrGlobalId);
        buf.writeI32(maxLocals);

        for (const auto& ve : variEntries) {
            iff.writeStringRef(ve.name);
            buf.writeI32(ve.instanceType);
            buf.writeI32(ve.varId);
            buf.writeI32(static_cast<int32_t>(ve.absOffsets.size()));
            buf.writeI32(ve.absOffsets.empty() ? -1 : static_cast<int32_t>(ve.absOffsets.front()));

            // Patch GMS 1.4 28-bit relative occurrence linked list directly in RAM
            for (size_t k = 0; k + 1 < ve.absOffsets.size(); ++k) {
                const uint32_t site = ve.absOffsets[k] + 4u;
                const uint32_t curWord = buf.readU32(site);
                const uint32_t delta = (ve.absOffsets[k + 1] - ve.absOffsets[k]) & VmVarFlags::kOffsetMask14;
                buf.patchU32(site, (curWord & VmVarFlags::kFlagsMask14) | delta);
            }
        }
    }

    // --- 21. FUNC (GMS 1.4.1763 Class149::vmethod_4 exact layout + CodeLocals) ---
    iff.beginChunk("FUNC");
    {
        struct FuncEntry {
            std::string name;
            std::vector<uint32_t> absOffsets;
        };
        std::vector<FuncEntry> funcEntries;
        std::unordered_map<std::string, size_t> funcMap;

        for (size_t ci = 0; ci < codeUnits.size(); ++ci) {
            for (const auto& fp : codeUnits[ci].funcPatches) {
                auto it = funcMap.find(fp.name);
                size_t idx = 0;
                if (it == funcMap.end()) {
                    idx = funcEntries.size();
                    funcMap.emplace(fp.name, idx);
                    funcEntries.push_back({fp.name, {}});
                } else {
                    idx = it->second;
                }
                funcEntries[idx].absOffsets.push_back(unitOutputBase[ci] + fp.byteOffset);
            }
        }

        buf.writeI32(static_cast<int32_t>(funcEntries.size()));
        for (const auto& fe : funcEntries) {
            iff.writeStringRef(fe.name);
            buf.writeI32(static_cast<int32_t>(fe.absOffsets.size()));
            buf.writeI32(static_cast<int32_t>(fe.absOffsets.front()));
            for (size_t k = 0; k + 1 < fe.absOffsets.size(); ++k) {
                const uint32_t site = fe.absOffsets[k] + 4u;
                buf.patchI32(site, static_cast<int32_t>(fe.absOffsets[k + 1] - fe.absOffsets[k]));
            }
        }

        // Mandatory GMS 1.4 CodeLocals table
        buf.writeI32(static_cast<int32_t>(codeUnits.size()));
        for (size_t ci = 0; ci < codeUnits.size(); ++ci) {
            buf.writeI32(static_cast<int32_t>(codeLocals[ci].size()));
            iff.writeStringRef(codeUnits[ci].name);
            for (const auto& lp : codeLocals[ci]) {
                buf.writeI32(lp.localId);
                iff.writeStringRef(lp.name);
            }
        }
    }

    // --- 22. STRG ---
    iff.writeStrgChunk();

    // --- 23. TXTR (128-byte aligned chunk + 128-byte aligned PNG blobs) ---
    iff.beginChunk("TXTR", 128);
    {
        const auto& pages = packer.pages();
        const auto ptrs = iff.beginPointerList(static_cast<uint32_t>(pages.size()));
        std::vector<uint32_t> pngPtrSites(static_cast<size_t>(pages.size()));
        for (int i = 0; i < pages.size(); ++i) {
            buf.patchOffsetHere(ptrs[i]);
            buf.writeI32(pages[i].scaled);
            pngPtrSites[i] = buf.reserveU32();
        }
        for (int i = 0; i < pages.size(); ++i) {
            buf.alignTo(128);
            buf.patchOffsetHere(pngPtrSites[i]);
            buf.writeRaw(pages[i].pngBytes.constData(), static_cast<size_t>(pages[i].pngBytes.size()));
        }
    }

    // --- 24. AUDO (default audio group 0) ---
    iff.beginChunk("AUDO");
    {
        const auto& grp0 = groupAudoPayloads[0];
        const auto ptrs = iff.beginPointerList(static_cast<uint32_t>(grp0.size()));
        for (int i = 0; i < grp0.size(); ++i) {
            buf.alignTo(4);
            buf.patchOffsetHere(ptrs[i]);
            const QByteArray& bytes = grp0[i];
            buf.writeI32(static_cast<int32_t>(bytes.size()));
            buf.writeRaw(bytes.constData(), static_cast<size_t>(bytes.size()));
        }
    }

    iff.endForm();

    // Emit external audiogroup<N>.dat files for non-default Audio Groups (matching WADSaver::method_4)
    for (int g = 1; g < groupAudoPayloads.size(); ++g) {
        const auto& grpBytes = groupAudoPayloads[g];
        if (grpBytes.isEmpty()) continue;
        IffWriter grpIff(1024 * 1024);
        auto& gbuf = grpIff.buf();
        grpIff.beginForm();
        grpIff.beginChunk("AUDO");
        const auto ptrs = grpIff.beginPointerList(static_cast<uint32_t>(grpBytes.size()));
        for (int i = 0; i < grpBytes.size(); ++i) {
            gbuf.alignTo(4);
            gbuf.patchOffsetHere(ptrs[i]);
            gbuf.writeI32(static_cast<int32_t>(grpBytes[i].size()));
            gbuf.writeRaw(grpBytes[i].constData(), static_cast<size_t>(grpBytes[i].size()));
        }
        grpIff.endForm();

        const QString grpPath = QDir(outDir).filePath(QStringLiteral("audiogroup%1.dat").arg(g));
        QSaveFile gf(grpPath);
        if (gf.open(QIODevice::WriteOnly)) {
            gf.write(reinterpret_cast<const char*>(gbuf.data()), static_cast<qint64>(gbuf.size()));
            gf.commit();
        }
    }

    // ------------------------------------------------------------------------
    // 5. Write data package (<gameName>.win / .unx / .ios), optional .yydebug, & options.ini
    // ------------------------------------------------------------------------
    const QString tgtLow = options.targetMachine.trimmed().toLower();
    QString dataExt = QStringLiteral(".win");
    QString iniSection = QStringLiteral("Windows");
    if (tgtLow == QStringLiteral("ubuntu") || tgtLow == QStringLiteral("linux")) {
        dataExt = QStringLiteral(".unx");
        iniSection = QStringLiteral("Linux");
    } else if (tgtLow == QStringLiteral("mac") || tgtLow == QStringLiteral("macos") || tgtLow == QStringLiteral("osx")) {
        dataExt = QStringLiteral(".ios");
        iniSection = QStringLiteral("Mac");
    }
    const QString winPath = QDir(outDir).filePath(gameName + dataExt);
    {
        QSaveFile outFile(winPath);
        if (!outFile.open(QIODevice::WriteOnly)) {
            result.diagnostics.append({DiagnosticSeverity::Error, QString(), 0, 0,
                                       QStringLiteral("Unable to write output file: %1").arg(winPath)});
            return result;
        }
        const qint64 written = outFile.write(reinterpret_cast<const char*>(buf.data()),
                                             static_cast<qint64>(buf.size()));
        if (written != static_cast<qint64>(buf.size()) || !outFile.commit()) {
            result.diagnostics.append({DiagnosticSeverity::Error, QString(), 0, 0,
                                       QStringLiteral("Failed committing output file: %1").arg(winPath)});
            return result;
        }
    }

    // Emit GMS 1.4 .yydebug IFF symbol database (WADSaver::method_3 + Class149 exact layout:
    // SCPT, DBGI, INST, LOCL, STRG) whenever debug mode is enabled so GMDebug.exe can map
    // VM bytecode offsets back to GML source lines, breakpoints, and local variables.
    // On non-debug builds, remove any stale .yydebug next to the output package because
    // Runner.exe unconditionally auto-loads <gameName>.yydebug if present and crashes with
    // 0xC0000005 when its code-unit count/layout no longer matches the newly built data file.
    const QString yydebugPath = QDir(outDir).filePath(gameName + QStringLiteral(".yydebug"));
    if (options.debugMode) {
        IffWriter dbgIff(256 * 1024);
        auto& dbuf = dbgIff.buf();
        dbgIff.beginForm();

        // 1. SCPT: Raw GML source string per CODE entry
        dbgIff.beginChunk("SCPT");
        {
            const auto ptrs = dbgIff.beginPointerList(static_cast<uint32_t>(codeUnits.size()));
            for (size_t ci = 0; ci < codeUnits.size(); ++ci) {
                dbuf.patchOffsetHere(ptrs[ci]);
                const QByteArray& src = jobs[ci].sourceUtf8;
                dbgIff.writeStringRef(std::string_view(src.constData(), static_cast<size_t>(src.size())));
            }
        }

        // 2. DBGI: (bytecodeOffset, utf16SourceCharOffset) pairs per CODE entry
        dbgIff.beginChunk("DBGI");
        {
            const auto ptrs = dbgIff.beginPointerList(static_cast<uint32_t>(codeUnits.size()));
            for (size_t ci = 0; ci < codeUnits.size(); ++ci) {
                dbuf.patchOffsetHere(ptrs[ci]);
                const auto& di = codeUnits[ci].debugInfo;
                dbuf.writeI32(static_cast<int32_t>(di.size()));
                for (int32_t v : di) {
                    dbuf.writeI32(v);
                }
            }
        }

        // 3. INST: Room instance names corresponding to gml_RoomCC_* creation code entries
        dbgIff.beginChunk("INST");
        {
            const auto ptrs = dbgIff.beginPointerList(static_cast<uint32_t>(instDebugNames.size()));
            for (size_t i = 0; i < instDebugNames.size(); ++i) {
                dbuf.patchOffsetHere(ptrs[i]);
                dbgIff.writeStringRef(instDebugNames[i]);
            }
        }

        // 4. LOCL: Local variable slot tables per CODE entry
        dbgIff.beginChunk("LOCL");
        {
            const auto ptrs = dbgIff.beginPointerList(static_cast<uint32_t>(codeUnits.size()));
            for (size_t ci = 0; ci < codeUnits.size(); ++ci) {
                dbuf.patchOffsetHere(ptrs[ci]);
                dbuf.writeI32(static_cast<int32_t>(codeLocals[ci].size()));
                dbgIff.writeStringRef(codeUnits[ci].name);
                for (const auto& lp : codeLocals[ci]) {
                    dbuf.writeI32(lp.localId);
                    dbgIff.writeStringRef(lp.name);
                }
            }
        }

        // 5. STRG: String pool
        dbgIff.writeStrgChunk();
        dbgIff.endForm();

        QSaveFile dbgFile(yydebugPath);
        if (dbgFile.open(QIODevice::WriteOnly)) {
            dbgFile.write(reinterpret_cast<const char*>(dbuf.data()), static_cast<qint64>(dbuf.size()));
            dbgFile.commit();
        }
    } else {
        if (QFile::exists(yydebugPath)) {
            QFile::remove(yydebugPath);
        }
        const QString stdYydebug = QDir(outDir).filePath(QStringLiteral("data.yydebug"));
        if (stdYydebug != yydebugPath && QFile::exists(stdYydebug)) {
            QFile::remove(stdYydebug);
        }
    }

    // Write Runner options.ini alongside data package
    {
        const QString iniPath = QDir(outDir).filePath(QStringLiteral("options.ini"));
        QSaveFile iniFile(iniPath);
        if (iniFile.open(QIODevice::WriteOnly | QIODevice::Text)) {
            QString iniContent = QStringLiteral(
                "[%1]\n"
                "CreateTexturesOnDemand=%2\n"
                "AlternateSyncMethod=%3\n"
                "VertexBufferMethod=%4\n"
                "SleepMargin=%5\n")
                .arg(iniSection)
                .arg(parseOptBool(activeCfg, QStringLiteral("option_windows_create_textures_on_demand"), false) ? 1 : 0)
                .arg(parseOptBool(activeCfg, QStringLiteral("option_windows_alternate_sync_method"), false) ? 1 : 0)
                .arg(parseOptInt(activeCfg, QStringLiteral("option_windows_vertex_buffer_method2"), 1))
                .arg(optSleepMargin);
            if (options.debugMode && iniSection != QStringLiteral("Windows")) {
                // Linux / macOS GMS 1.4 runners require NewDebugger=True in options.ini
                // to activate the TCP debug server alongside -debug.
                iniContent += QStringLiteral(
                    "Debug=True\n"
                    "NewDebugger=True\n"
                    "debugIP=127.0.0.1:%1\n")
                    .arg(options.debuggerPort);
            }
            iniFile.write(iniContent.toUtf8());
            iniFile.commit();
        }
    }

    result.iffWriteMs = iffTimer.elapsed();
    result.elapsedMs = totalTimer.elapsed();
    result.outputDataPath = winPath;
    result.outputBytes = static_cast<qint64>(buf.size());
    result.ok = true;

    log(QStringLiteral("gm-compiler: built %1 (%2 bytes, %3 code unit(s), %4 TPAG, %5 texture page(s)) in %6 ms "
                       "[assets %7 ms | textures %8 ms | GML %9 ms | IFF write %10 ms].")
            .arg(QDir::toNativeSeparators(winPath))
            .arg(result.outputBytes)
            .arg(codeUnits.size())
            .arg(result.tpagEntryCount)
            .arg(result.texturePageCount)
            .arg(result.elapsedMs)
            .arg(result.assetPackMs)
            .arg(result.texturePackMs)
            .arg(result.codeCompileMs)
            .arg(result.iffWriteMs));

    return result;
}

} // namespace gmide::compiler
