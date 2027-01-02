#include "ui/editors/SoundEditorForm.h"
#include "compiler/assets/AudioTranscoder.h"
#include "compiler/assets/MiniaudioConfig.h"
#include "skin/VclWindowFrame.h"
#include "skin/SkinManager.h"
#include "ui/dialogs/KeyBindingsRuntime.h"

#include <vorbis/vorbisfile.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QRadioButton>
#include <QSlider>
#include <QUrl>

#include <algorithm>
#include <atomic>
#include <cstring>

namespace gmide {

struct SoundEditorForm::AudioPlaybackSession {
    struct OggStream {
        const uint8_t* data = nullptr;
        size_t size = 0;
        size_t pos = 0;
    };

    QByteArray rawData;
    bool isOgg = false;
    bool decoderReady = false;
    bool deviceReady = false;
    int oggChannels = 2;
    OggStream oggStream{};
    OggVorbis_File vorbisFile{};
    ma_decoder decoder{};
    ma_device device{};
    std::atomic<float> volume{1.0f};
    std::atomic<float> pan{0.0f}; // -1.0 (left) .. 0.0 (center) .. +1.0 (right)

    ~AudioPlaybackSession() { stop(); }

    static size_t oggRead(void* ptr, size_t size, size_t nmemb, void* ds) {
        auto* s = static_cast<OggStream*>(ds);
        if (!s || size == 0 || nmemb == 0) return 0;
        const size_t avail = (s->pos < s->size) ? (s->size - s->pos) : 0;
        const size_t cnt = std::min(nmemb, avail / size);
        if (cnt > 0) {
            std::memcpy(ptr, s->data + s->pos, cnt * size);
            s->pos += cnt * size;
        }
        return cnt;
    }

    static int oggSeek(void* ds, ogg_int64_t offset, int whence) {
        auto* s = static_cast<OggStream*>(ds);
        if (!s) return -1;
        int64_t target = 0;
        if (whence == SEEK_SET) target = offset;
        else if (whence == SEEK_CUR) target = static_cast<int64_t>(s->pos) + offset;
        else if (whence == SEEK_END) target = static_cast<int64_t>(s->size) + offset;
        else return -1;
        if (target < 0 || static_cast<size_t>(target) > s->size) return -1;
        s->pos = static_cast<size_t>(target);
        return 0;
    }

    static long oggTell(void* ds) {
        auto* s = static_cast<OggStream*>(ds);
        return s ? static_cast<long>(s->pos) : -1;
    }

    static void dataCallback(ma_device* dev, void* pOutput, const void* /*pInput*/, ma_uint32 frameCount) {
        auto* self = static_cast<AudioPlaybackSession*>(dev->pUserData);
        auto* out = static_cast<float*>(pOutput);
        if (!self || !self->decoderReady) {
            std::memset(out, 0, static_cast<size_t>(frameCount) * 2 * sizeof(float));
            return;
        }

        ma_uint64 framesRead = 0;
        if (self->isOgg) {
            ma_uint32 produced = 0;
            while (produced < frameCount) {
                float** pcm = nullptr;
                int section = 0;
                const long n = ov_read_float(&self->vorbisFile, &pcm,
                                             static_cast<int>(frameCount - produced), &section);
                if (n <= 0 || !pcm) break;
                const int ch = self->oggChannels;
                for (long i = 0; i < n; ++i) {
                    const float l = pcm[0][i];
                    const float r = (ch >= 2 && pcm[1]) ? pcm[1][i] : l;
                    out[(produced + static_cast<ma_uint32>(i)) * 2 + 0] = l;
                    out[(produced + static_cast<ma_uint32>(i)) * 2 + 1] = r;
                }
                produced += static_cast<ma_uint32>(n);
            }
            framesRead = produced;
        } else {
            ma_decoder_read_pcm_frames(&self->decoder, out, frameCount, &framesRead);
        }

        if (framesRead < frameCount) {
            std::memset(out + framesRead * 2, 0,
                        static_cast<size_t>(frameCount - framesRead) * 2 * sizeof(float));
        }

        const float vol = std::clamp(self->volume.load(std::memory_order_relaxed), 0.0f, 1.0f);
        const float p = std::clamp(self->pan.load(std::memory_order_relaxed), -1.0f, 1.0f);
        const float gainL = vol * std::min(1.0f, 1.0f - p);
        const float gainR = vol * std::min(1.0f, 1.0f + p);
        for (ma_uint64 i = 0; i < framesRead; ++i) {
            out[i * 2 + 0] *= gainL;
            out[i * 2 + 1] *= gainR;
        }
    }

