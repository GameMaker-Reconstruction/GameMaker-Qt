#pragma once

#include "core/ProjectModel.h"

#include <QDialog>

class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QRadioButton;

namespace gmide {

class VclTitleBar;
class VclWindowBorderController;

// Dialect-adaptive 1:1 recreation of GMS 1.4 & GM 8.1 TDataFileForm ("Included File Properties").
//   - GMS 1.4: File Name, Original File, Size, Load, Copies To (All / None + platform checklist)
//   - GM 8.x:  File Name, Original File, Size, Load, Store/Free/Overwrite/Remove + Export radio group
class IncludedFileEditorDialog : public QDialog {
    Q_OBJECT
public:
    IncludedFileEditorDialog(const IncludedFileResource& file,
                             ProjectDialect dialect,
                             const QString& activeConfig,
                             QWidget* parent = nullptr);

    IncludedFileResource resultFile() const { return m_working; }

protected:
    void paintEvent(QPaintEvent* event) override;

private slots:
    void onLoadFile();
    void onAccept();

private:
    IncludedFileResource m_working;
    ProjectDialect m_dialect;
    QString m_activeConfig;

    VclTitleBar* m_titleBar = nullptr;
    VclWindowBorderController* m_borderCtrl = nullptr;

    QLineEdit* m_nameEdit = nullptr;
    QLabel* m_origLabel = nullptr;
    QLabel* m_sizeLabel = nullptr;

    // GMS 1.4 target platform checklist
    QListWidget* m_targetList = nullptr;

    // GM 8.x export controls
    QCheckBox* m_storeCheck = nullptr;
    QCheckBox* m_freeCheck = nullptr;
    QCheckBox* m_overwriteCheck = nullptr;
    QCheckBox* m_removeEndCheck = nullptr;
    QRadioButton* m_expNone = nullptr;
    QRadioButton* m_expTemp = nullptr;
    QRadioButton* m_expGame = nullptr;
    QRadioButton* m_expFolder = nullptr;
    QLineEdit* m_exportFolderEdit = nullptr;
};

// 1:1 recreation of GM 8.1 TDataForm ("Included Files" list manager dialog).
class IncludedFilesManagerDialog : public QDialog {
    Q_OBJECT
public:
    IncludedFilesManagerDialog(const QVector<IncludedFileResource>& files,
                               ProjectDialect dialect,
                               const QString& activeConfig,
                               QWidget* parent = nullptr);

    const QVector<IncludedFileResource>& resultFiles() const { return m_working; }

protected:
    void paintEvent(QPaintEvent* event) override;

private slots:
    void onAddFile();
    void onChangeFile();
    void onDeleteFile();
    void onClearFiles();

private:
    void refreshList();

    QVector<IncludedFileResource> m_working;
    ProjectDialect m_dialect;
    QString m_activeConfig;

    VclTitleBar* m_titleBar = nullptr;
    VclWindowBorderController* m_borderCtrl = nullptr;
    QListWidget* m_list = nullptr;
};

} // namespace gmide
