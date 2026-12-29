#pragma once

#include <QByteArray>
#include <QString>
#include <cstdint>

namespace gmide::compiler {

enum class AudioTargetFormat : uint8_t {
    Passthrough = 0, // Keep original bytes (e.g. MIDI)
    WavPcm,          // Standard RIFF PCM WAV (pcm_u8 or pcm_s16le)
    OggVorbis,       // Standard Ogg Vorbis (.ogg via libvorbisenc)
};

struct AudioTranscodeRequest {
    QString soundName;
    QString sourceExtension; // e.g. ".wav", ".mp3", ".ogg", ".flac", ".mid"
    QByteArray sourceBytes;
    AudioTargetFormat targetFormat = AudioTargetFormat::WavPcm;
    int sampleRate = 44100;
    int channels = 1;        // 1 = mono, 2 = stereo
    int bitDepth = 16;       // 8 or 16 (for WavPcm)
    int bitRateKbps = 192;   // For OggVorbis VBR quality mapping
    QString cacheDir;        // Optional persistent disk cache directory
};

struct AudioTranscodeResult {
    bool ok = false;
    bool fastPathBypass = false;
    bool cacheHit = false;
    QByteArray outputBytes;
    QString outputExtension; // ".wav", ".ogg", ".mp3", ".mid", etc.
    QString errorMessage;
};

// Thread-safe, zero-subprocess in-memory audio transcoding pipeline:
//   - Decodes WAV / MP3 / FLAC via miniaudio and Ogg Vorbis via libvorbisfile
//   - High-quality in-memory resampling & mono/stereo mixing via miniaudio
//   - Encodes PCM WAV (8/16-bit) and Ogg Vorbis (libvorbisenc VBR) in RAM
//   - Zero-transcode fast-path bypass when source already matches target specs
//   - 64-bit FNV-1a content + parameter persistent disk cache
class AudioTranscoder {
public:
    static AudioTranscodeResult transcode(const AudioTranscodeRequest& req);

    static bool isMidi(const QByteArray& data) noexcept;
    static bool isOgg(const QByteArray& data) noexcept;
    static bool isMp3(const QByteArray& data) noexcept;
};

} // namespace gmide::compiler