    bool start(const QByteArray& bytes, float initVolume, float initPan) {
        stop();
        if (bytes.isEmpty() || compiler::AudioTranscoder::isMidi(bytes)) {
            return false;
        }
        rawData = bytes;
        volume.store(std::clamp(initVolume, 0.0f, 1.0f), std::memory_order_relaxed);
        pan.store(std::clamp(initPan, -1.0f, 1.0f), std::memory_order_relaxed);

        ma_uint32 sampleRate = 44100;
        if (compiler::AudioTranscoder::isOgg(rawData)) {
            isOgg = true;
            oggStream = {reinterpret_cast<const uint8_t*>(rawData.constData()),
                         static_cast<size_t>(rawData.size()), 0};
            ov_callbacks cbs{oggRead, oggSeek, nullptr, oggTell};
            if (ov_open_callbacks(&oggStream, &vorbisFile, nullptr, 0, cbs) != 0) {
                rawData.clear();
                return false;
            }
            const vorbis_info* vi = ov_info(&vorbisFile, -1);
            if (!vi || vi->rate <= 0 || vi->channels <= 0) {
                ov_clear(&vorbisFile);
                rawData.clear();
                return false;
            }
            oggChannels = vi->channels;
            sampleRate = static_cast<ma_uint32>(vi->rate);
            decoderReady = true;
        } else {
            isOgg = false;
            const ma_decoder_config decCfg = ma_decoder_config_init(ma_format_f32, 2, 0);
            if (ma_decoder_init_memory(rawData.constData(), static_cast<size_t>(rawData.size()),
                                       &decCfg, &decoder) != MA_SUCCESS) {
                rawData.clear();
                return false;
            }
            sampleRate = (decoder.outputSampleRate > 0) ? decoder.outputSampleRate : 44100;
            decoderReady = true;
        }

        ma_device_config devCfg = ma_device_config_init(ma_device_type_playback);
        devCfg.playback.format = ma_format_f32;
        devCfg.playback.channels = 2;
        devCfg.sampleRate = sampleRate;
        devCfg.dataCallback = dataCallback;
        devCfg.pUserData = this;

        if (ma_device_init(nullptr, &devCfg, &device) != MA_SUCCESS) {
            stop();
            return false;
        }
        deviceReady = true;
        if (ma_device_start(&device) != MA_SUCCESS) {
            stop();
            return false;
        }
        return true;
    }

