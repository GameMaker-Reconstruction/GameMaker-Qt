#pragma once

#include "core/Gm8ExtensionManager.h"
#include "core/ProjectModel.h"
#include "skin/VclWindowFrame.h"
#include "ui/editors/ResourceEditorWindow.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QTableWidget;
class QTreeWidget;

namespace gmide {

// ============================================================================
// Exact 1:1 TExtensionConstantProperties (626x127 client)
// ============================================================================
class ExtensionConstantDialog : public VclDialog {
    Q_OBJECT
public:
    explicit ExtensionConstantDialog(const ExtensionConstant& initial, QWidget* parent = nullptr);
    ExtensionConstant resultConstant() const { return m_const; }

private:
    ExtensionConstant m_const;
};

// ============================================================================
// Exact 1:1 TExtensionFunctionProperties (643x309 client)
// ============================================================================
class ExtensionFunctionDialog : public VclDialog {
    Q_OBJECT
public:
    explicit ExtensionFunctionDialog(const ExtensionFunction& initial, QWidget* parent = nullptr);
    ExtensionFunction resultFunction() const { return m_func; }

private:
    ExtensionFunction m_func;
};

// ============================================================================
// Exact 1:1 TExtensionFileProperties (790x389 client)
// ============================================================================
class ExtensionFileDialog : public VclDialog {
    Q_OBJECT
public:
    ExtensionFileDialog(const ExtensionFile& initial,
                        const QString& activeConfigName,
                        QWidget* parent = nullptr);
    ExtensionFile resultFile() const { return m_file; }

private:
    ExtensionFile m_file;
    QString m_activeConfig;
};

// ============================================================================
// Exact 1:1 TExtensionPackageProperties (666x442 client) - GMS Extension Editor
// ============================================================================
class ExtensionEditorForm : public ResourceEditorWindow {
    Q_OBJECT
public:
    ExtensionEditorForm(const QString& resourceKey,
                        const ExtensionResource& initialExt,
                        const Project* project,
                        QWidget* parent = nullptr);

    void applyLiveEditsTo(Project& snapshot) const override;
    void onProjectResourceRenamed(ResourceCategory cat, const QString& oldName, const QString& newName) override;
    bool onProjectResourceDeleted(ResourceCategory cat, const QString& name) override;

signals:
    void extensionCommitted(const QString& oldName, const ExtensionResource& updated);

protected:
    bool validateAndCommit() override;

private:
    void buildGeneralTab(QWidget* page);
    void buildFilesTab(QWidget* page);
    void buildIosTab(QWidget* page);
    void buildAndroidTab(QWidget* page);
    void buildExportTab(QWidget* page);

    void rebuildFilesTree();
    void rebuildExportTrees();

    const Project* m_project = nullptr;
    QString m_originalName;
    QString m_activeConfig;
    ExtensionResource m_ext;

    // General tab
    QLineEdit* m_nameEdit = nullptr;
    QLineEdit* m_verMajor = nullptr;
    QLineEdit* m_verMinor = nullptr;
    QLineEdit* m_verRev = nullptr;
    QLineEdit* m_pkgIdEdit = nullptr;
    QListWidget* m_targetsList = nullptr;

    // Files / Functions / Macros tab
    QTreeWidget* m_filesTree = nullptr;

    // iOS tab
    QLineEdit* m_macCompilerFlags = nullptr;
    QLineEdit* m_macLinkerFlags = nullptr;
    QLineEdit* m_iosClassName = nullptr;
    QPlainTextEdit* m_iosPlistInject = nullptr;
    QListWidget* m_iosSysFrameworks = nullptr;
    QListWidget* m_ios3rdFrameworks = nullptr;

    // Android tab
    QLineEdit* m_androidClassName = nullptr;
    QListWidget* m_androidPermissions = nullptr;
    QPlainTextEdit* m_androidManifestInject = nullptr;
    QPlainTextEdit* m_androidAppInject = nullptr;
    QPlainTextEdit* m_androidActivityInject = nullptr;
    QPlainTextEdit* m_gradleInject = nullptr;

    // Export resources tab
    QTreeWidget* m_projResTree = nullptr;
    QListWidget* m_extResList = nullptr;
};

// ============================================================================
// Exact 1:1 TExtInstallForm (281x281 client) - Install / Import GM 8.x Extensions
// ============================================================================
class Gm8ExtensionInstallDialog : public VclDialog {
    Q_OBJECT
public:
    explicit Gm8ExtensionInstallDialog(QWidget* parent = nullptr);
    bool didModifyRepository() const { return m_modified; }

private:
    void refreshInstalledList(const QString& selectName = {});
    void onInstallPackages();
    void onImportDirectory();
    void onUninstallSelected();
    void onShowHelp();

    QListWidget* m_extList = nullptr;
    bool m_modified = false;
};

// ============================================================================
// Exact 1:1 TExtensionForm (402x473 client) - GM 8.0/8.1/8.2 Extension Packages
// ============================================================================
class Gm8ExtensionPackagesDialog : public VclDialog {
    Q_OBJECT
public:
    explicit Gm8ExtensionPackagesDialog(const QStringList& activePackages,
                                        const QString& projectFilePath = {},
                                        QWidget* parent = nullptr);
    QStringList resultActivePackages() const { return m_active; }

private:
    void reloadRepository();
    void refreshLists(const QString& selectName = {});
    void showPackageInfo(const QString& pkgName);
    void onAddSelected();
    void onRemoveSelected();
    void onShowHelp();

    QString m_projectFilePath;
    QStringList m_active;
    QStringList m_available;
    QHash<QString, Gm8ExtensionPackage> m_catalog; // lower(name) -> parsed .ged metadata
    QString m_selectedPkgName;

    QListWidget* m_usedList = nullptr;
    QListWidget* m_availList = nullptr;
    QLabel* m_authorLbl = nullptr;
    QLabel* m_versionLbl = nullptr;
    QLabel* m_dateLbl = nullptr;
    QLabel* m_licenseLbl = nullptr;
    QLabel* m_descLbl = nullptr;
};

} // namespace gmide
