#include "compiler/assets/AudioTranscoder.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

// Pure in-memory miniaudio declarations (implemented in MiniaudioImpl.c)
#define MA_NO_DEVICE_IO
#define MA_NO_ENGINE
#define MA_NO_NODE_GRAPH
#define MA_NO_GENERATION
#define MA_NO_ENCODING
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_THREADING
#include "miniaudio.h"

#include <ogg/ogg.h>
#include <vorbis/codec.h>
#include <vorbis/vorbisenc.h>
#include <vorbis/vorbisfile.h>

namespace gmide::compiler {

namespace {

uint64_t fnv1a64(const void* data, size_t len, uint64_t seed = 14695981039346656037ull) noexcept {
    constexpr uint64_t kPrime = 1099511628211ull;
    const auto* p = static_cast<const uint8_t*>(data);
    uint64_t h = seed;
    for (size_t i = 0; i < len; ++i) {
        h ^= p[i];
        h *= kPrime;
    }
    return h;
}

uint64_t mixHash(uint64_t h, uint64_t v) noexcept {
    h ^= v;
    h *= 1099511628211ull;
    return h;
}

uint16_t readLE16(const uint8_t* p) noexcept {
    uint16_t v = 0;
    std::memcpy(&v, p, 2);
    return v;
}

uint32_t readLE32(const uint8_t* p) noexcept {
    uint32_t v = 0;
    std::memcpy(&v, p, 4);
    return v;
}

// Fast-path RIFF PCM WAV header check (~2 us, zero allocation).
bool matchesTargetPcmWav(const QByteArray& raw, int targetChannels, int targetSampleRate, int targetBitDepth) noexcept {
    if (raw.size() < 44) return false;
    const auto* p = reinterpret_cast<const uint8_t*>(raw.constData());
    const size_t n = static_cast<size_t>(raw.size());
    if (std::memcmp(p, "RIFF", 4) != 0 || std::memcmp(p + 8, "WAVE", 4) != 0) {
        return false;
    }

    size_t pos = 12;
    bool foundFmt = false;
    bool foundData = false;
    while (pos + 8 <= n) {
        const uint32_t chunkSize = readLE32(p + pos + 4);
        const size_t payload = pos + 8;
        if (payload + chunkSize > n) break;

        if (std::memcmp(p + pos, "fmt ", 4) == 0 && chunkSize >= 16) {
            const uint16_t audioFmt = readLE16(p + payload + 0);
            const uint16_t channels = readLE16(p + payload + 2);
            const uint32_t sampleRate = readLE32(p + payload + 4);
            const uint16_t bitsPerSample = readLE16(p + payload + 14);
            if (audioFmt != 1 ||
                static_cast<int>(channels) != targetChannels ||
                static_cast<int>(sampleRate) != targetSampleRate ||
                static_cast<int>(bitsPerSample) != targetBitDepth) {
                return false;
            }
            foundFmt = true;
        } else if (std::memcmp(p + pos, "data", 4) == 0) {
            foundData = (chunkSize > 0);
        }

        pos = payload + chunkSize + (chunkSize & 1u);
    }
    return foundFmt && foundData;
}

// Memory-backed callbacks for libvorbisfile (Ogg Vorbis inspection & decoding)
struct OggMemStream {
    const uint8_t* data = nullptr;
    size_t size = 0;
    size_t pos = 0;
};

size_t oggMemRead(void* ptr, size_t size, size_t nmemb, void* datasource) {
    auto* ms = static_cast<OggMemStream*>(datasource);
    if (!ms || size == 0 || nmemb == 0) return 0;
    const size_t availBytes = (ms->pos < ms->size) ? (ms->size - ms->pos) : 0;
    const size_t maxItems = availBytes / size;
    const size_t count = std::min(nmemb, maxItems);
    if (count > 0) {
        std::memcpy(ptr, ms->data + ms->pos, count * size);
        ms->pos += count * size;
    }
    return count;
}

int oggMemSeek(void* datasource, ogg_int64_t offset, int whence) {
    auto* ms = static_cast<OggMemStream*>(datasource);
    if (!ms) return -1;
    int64_t target = 0;
    if (whence == SEEK_SET) target = offset;
    else if (whence == SEEK_CUR) target = static_cast<int64_t>(ms->pos) + offset;
    else if (whence == SEEK_END) target = static_cast<int64_t>(ms->size) + offset;
    else return -1;
    if (target < 0 || static_cast<size_t>(target) > ms->size) return -1;
    ms->pos = static_cast<size_t>(target);
    return 0;
}

long oggMemTell(void* datasource) {
    auto* ms = static_cast<OggMemStream*>(datasource);
    return ms ? static_cast<long>(ms->pos) : -1;
}

bool matchesTargetOggVorbis(const QByteArray& raw, int targetChannels, int targetSampleRate, int targetBitRateKbps) {
    if (!AudioTranscoder::isOgg(raw)) return false;
    OggMemStream ms{reinterpret_cast<const uint8_t*>(raw.constData()), static_cast<size_t>(raw.size()), 0};
    ov_callbacks cbs{oggMemRead, oggMemSeek, nullptr, oggMemTell};
    OggVorbis_File vf;
    if (ov_open_callbacks(&ms, &vf, nullptr, 0, cbs) != 0) {
        return false;
    }
    const vorbis_info* vi = ov_info(&vf, -1);
    bool match = false;
    if (vi && vi->channels == targetChannels && vi->rate == targetSampleRate) {
        // Bypass re-encoding if nominal bitrate isn't excessively above requested bitrate
        const long nominalKbps = (vi->bitrate_nominal > 0) ? (vi->bitrate_nominal / 1000) : 0;
        if (nominalKbps <= 0 || nominalKbps <= targetBitRateKbps + 32) {
            match = true;
        }
    }
    ov_clear(&vf);
    return match;
}

// Decode Ogg Vorbis in RAM to interleaved float32 PCM, then resample/remix via miniaudio if needed.
bool decodeOggToFloatPcm(const QByteArray& raw,
                         int targetChannels,
                         int targetSampleRate,
                         std::vector<float>& outInterleaved) {
    OggMemStream ms{reinterpret_cast<const uint8_t*>(raw.constData()), static_cast<size_t>(raw.size()), 0};
    ov_callbacks cbs{oggMemRead, oggMemSeek, nullptr, oggMemTell};
    OggVorbis_File vf;
    if (ov_open_callbacks(&ms, &vf, nullptr, 0, cbs) != 0) {
        return false;
    }

    const vorbis_info* vi = ov_info(&vf, -1);
    if (!vi || vi->channels <= 0 || vi->rate <= 0) {
        ov_clear(&vf);
        return false;
    }
    const int srcChannels = vi->channels;
    const int srcRate = static_cast<int>(vi->rate);

    const ogg_int64_t totalPcm = ov_pcm_total(&vf, -1);
    std::vector<float> srcInterleaved;
    if (totalPcm > 0 && totalPcm < 200000000LL) {
        srcInterleaved.reserve(static_cast<size_t>(totalPcm) * static_cast<size_t>(srcChannels));
    }

    int bitstream = 0;
    float** pcmChannels = nullptr;
    for (;;) {
        const long framesRead = ov_read_float(&vf, &pcmChannels, 4096, &bitstream);
        if (framesRead <= 0) break;
        const size_t base = srcInterleaved.size();
        srcInterleaved.resize(base + static_cast<size_t>(framesRead) * static_cast<size_t>(srcChannels));
        float* dst = srcInterleaved.data() + base;
        for (long f = 0; f < framesRead; ++f) {
            for (int c = 0; c < srcChannels; ++c) {
                dst[static_cast<size_t>(f) * static_cast<size_t>(srcChannels) + static_cast<size_t>(c)] = pcmChannels[c][f];
            }
        }
    }
    ov_clear(&vf);

    if (srcInterleaved.empty()) {
        outInterleaved.clear();
        return true;
    }

    if (srcChannels == targetChannels && srcRate == targetSampleRate) {
        outInterleaved = std::move(srcInterleaved);
        return true;
    }

    // Resample & remix via miniaudio data converter
    ma_data_converter_config cfg = ma_data_converter_config_init(
        ma_format_f32, ma_format_f32,
        static_cast<ma_uint32>(srcChannels), static_cast<ma_uint32>(targetChannels),
        static_cast<ma_uint32>(srcRate), static_cast<ma_uint32>(targetSampleRate));
    ma_data_converter conv;
    if (ma_data_converter_init(&cfg, nullptr, &conv) != MA_SUCCESS) {
        return false;
    }

    const ma_uint64 inFrames = static_cast<ma_uint64>(srcInterleaved.size() / static_cast<size_t>(srcChannels));
    ma_uint64 expectedOut = 0;
    ma_data_converter_get_expected_output_frame_count(&conv, inFrames, &expectedOut);
    outInterleaved.resize(static_cast<size_t>(expectedOut + 64) * static_cast<size_t>(targetChannels));

    ma_uint64 framesIn = inFrames;
    ma_uint64 framesOut = expectedOut + 64;
    const ma_result rc = ma_data_converter_process_pcm_frames(
        &conv, srcInterleaved.data(), &framesIn, outInterleaved.data(), &framesOut);
    ma_data_converter_uninit(&conv, nullptr);
    if (rc != MA_SUCCESS) {
        return false;
    }
    outInterleaved.resize(static_cast<size_t>(framesOut) * static_cast<size_t>(targetChannels));
    return true;
}

// Decode WAV / MP3 / FLAC in RAM with integrated resampling & channel conversion via miniaudio.
bool decodeMiniaudioToFloatPcm(const QByteArray& raw,
                               int targetChannels,
                               int targetSampleRate,
                               std::vector<float>& outInterleaved) {
    ma_decoder_config cfg = ma_decoder_config_init(
        ma_format_f32, static_cast<ma_uint32>(targetChannels), static_cast<ma_uint32>(targetSampleRate));
    ma_decoder dec;
    if (ma_decoder_init_memory(raw.constData(), static_cast<size_t>(raw.size()), &cfg, &dec) != MA_SUCCESS) {
        return false;
    }

    ma_uint64 totalFrames = 0;
    if (ma_decoder_get_length_in_pcm_frames(&dec, &totalFrames) == MA_SUCCESS &&
        totalFrames > 0 && totalFrames < 200000000ULL) {
        outInterleaved.reserve(static_cast<size_t>(totalFrames) * static_cast<size_t>(targetChannels));
    }

    constexpr ma_uint64 kChunkFrames = 8192;
    std::vector<float> chunk(static_cast<size_t>(kChunkFrames) * static_cast<size_t>(targetChannels));
    for (;;) {
        ma_uint64 framesRead = 0;
        const ma_result r = ma_decoder_read_pcm_frames(&dec, chunk.data(), kChunkFrames, &framesRead);
        if (framesRead > 0) {
            const size_t samples = static_cast<size_t>(framesRead) * static_cast<size_t>(targetChannels);
            outInterleaved.insert(outInterleaved.end(), chunk.begin(), chunk.begin() + static_cast<ptrdiff_t>(samples));
        }
        if (framesRead < kChunkFrames || r != MA_SUCCESS) {
            break;
        }
    }

    ma_decoder_uninit(&dec);
    return !outInterleaved.empty();
}

QByteArray encodeWavPcm(const std::vector<float>& pcm, int channels, int sampleRate, int bitDepth) {
    const int bytesPerSample = (bitDepth == 8) ? 1 : 2;
    const uint32_t dataBytes = static_cast<uint32_t>(pcm.size() * static_cast<size_t>(bytesPerSample));
    const uint32_t riffSize = 36u + dataBytes;
    const uint32_t byteRate = static_cast<uint32_t>(sampleRate * channels * bytesPerSample);
    const uint16_t blockAlign = static_cast<uint16_t>(channels * bytesPerSample);

    QByteArray out(static_cast<qsizetype>(44u + dataBytes), Qt::Uninitialized);
    auto* dst = reinterpret_cast<uint8_t*>(out.data());

    auto writeU16 = [&](size_t off, uint16_t v) { std::memcpy(dst + off, &v, 2); };
    auto writeU32 = [&](size_t off, uint32_t v) { std::memcpy(dst + off, &v, 4); };

    std::memcpy(dst + 0, "RIFF", 4);
    writeU32(4, riffSize);
    std::memcpy(dst + 8, "WAVE", 4);
    std::memcpy(dst + 12, "fmt ", 4);
    writeU32(16, 16u); // PCM fmt chunk size
    writeU16(20, 1u);  // PCM format tag
    writeU16(22, static_cast<uint16_t>(channels));
    writeU32(24, static_cast<uint32_t>(sampleRate));
    writeU32(28, byteRate);
    writeU16(32, blockAlign);
    writeU16(34, static_cast<uint16_t>(bitDepth));
    std::memcpy(dst + 36, "data", 4);
    writeU32(40, dataBytes);

    if (bitDepth == 8) {
        uint8_t* s = dst + 44;
        for (size_t i = 0; i < pcm.size(); ++i) {
            const float f = std::clamp(pcm[i], -1.0f, 1.0f);
            s[i] = static_cast<uint8_t>(std::clamp<int>(static_cast<int>(std::lround(f * 127.5f + 128.0f)), 0, 255));
        }
    } else {
        auto* s = reinterpret_cast<int16_t*>(dst + 44);
        for (size_t i = 0; i < pcm.size(); ++i) {
            const float f = std::clamp(pcm[i], -1.0f, 1.0f);
            s[i] = static_cast<int16_t>(std::clamp<int>(static_cast<int>(std::lround(f * 32767.0f)), -32768, 32767));
        }
    }
    return out;
}

bool encodeOggVorbis(const std::vector<float>& pcm,
                     int channels,
                     int sampleRate,
                     int bitRateKbps,
                     uint32_t serial,
                     QByteArray& outOgg) {
    // Match GMS 1.4 GMSound.cs quality curve: aq = min(bitRate / 64, 6) -> libvorbis quality 0.1..0.6
    const float quality = std::clamp(std::min(static_cast<float>(bitRateKbps) / 64.0f, 6.0f) * 0.1f, 0.1f, 0.6f);

    vorbis_info vi;
    vorbis_info_init(&vi);
    if (vorbis_encode_init_vbr(&vi, channels, sampleRate, quality) != 0) {
        vorbis_info_clear(&vi);
        return false;
    }

    vorbis_comment vc;
    vorbis_comment_init(&vc);
    vorbis_comment_add_tag(&vc, "ENCODER", "GameMaker-Qt gm-compiler");

    vorbis_dsp_state vd;
    vorbis_block vb;
    if (vorbis_analysis_init(&vd, &vi) != 0) {
        vorbis_comment_clear(&vc);
        vorbis_info_clear(&vi);
        return false;
    }
    vorbis_block_init(&vd, &vb);

    ogg_stream_state os;
    ogg_stream_init(&os, static_cast<int>(serial));

    outOgg.clear();
    outOgg.reserve(static_cast<qsizetype>(std::max<size_t>(4096, pcm.size() / 4)));

    ogg_packet hdr, hdrComm, hdrCode;
    vorbis_analysis_headerout(&vd, &vc, &hdr, &hdrComm, &hdrCode);
    ogg_stream_packetin(&os, &hdr);
    ogg_stream_packetin(&os, &hdrComm);
    ogg_stream_packetin(&os, &hdrCode);

    ogg_page og;
    while (ogg_stream_flush(&os, &og) != 0) {
        outOgg.append(reinterpret_cast<const char*>(og.header), static_cast<qsizetype>(og.header_len));
        outOgg.append(reinterpret_cast<const char*>(og.body), static_cast<qsizetype>(og.body_len));
    }

    const size_t totalFrames = pcm.size() / static_cast<size_t>(channels);
    constexpr size_t kBlockFrames = 4096;
    size_t offsetFrames = 0;
    bool eos = false;

    while (!eos) {
        if (offsetFrames < totalFrames) {
            const size_t chunk = std::min(kBlockFrames, totalFrames - offsetFrames);
            float** buffer = vorbis_analysis_buffer(&vd, static_cast<int>(chunk));
            const float* src = pcm.data() + offsetFrames * static_cast<size_t>(channels);
            for (size_t f = 0; f < chunk; ++f) {
                for (int c = 0; c < channels; ++c) {
                    buffer[c][f] = src[f * static_cast<size_t>(channels) + static_cast<size_t>(c)];
                }
            }
            vorbis_analysis_wrote(&vd, static_cast<int>(chunk));
            offsetFrames += chunk;
        } else {
            vorbis_analysis_wrote(&vd, 0);
        }

        while (vorbis_analysis_blockout(&vd, &vb) == 1) {
            vorbis_analysis(&vb, nullptr);
            vorbis_bitrate_addblock(&vb);
            ogg_packet op;
            while (vorbis_bitrate_flushpacket(&vd, &op) != 0) {
                ogg_stream_packetin(&os, &op);
                while (!eos) {
                    if (ogg_stream_pageout(&os, &og) == 0) break;
                    outOgg.append(reinterpret_cast<const char*>(og.header), static_cast<qsizetype>(og.header_len));
                    outOgg.append(reinterpret_cast<const char*>(og.body), static_cast<qsizetype>(og.body_len));
                    if (ogg_page_eos(&og)) eos = true;
                }
            }
        }
    }

    ogg_stream_clear(&os);
    vorbis_block_clear(&vb);
    vorbis_dsp_clear(&vd);
    vorbis_comment_clear(&vc);
    vorbis_info_clear(&vi);
    return !outOgg.isEmpty();
}

} // namespace

bool AudioTranscoder::isMidi(const QByteArray& data) noexcept {
    return data.size() >= 4 && std::memcmp(data.constData(), "MThd", 4) == 0;
}

bool AudioTranscoder::isOgg(const QByteArray& data) noexcept {
    return data.size() >= 4 && std::memcmp(data.constData(), "OggS", 4) == 0;
}

bool AudioTranscoder::isMp3(const QByteArray& data) noexcept {
    if (data.size() < 3) return false;
    const auto* p = reinterpret_cast<const uint8_t*>(data.constData());
    if (p[0] == 'I' && p[1] == 'D' && p[2] == '3') return true;
    return p[0] == 0xFFu && (p[1] & 0xE0u) == 0xE0u;
}

AudioTranscodeResult AudioTranscoder::transcode(const AudioTranscodeRequest& req) {
    AudioTranscodeResult res;
    if (req.sourceBytes.isEmpty()) {
        res.ok = true;
        res.fastPathBypass = true;
        res.outputExtension = req.sourceExtension.isEmpty() ? QStringLiteral(".wav") : req.sourceExtension;
        return res;
    }

    // MIDI & explicit passthrough payloads always pass through unmodified
    if (req.targetFormat == AudioTargetFormat::Passthrough || isMidi(req.sourceBytes)) {
        res.ok = true;
        res.fastPathBypass = true;
        res.outputBytes = req.sourceBytes;
        res.outputExtension = isMidi(req.sourceBytes)
                                  ? QStringLiteral(".mid")
                                  : (req.sourceExtension.isEmpty() ? QStringLiteral(".wav") : req.sourceExtension);
        return res;
    }

    const int channels = (req.channels == 2) ? 2 : 1;
    const int sampleRate = std::clamp(req.sampleRate > 0 ? req.sampleRate : 44100, 5512, 48000);
    const int bitDepth = (req.bitDepth == 8 || req.bitDepth == 0) ? 8 : 16;
    const int bitRate = std::clamp(req.bitRateKbps > 0 ? req.bitRateKbps : 192, 8, 512);
    const QString targetExt = (req.targetFormat == AudioTargetFormat::OggVorbis)
                                  ? QStringLiteral(".ogg")
                                  : QStringLiteral(".wav");

    // 1. Zero-transcode fast-path bypass if source already matches target codec & specs
    if (req.targetFormat == AudioTargetFormat::WavPcm &&
        matchesTargetPcmWav(req.sourceBytes, channels, sampleRate, bitDepth)) {
        res.ok = true;
        res.fastPathBypass = true;
        res.outputBytes = req.sourceBytes;
        res.outputExtension = targetExt;
        return res;
    }
    if (req.targetFormat == AudioTargetFormat::OggVorbis &&
        matchesTargetOggVorbis(req.sourceBytes, channels, sampleRate, bitRate)) {
        res.ok = true;
        res.fastPathBypass = true;
        res.outputBytes = req.sourceBytes;
        res.outputExtension = targetExt;
        return res;
    }

    // 2. Content + parameter 64-bit FNV-1a persistent disk cache lookup
    uint64_t cacheHash = fnv1a64(req.sourceBytes.constData(), static_cast<size_t>(req.sourceBytes.size()));
    cacheHash = mixHash(cacheHash, 1ull); // Cache version
    cacheHash = mixHash(cacheHash, static_cast<uint64_t>(req.targetFormat));
    cacheHash = mixHash(cacheHash, static_cast<uint64_t>(sampleRate));
    cacheHash = mixHash(cacheHash, static_cast<uint64_t>(channels));
    cacheHash = mixHash(cacheHash, static_cast<uint64_t>(bitDepth));
    cacheHash = mixHash(cacheHash, static_cast<uint64_t>(bitRate));

    QString cachePath;
    if (!req.cacheDir.isEmpty()) {
        const QString audioCacheDir = QDir(req.cacheDir).filePath(QStringLiteral("Audio"));
        cachePath = QDir(audioCacheDir).filePath(
            QStringLiteral("aud_%1%2").arg(cacheHash, 16, 16, QLatin1Char('0')).arg(targetExt));
        QFile cf(cachePath);
        if (cf.open(QIODevice::ReadOnly)) {
            res.outputBytes = cf.readAll();
            if (!res.outputBytes.isEmpty()) {
                res.ok = true;
                res.cacheHit = true;
                res.outputExtension = targetExt;
                return res;
            }
        }
    }

    // 3. In-process decode + resample + channel remix to interleaved float32 PCM
    int encRate = sampleRate;
    int encChannels = channels;
    std::vector<float> pcm;
    auto decodeFor = [&](int ch, int sr) -> bool {
        pcm.clear();
        if (isOgg(req.sourceBytes)) {
            return decodeOggToFloatPcm(req.sourceBytes, ch, sr, pcm);
        }
        return decodeMiniaudioToFloatPcm(req.sourceBytes, ch, sr, pcm);
    };

    if (!decodeFor(encChannels, encRate)) {
        // Fallback: keep raw payload so exotic legacy formats never hard-break a build
        res.ok = true;
        res.fastPathBypass = true;
        res.outputBytes = req.sourceBytes;
        res.outputExtension = req.sourceExtension.isEmpty() ? targetExt : req.sourceExtension;
        res.errorMessage = QStringLiteral("Unable to decode audio '%1'; passed through raw bytes.").arg(req.soundName);
        return res;
    }

    // 4. In-process encode to target format
    if (req.targetFormat == AudioTargetFormat::WavPcm) {
        res.outputBytes = encodeWavPcm(pcm, encChannels, encRate, bitDepth);
        res.ok = !res.outputBytes.isEmpty();
        res.outputExtension = targetExt;
    } else {
        // Ogg Vorbis encoding with automatic sample-rate/channel fallback (matching GMSound.cs)
        const uint32_t serial = static_cast<uint32_t>(cacheHash ^ (cacheHash >> 32)) | 1u;
        bool encoded = encodeOggVorbis(pcm, encChannels, encRate, bitRate, serial, res.outputBytes);
        while (!encoded && encRate < 44100) {
            encRate = std::min(44100, encRate * 2);
            if (!decodeFor(encChannels, encRate)) break;
            encoded = encodeOggVorbis(pcm, encChannels, encRate, bitRate, serial, res.outputBytes);
        }
        if (!encoded && encChannels == 1) {
            encChannels = 2;
            if (decodeFor(encChannels, encRate)) {
                encoded = encodeOggVorbis(pcm, encChannels, encRate, bitRate, serial, res.outputBytes);
            }
        }
        res.ok = encoded;
        res.outputExtension = targetExt;
        if (!encoded) {
            res.errorMessage = QStringLiteral("Failed to encode Ogg Vorbis for sound '%1'.").arg(req.soundName);
        }
    }

    // 5. Persist encoded bytes to disk cache atomically
    if (res.ok && !cachePath.isEmpty() && !res.outputBytes.isEmpty()) {
        QDir().mkpath(QFileInfo(cachePath).absolutePath());
        QSaveFile sf(cachePath);
        if (sf.open(QIODevice::WriteOnly)) {
            sf.write(res.outputBytes);
            sf.commit();
        }
    }

    return res;
}

} // namespace gmide::compiler