    void stop() {
        if (deviceReady) {
            ma_device_uninit(&device);
            deviceReady = false;
        }
        if (decoderReady) {
            if (isOgg) {
                ov_clear(&vorbisFile);
            } else {
                ma_decoder_uninit(&decoder);
            }
            decoderReady = false;
        }
        rawData.clear();
    }
};

SoundEditorForm::SoundEditorForm(const QString& resourceKey,
                                 const SoundResource& sound,
                                 const Project* project,
                                 const AppSettings& settings,
                                 QWidget* parent)
    : ResourceEditorWindow(resourceKey, parent),
      m_originalName(sound.name),
      m_working(sound),
      m_project(project),
      m_settings(settings),
      m_isGms(!project || project->dialect == ProjectDialect::GMS14),
      m_playback(std::make_unique<AudioPlaybackSession>()) {
    setWindowTitle(tr("Sound Properties: %1").arg(sound.name));

    if (m_isGms) {
        buildGmsLayout();
    } else {
        buildGm8Layout();
    }

    refreshUiFromWorking();
    KeyBindingsRuntime::instance().autoBindFormAnchors(QStringLiteral("SoundForm"), this);
}

SoundEditorForm::~SoundEditorForm() {
    onStopSound();
}

void SoundEditorForm::buildGmsLayout() {
    // Exact GMS 1.4 TSoundForm.json (485x336 client)
    setFixedSize(485, 336);
    auto& skin = SkinManager::instance();
    const bool dark = skin.isDarkSkin();
    const QString flatEdit = dark
        ? QStringLiteral("QLineEdit { background-color: #212121; color: #FFFFFF; border: 1px solid #303030; padding: 0px 3px; }")
        : QStringLiteral("QLineEdit { padding: 0px 2px; }");

    auto* nameLbl = new QLabel(tr("&Name:"), this);
    nameLbl->setGeometry(7, 10, 36, 15);
    m_nameEdit = new QLineEdit(m_working.name, this);
    m_nameEdit->setGeometry(47, 8, 302, 19);
    m_nameEdit->setStyleSheet(flatEdit);
    nameLbl->setBuddy(m_nameEdit);

    auto* loadBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TSoundForm_SoundForm_TBitBtn_FileBtn_Glyph_Data.png")),
        QString(), this);
    loadBtn->setGeometry(355, 6, 27, 24);
    loadBtn->setToolTip(tr("Load the sound from a file"));

