#pragma once

#include "core/AppSettings.h"
#include "core/ProjectModel.h"
#include "ui/editors/ResourceEditorWindow.h"

#include <memory>

class QAudioOutput;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QMediaPlayer;
class QRadioButton;
class QSlider;
class QTemporaryFile;

namespace gmide {

// ============================================================================
// Exact 1:1 Sound Properties Editor (TSoundForm: 485x336 GMS / 191x439 GM8)
// Uses Qt6::Multimedia (QMediaPlayer + QAudioOutput) for native audio playback.
// ============================================================================
class SoundEditorForm : public ResourceEditorWindow {
    Q_OBJECT
public:
    SoundEditorForm(const QString& resourceKey,
                    const SoundResource& sound,
                    const Project* project,
                    const AppSettings& settings,
                    QWidget* parent = nullptr);
    ~SoundEditorForm() override;

    void applyLiveEditsTo(Project& snapshot) const override;
    void onProjectResourceRenamed(ResourceCategory cat, const QString& oldName, const QString& newName) override;
    bool onProjectResourceDeleted(ResourceCategory cat, const QString& name) override;

signals:
    void soundCommitted(const QString& oldName, const SoundResource& updated);

protected:
    bool validateAndCommit() override;

private:
    void buildGmsLayout();
    void buildGm8Layout();
    void refreshUiFromWorking();
    void onLoadSound();
    void onSaveSound();
    void onPlaySound();
    void onStopSound();
    void onEditExternal();

    QString m_originalName;
    SoundResource m_working;
    const Project* m_project = nullptr;
    AppSettings m_settings;
    bool m_isGms = true;
    bool m_syncing = false;

    QLineEdit* m_nameEdit = nullptr;
    QLabel* m_fileLabel = nullptr;
    QSlider* m_volSlider = nullptr;

    // GMS controls
    QRadioButton* m_attrRad[4] = {};
    QSlider* m_qualSlider = nullptr;
    QComboBox* m_channelCombo = nullptr;
    QComboBox* m_sampleRateCombo = nullptr;
    QComboBox* m_bitDepthCombo = nullptr;
    QComboBox* m_bitRateCombo = nullptr;
    QComboBox* m_audioGroupCombo = nullptr;

    // GM8 controls
    QRadioButton* m_kindRad[4] = {};
    QCheckBox* m_fxChorus = nullptr;
    QCheckBox* m_fxEcho = nullptr;
    QCheckBox* m_fxFlanger = nullptr;
    QCheckBox* m_fxReverb = nullptr;
    QCheckBox* m_fxGargle = nullptr;
    QSlider* m_panSlider = nullptr;
    QCheckBox* m_preloadCheck = nullptr;

    // Playback engine
    QMediaPlayer* m_player = nullptr;
    QAudioOutput* m_audioOut = nullptr;
    std::unique_ptr<QTemporaryFile> m_tempAudioFile;
};

} // namespace gmide
