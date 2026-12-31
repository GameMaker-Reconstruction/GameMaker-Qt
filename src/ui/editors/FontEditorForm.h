#pragma once

#include "core/AppSettings.h"
#include "core/ProjectModel.h"
#include "skin/VclWindowFrame.h"
#include "ui/editors/ResourceEditorWindow.h"

class QCheckBox;
class QComboBox;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;

namespace gmide {

// ============================================================================
// Exact 1:1 Font Character Range Dialog (TFontRange, 313x259 client)
// ============================================================================
class FontRangeDialog : public VclDialog {
    Q_OBJECT
public:
    explicit FontRangeDialog(const Project* project, QWidget* parent = nullptr);

    QVector<FontRange> resultRanges() const { return m_ranges; }

private:
    void setRangeValues(int first, int last);
    void rebuildPreviewFromRange();
    void populateTextWithUniqueChars(const QString& text);
    static QVector<FontRange> rangesFromText(const QString& text);

    const Project* m_project = nullptr;
    QVector<FontRange> m_ranges;
    bool m_syncing = false;
    bool m_useNumericRange = false;
    int m_numericFirst = 0;
    int m_numericLast = 0;

    QLineEdit* m_firstEdit = nullptr;
    QLineEdit* m_lastEdit = nullptr;
    QPlainTextEdit* m_rangeText = nullptr;
};

// ============================================================================
// Exact 1:1 Font Properties Editor (TFontForm: 828x339 GMS / 653x304 GM8)
// ============================================================================
class FontEditorForm : public ResourceEditorWindow {
    Q_OBJECT
public:
    FontEditorForm(const QString& resourceKey,
                   const FontResource& font,
                   const Project* project,
                   const AppSettings& settings,
                   QWidget* parent = nullptr);

    void applyLiveEditsTo(Project& snapshot) const override;
    void onProjectResourceRenamed(ResourceCategory cat, const QString& oldName, const QString& newName) override;
    bool onProjectResourceDeleted(ResourceCategory cat, const QString& name) override;

signals:
    void fontCommitted(const QString& oldName, const FontResource& updated);

protected:
    bool validateAndCommit() override;

private:
    void buildGmsLayout();
    void buildGm8Layout();
    void refreshFontPreview();
    void refreshRangeList();
    void onAddRange();
    void onRemoveRange();
    void onClearRanges();

    QString m_originalName;
    FontResource m_working;
    const Project* m_project = nullptr;
    AppSettings m_settings;
    bool m_isGms = true;
    bool m_syncing = false;

    QLineEdit* m_nameEdit = nullptr;
    QComboBox* m_fontCombo = nullptr;
    QLineEdit* m_sizeEdit = nullptr;
    QComboBox* m_aaCombo = nullptr;
    QCheckBox* m_hqCheck = nullptr;
    QCheckBox* m_boldCheck = nullptr;
    QCheckBox* m_italicCheck = nullptr;

    // GMS controls
    QCheckBox* m_includeTtfCheck = nullptr;
    QComboBox* m_texGroupCombo = nullptr;
    QListWidget* m_rangeList = nullptr;

    // GM8 controls
    QLineEdit* m_gm8FirstEdit = nullptr;
    QLineEdit* m_gm8LastEdit = nullptr;
    QComboBox* m_gm8CharsetCombo = nullptr;

    QPlainTextEdit* m_userTextBox = nullptr;
    QPlainTextEdit* m_examplePanel = nullptr;
};

} // namespace gmide