    auto* playBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TSoundForm_SoundForm_TBitBtn_PlayBtn_Glyph_Data.png")),
        QString(), this);
    playBtn->setGeometry(391, 6, 24, 24);
    playBtn->setToolTip(tr("Play the source sample"));

    auto* stopBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TSoundForm_SoundForm_TBitBtn_StopBtn_Glyph_Data.png")),
        QString(), this);
    stopBtn->setGeometry(420, 6, 24, 24);
    stopBtn->setToolTip(tr("Stop the sound"));

    m_fileLabel = new QLabel(this);
    m_fileLabel->setGeometry(7, 45, 468, 18);

    // Attributes RadioGroup (exact 7, 69, 468, 92)
    auto* attrGrp = new QGroupBox(tr(" Attributes "), this);
    attrGrp->setGeometry(7, 69, 468, 92);
    const char* attrTexts[4] = {
        "Uncompressed - Not Streamed (In Memory, low CPU)",
        "Compressed - Not Streamed (In Memory, higher CPU)",
        "Compressed (Uncompress on load) - Not Streamed (Higher Memory, low CPU)",
        "Compressed - Streamed (On Disk, higher CPU)"
    };
    for (int i = 0; i < 4; ++i) {
        m_attrRad[i] = new QRadioButton(tr(attrTexts[i]), attrGrp);
        m_attrRad[i]->setGeometry(10, 17 + i * 18, 448, 17);
        connect(m_attrRad[i], &QRadioButton::toggled, this, [this, i](bool on) {
            if (!on || m_syncing) return;
            m_working.compressed = (i != 0);
            m_working.uncompressOnLoad = (i == 2);
            m_working.streamed = (i == 3);
            setDirty(true);
        });
    }

    // Quality & Volume sliders (exact y=170)
    auto* qLbl = new QLabel(tr("Quality:"), this);
    qLbl->setGeometry(8, 171, 44, 17);
    m_qualSlider = new QSlider(Qt::Horizontal, this);
    m_qualSlider->setRange(1, 10);
    m_qualSlider->setValue(10);
    m_qualSlider->setGeometry(54, 170, 182, 22);

    auto* vLbl = new QLabel(tr("Volume:"), this);
    vLbl->setGeometry(248, 171, 48, 17);
    m_volSlider = new QSlider(Qt::Horizontal, this);
    m_volSlider->setRange(0, 100);
    m_volSlider->setValue(qRound(m_working.volume * 100.0));
    m_volSlider->setGeometry(297, 170, 176, 22);

    // Target Options GroupBox (exact 7, 201, 266, 84)
    auto* tgtGrp = new QGroupBox(tr(" Target Options "), this);
    tgtGrp->setGeometry(7, 201, 266, 84);

    m_channelCombo = new QComboBox(tgtGrp);
    m_channelCombo->addItems({tr("Mono"), tr("Stereo"), tr("3D")});
    m_channelCombo->setGeometry(10, 24, 62, 21);

    auto* srLbl = new QLabel(tr("Sample Rate"), tgtGrp);
    srLbl->setGeometry(82, 27, 74, 14);
    m_sampleRateCombo = new QComboBox(tgtGrp);
    m_sampleRateCombo->addItems({QStringLiteral("5512"), QStringLiteral("11025"), QStringLiteral("22050"),
                                 QStringLiteral("32000"), QStringLiteral("44100"), QStringLiteral("48000")});
    m_sampleRateCombo->setGeometry(162, 24, 92, 21);

    m_bitDepthCombo = new QComboBox(tgtGrp);
    m_bitDepthCombo->addItems({tr("8 bit"), tr("16 bit")});
    m_bitDepthCombo->setGeometry(10, 51, 62, 21);

    auto* brLbl = new QLabel(tr("Bit Rate (kbps)"), tgtGrp);
    brLbl->setGeometry(82, 54, 78, 14);
    m_bitRateCombo = new QComboBox(tgtGrp);
    m_bitRateCombo->addItems({QStringLiteral("8"), QStringLiteral("16"), QStringLiteral("24"), QStringLiteral("32"),
                              QStringLiteral("40"), QStringLiteral("48"), QStringLiteral("56"), QStringLiteral("64"),
                              QStringLiteral("80"), QStringLiteral("96"), QStringLiteral("112"), QStringLiteral("128"),
                              QStringLiteral("144"), QStringLiteral("160"), QStringLiteral("192"), QStringLiteral("224"),
                              QStringLiteral("256"), QStringLiteral("320"), QStringLiteral("512")});
    m_bitRateCombo->setGeometry(162, 51, 92, 21);

    // Edit Sound & OK buttons (exact 318, 219 & 318, 253)
    auto* editBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TSoundForm_SoundForm_TPanel_AdvancedPanel_TBitBtn_EditSoundBtn_Glyph_Data.png")),
        tr("&Edit Sound"), this);
    editBtn->setGeometry(318, 219, 100, 25);

    auto* okBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TSoundForm_SoundForm_TBitBtn_OKBtn_Glyph_Data.png")),
        tr("&OK"), this);
    okBtn->setGeometry(318, 255, 100, 25);

    // Audio Group row (exact y=294)
    auto* agLbl = new QLabel(tr("Audio Group:"), this);
    agLbl->setGeometry(8, 298, 68, 15);
    m_audioGroupCombo = new QComboBox(this);
    m_audioGroupCombo->addItems({QStringLiteral("audiogroup_default")});
    m_audioGroupCombo->setGeometry(78, 295, 195, 21);

    // Wire signals
    connect(m_nameEdit, &QLineEdit::textEdited, this, [this]() { setDirty(true); });
    connect(loadBtn, &QPushButton::clicked, this, &SoundEditorForm::onLoadSound);
    connect(playBtn, &QPushButton::clicked, this, &SoundEditorForm::onPlaySound);
    connect(stopBtn, &QPushButton::clicked, this, &SoundEditorForm::onStopSound);
    connect(editBtn, &QPushButton::clicked, this, &SoundEditorForm::onEditExternal);
    connect(okBtn, &QPushButton::clicked, this, &ResourceEditorWindow::acceptAndClose);

    connect(m_volSlider, &QSlider::valueChanged, this, [this](int v) {
        if (m_syncing) return;
        m_working.volume = v / 100.0;
        if (m_playback) m_playback->volume.store(float(qBound(0.0, m_working.volume, 1.0)), std::memory_order_relaxed);
        setDirty(true);
    });
    connect(m_channelCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (!m_syncing) { m_working.channelTypes = {qMax(0, idx)}; setDirty(true); }
    });
    connect(m_sampleRateCombo, &QComboBox::currentTextChanged, this, [this](const QString& t) {
        if (!m_syncing) { m_working.sampleRates = {qMax(5512, t.toInt())}; setDirty(true); }
    });
    connect(m_bitDepthCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (!m_syncing) { m_working.bitDepths = {(idx == 0) ? 8 : 16}; setDirty(true); }
    });
    connect(m_bitRateCombo, &QComboBox::currentTextChanged, this, [this](const QString& t) {
        if (!m_syncing) { m_working.bitRates = {qMax(8, t.toInt())}; setDirty(true); }
    });
    connect(m_audioGroupCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (!m_syncing) { m_working.audioGroup = qMax(0, idx); setDirty(true); }
    });
}

void SoundEditorForm::buildGm8Layout() {
    // Exact GM 8.1 TSoundForm.json (191x439 client)
    setFixedSize(191, 439);
    auto& skin = SkinManager::instance();
    const bool dark = skin.isDarkSkin();
    const QString flatEdit = dark
        ? QStringLiteral("QLineEdit { background-color: #212121; color: #FFFFFF; border: 1px solid #303030; padding: 0px 3px; }")
        : QStringLiteral("QLineEdit { padding: 0px 2px; }");

    auto* nameLbl = new QLabel(tr("&Name:"), this);
    nameLbl->setGeometry(8, 10, 36, 15);
    m_nameEdit = new QLineEdit(m_working.name, this);
    m_nameEdit->setGeometry(48, 8, 129, 19);
    m_nameEdit->setStyleSheet(flatEdit);
    nameLbl->setBuddy(m_nameEdit);

    auto* loadBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TSoundForm_SoundForm_TBitBtn_FileBtn_Glyph_Data.png")),
        tr("&Load Sound"), this);
    loadBtn->setGeometry(16, 40, 105, 25);

    auto* playBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TSoundForm_SoundForm_TBitBtn_PlayBtn_Glyph_Data.png")),
        QString(), this);
    playBtn->setGeometry(128, 40, 24, 24);
    auto* stopBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TSoundForm_SoundForm_TBitBtn_StopBtn_Glyph_Data.png")),
        QString(), this);
    stopBtn->setGeometry(152, 40, 24, 24);

    auto* saveBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TSoundForm_SoundForm_TBitBtn_SaveBtn_Glyph_Data.png")),
        tr("Sa&ve Sound"), this);
    saveBtn->setGeometry(40, 72, 113, 25);

    m_fileLabel = new QLabel(this);
    m_fileLabel->setGeometry(16, 102, 162, 14);

    // Kind GroupBox (16, 120, 161, 89)
    auto* kindGrp = new QGroupBox(tr(" Kind "), this);
    kindGrp->setGeometry(16, 120, 161, 89);
    const char* kinds[4] = {"Normal sound", "Background music", "3D sound", "Use multimedia player"};
    for (int i = 0; i < 4; ++i) {
        m_kindRad[i] = new QRadioButton(tr(kinds[i]), kindGrp);
        m_kindRad[i]->setGeometry(8, 16 + i * 17, 146, 17);
        connect(m_kindRad[i], &QRadioButton::toggled, this, [this, i](bool on) {
            if (on && !m_syncing) { m_working.kind = i; setDirty(true); }
        });
    }

    // Effects GroupBox (16, 216, 161, 73)
    auto* fxGrp = new QGroupBox(tr(" Effects "), this);
    fxGrp->setGeometry(16, 216, 161, 73);
    m_fxChorus  = new QCheckBox(tr("Chorus"),  fxGrp); m_fxChorus->setGeometry(8, 16, 65, 17);
    m_fxEcho    = new QCheckBox(tr("Echo"),    fxGrp); m_fxEcho->setGeometry(82, 16, 65, 17);
    m_fxFlanger = new QCheckBox(tr("Flanger"), fxGrp); m_fxFlanger->setGeometry(8, 33, 65, 17);
    m_fxReverb  = new QCheckBox(tr("Reverb"),  fxGrp); m_fxReverb->setGeometry(82, 33, 65, 17);
    m_fxGargle  = new QCheckBox(tr("Gargle"),  fxGrp); m_fxGargle->setGeometry(8, 50, 65, 17);

    auto wireFx = [this](QCheckBox* cb, int bit) {
        connect(cb, &QCheckBox::toggled, this, [this, bit](bool on) {
            if (m_syncing) return;
            if (on) m_working.effects |= bit;
            else m_working.effects &= ~bit;
            setDirty(true);
        });
    };
    wireFx(m_fxChorus, 1);
    wireFx(m_fxEcho, 2);
    wireFx(m_fxFlanger, 4);
    wireFx(m_fxGargle, 8);
    wireFx(m_fxReverb, 16);

    auto* vLbl = new QLabel(tr("Volume:"), this); vLbl->setGeometry(16, 298, 40, 17);
    m_volSlider = new QSlider(Qt::Horizontal, this);
    m_volSlider->setRange(30, 100);
    m_volSlider->setGeometry(56, 296, 121, 22);

    auto* pLbl = new QLabel(tr("Pan:"), this); pLbl->setGeometry(16, 322, 40, 17);
    m_panSlider = new QSlider(Qt::Horizontal, this);
    m_panSlider->setRange(-50, 50);
    m_panSlider->setGeometry(56, 320, 121, 22);

    m_preloadCheck = new QCheckBox(tr("&Preload"), this);
    m_preloadCheck->setGeometry(24, 348, 129, 17);

    auto* editBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TSoundForm_SoundForm_TPanel_AdvancedPanel_TBitBtn_EditSoundBtn_Glyph_Data.png")),
        tr("&Edit Sound"), this);
    editBtn->setGeometry(40, 372, 113, 25);

    auto* okBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TSoundForm_SoundForm_TBitBtn_OKBtn_Glyph_Data.png")),
        tr("&OK"), this);
    okBtn->setGeometry(56, 406, 81, 25);

    connect(m_nameEdit, &QLineEdit::textEdited, this, [this]() { setDirty(true); });
    connect(loadBtn, &QPushButton::clicked, this, &SoundEditorForm::onLoadSound);
    connect(saveBtn, &QPushButton::clicked, this, &SoundEditorForm::onSaveSound);
    connect(playBtn, &QPushButton::clicked, this, &SoundEditorForm::onPlaySound);
    connect(stopBtn, &QPushButton::clicked, this, &SoundEditorForm::onStopSound);
    connect(editBtn, &QPushButton::clicked, this, &SoundEditorForm::onEditExternal);
    connect(okBtn, &QPushButton::clicked, this, &ResourceEditorWindow::acceptAndClose);

    connect(m_volSlider, &QSlider::valueChanged, this, [this](int v) {
        if (m_syncing) return;
        m_working.volume = (v - 30) / 70.0;
        if (m_playback) m_playback->volume.store(float(qBound(0.0, m_working.volume, 1.0)), std::memory_order_relaxed);
        setDirty(true);
    });
    connect(m_panSlider, &QSlider::valueChanged, this, [this](int v) {
        if (m_syncing) return;
        m_working.pan = v / 50.0;
        if (m_playback) m_playback->pan.store(float(qBound(-1.0, m_working.pan, 1.0)), std::memory_order_relaxed);
        setDirty(true);
    });
    connect(m_preloadCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_syncing) { m_working.preload = on; setDirty(true); }
    });
}

void SoundEditorForm::refreshUiFromWorking() {
    m_syncing = true;
    QString normOrig = m_working.origName;
    normOrig.replace(QLatin1Char('\\'), QLatin1Char('/'));
    const QString fn = normOrig.isEmpty()
                           ? (m_working.data.isEmpty() ? tr("<no sound>") : (m_working.name + m_working.extension))
                           : QFileInfo(normOrig).fileName();
    const QString sz = (!m_isGms || m_working.data.isEmpty())
                           ? QString()
                           : QStringLiteral(" (%1 KB)").arg(m_working.data.size() / 1024.0, 0, 'f', 1);
    m_fileLabel->setText(tr("Filename: %1%2").arg(fn, sz));

    if (m_isGms) {
        int modeIdx = 0;
        if (m_working.streamed) modeIdx = 3;
        else if (m_working.uncompressOnLoad) modeIdx = 2;
        else if (m_working.compressed) modeIdx = 1;
        m_attrRad[modeIdx]->setChecked(true);
        m_volSlider->setValue(qBound(0, qRound(m_working.volume * 100.0), 100));

        const int ch = m_working.channelTypes.isEmpty() ? 0 : m_working.channelTypes.first();
        m_channelCombo->setCurrentIndex(qBound(0, ch, 2));

        const int sr = m_working.sampleRates.isEmpty() ? 44100 : m_working.sampleRates.first();
        const int srIdx = m_sampleRateCombo->findText(QString::number(sr));
        if (srIdx >= 0) m_sampleRateCombo->setCurrentIndex(srIdx);

        const int bd = m_working.bitDepths.isEmpty() ? 16 : m_working.bitDepths.first();
        m_bitDepthCombo->setCurrentIndex(bd <= 8 ? 0 : 1);

        const int br = m_working.bitRates.isEmpty() ? 192 : m_working.bitRates.first();
        const int brIdx = m_bitRateCombo->findText(QString::number(br));
        if (brIdx >= 0) m_bitRateCombo->setCurrentIndex(brIdx);

        m_audioGroupCombo->setCurrentIndex(qBound(0, m_working.audioGroup, m_audioGroupCombo->count() - 1));
    } else {
        m_kindRad[qBound(0, m_working.kind, 3)]->setChecked(true);
        m_fxChorus->setChecked((m_working.effects & 1) != 0);
        m_fxEcho->setChecked((m_working.effects & 2) != 0);
        m_fxFlanger->setChecked((m_working.effects & 4) != 0);
        m_fxGargle->setChecked((m_working.effects & 8) != 0);
        m_fxReverb->setChecked((m_working.effects & 16) != 0);
        m_volSlider->setValue(qBound(30, 30 + qRound(m_working.volume * 70.0), 100));
        m_panSlider->setValue(qBound(-50, qRound(m_working.pan * 50.0), 50));
        m_preloadCheck->setChecked(m_working.preload);
    }
    m_syncing = false;
}

void SoundEditorForm::onLoadSound() {
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Load Sound"), QString(),
        tr("Audio Files (*.wav *.mp3 *.ogg *.mid *.midi *.wma *.flac);;All Files (*.*)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        VclMessageBox::warning(this, tr("Load Sound"), tr("Failed to read audio file."));
        return;
    }
    onStopSound();
    m_working.data = f.readAll();
    m_working.origName = QFileInfo(path).fileName();
    m_working.extension = QStringLiteral(".") + QFileInfo(path).suffix().toLower();
    setDirty(true);
    refreshUiFromWorking();
}

void SoundEditorForm::onSaveSound() {
    if (m_working.data.isEmpty()) return;
    const QString ext = m_working.extension.isEmpty() ? QStringLiteral(".wav") : m_working.extension;
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Save Sound"), m_working.name + ext, tr("Audio (*%1);;All Files (*.*)").arg(ext));
    if (path.isEmpty()) return;
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(m_working.data);
    }
}

void SoundEditorForm::onPlaySound() {
    if (m_working.data.isEmpty() || !m_playback) return;
    m_playback->start(m_working.data,
                      float(qBound(0.0, m_working.volume, 1.0)),
                      m_isGms ? 0.0f : float(qBound(-1.0, m_working.pan, 1.0)));
}

void SoundEditorForm::onStopSound() {
    if (m_playback) {
        m_playback->stop();
    }
}

void SoundEditorForm::onEditExternal() {
    if (m_working.data.isEmpty()) {
        VclMessageBox::information(this, tr("Edit Sound"), tr("Load a sound file first before opening an external editor."));
        return;
    }
    const QString ext = m_working.extension.isEmpty() ? QStringLiteral(".wav") : m_working.extension;
    const QString tempPath = QDir::tempPath() + QStringLiteral("/gmide_edit_%1%2").arg(m_working.name, ext);
    QFile f(tempPath);
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(m_working.data);
    f.close();

    const bool isCompressed = (ext.compare(QStringLiteral(".mp3"), Qt::CaseInsensitive) == 0 ||
                               ext.compare(QStringLiteral(".ogg"), Qt::CaseInsensitive) == 0);
    const QString editorPath = isCompressed && !m_settings.externalMp3OggEditor.isEmpty()
                                   ? m_settings.externalMp3OggEditor
                                   : m_settings.externalWavEditor;
    if (!editorPath.isEmpty() && QFileInfo::exists(editorPath)) {
        QProcess::startDetached(editorPath, {tempPath});
    } else {
        QDesktopServices::openUrl(QUrl::fromLocalFile(tempPath));
    }
}

bool SoundEditorForm::validateAndCommit() {
    onStopSound();
    const QString newName = m_nameEdit->text().trimmed();
    if (newName.isEmpty()) {
        VclMessageBox::warning(this, tr("Sound Properties"), tr("Sound name cannot be empty."));
        return false;
    }
    if (newName != m_originalName && m_project && m_project->resourceNameExists(newName)) {
        VclMessageBox::warning(this, tr("Sound Properties"),
                             tr("A resource named '%1' already exists.").arg(newName));
        return false;
    }
    m_working.name = newName;
    const QString prevName = m_originalName;
    emit soundCommitted(prevName, m_working);
    m_originalName = newName;
    return true;
}

void SoundEditorForm::applyLiveEditsTo(Project& snapshot) const {
    QString targetName = m_originalName;
    const QString cand = m_nameEdit->text().trimmed();
    if (!cand.isEmpty() && cand != m_originalName && !snapshot.resourceNameExists(cand)) {
        if (snapshot.renameResource(ResourceCategory::Sounds, m_originalName, cand)) {
            targetName = cand;
        }
    }
    if (auto* dst = snapshot.sounds.findByName(targetName)) {
        SoundResource live = m_working;
        live.name = targetName;
        *dst = std::move(live);
    }
}

void SoundEditorForm::onProjectResourceRenamed(ResourceCategory cat,
                                               const QString& oldName,
                                               const QString& newName) {
    if (cat == ResourceCategory::Sounds && oldName == m_originalName) {
        const bool matchesOrig = (m_nameEdit->text().trimmed() == m_originalName);
        m_originalName = newName;
        m_working.name = newName;
        if (matchesOrig) {
            const bool wasDirty = isDirty();
            m_nameEdit->blockSignals(true);
            m_nameEdit->setText(newName);
            m_nameEdit->blockSignals(false);
            setDirty(wasDirty);
        }
        setWindowTitle(tr("Sound Properties: %1").arg(newName));
        setResourceKey(QStringLiteral("res:%1:%2").arg(static_cast<int>(ResourceCategory::Sounds)).arg(newName));
    }
}

bool SoundEditorForm::onProjectResourceDeleted(ResourceCategory cat, const QString& name) {
    return (cat == ResourceCategory::Sounds && name == m_originalName);
}

} // namespace gmide
