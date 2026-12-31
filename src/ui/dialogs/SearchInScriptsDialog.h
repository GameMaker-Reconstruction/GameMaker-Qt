#pragma once

#include "core/ProjectModel.h"
#include "skin/VclWindowFrame.h"
#include "ui/editors/ResourceEditorWindow.h"

#include <QString>
#include <QVector>
#include <functional>

class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QTableWidget;
class QToolBar;

namespace gmide {

struct ScriptSearchOptions {
    QString query;
    bool caseSensitive = false;
    bool ignoreComments = false;
    bool wholeWordOnly = false;

    // Search In:
    bool searchShaders = true;
    bool searchScripts = true;
    bool searchObjects = true;
    bool searchRooms = true;
    bool searchInstances = true;
    bool searchTimelines = true;
    bool searchMacros = true;

    // Filter By:
    bool filterVariables = true;
    bool filterConstants = true;
    bool filterFunctions = true;
    bool filterScriptNames = true;
    bool filterSoundNames = true;
    bool filterSpriteNames = true;
    bool filterShaderNames = true;
    bool filterTimelineNames = true;
    bool filterRoomNames = true;
    bool filterObjectNames = true;
    bool filterPathNames = true;
    bool filterFontNames = true;
    bool filterExtensionNames = true;

    bool allFiltersEnabled() const {
        return filterVariables && filterConstants && filterFunctions &&
               filterScriptNames && filterSoundNames && filterSpriteNames &&
               filterShaderNames && filterTimelineNames && filterRoomNames &&
               filterObjectNames && filterPathNames && filterFontNames &&
               filterExtensionNames;
    }
};

struct ScriptSearchMatch {
    enum class TargetKind {
        Script,
        Shader,
        ObjectAction,
        RoomCreation,
        InstanceCreation,
        TimelineAction,
        Macro
    };

    TargetKind targetKind = TargetKind::Script;
    QString foundToken;
    QString description;
    QString contextLine;

    QString resourceName;
    QString subScriptName;
    bool isFragmentShader = false;

    int eventType = 0;
    int eventNumb = 0;
    QString eventObjName;
    QString triggerName;
    int momentStep = 0;
    int actionIndex = 0;

    quint32 instanceId = 0;
    QString instanceName;

    int line1Based = 1;
    int column1Based = 1;
};

// Executes GMS 1.4 "Search in Scripts" across all selected resource scopes and token filters.
QVector<ScriptSearchMatch> runScriptSearch(const Project& project, const ScriptSearchOptions& opts);

// Exact 1:1 recreation of GMS 1.4 TSupportSearch ("Search in Scripts", 322x349 client).
class SearchInScriptsDialog : public VclDialog {
    Q_OBJECT
public:
    explicit SearchInScriptsDialog(const ScriptSearchOptions& initialOptions,
                                   QWidget* parent = nullptr);

    ScriptSearchOptions resultOptions() const { return m_options; }

private:
    void syncEverythingCheck(QListWidget* list, QCheckBox* everythingChk);
    void applyEverythingCheck(QListWidget* list, bool checked);
    void collectOptions();

    ScriptSearchOptions m_options;
    bool m_syncing = false;

    QLineEdit* m_searchEdit = nullptr;
    QCheckBox* m_caseCheck = nullptr;
    QCheckBox* m_ignoreCommentsCheck = nullptr;
    QCheckBox* m_wholeWordCheck = nullptr;
    QListWidget* m_searchInList = nullptr;
    QCheckBox* m_searchEverythingCheck = nullptr;
    QListWidget* m_filterByList = nullptr;
    QCheckBox* m_filterEverythingCheck = nullptr;
};

// Exact 1:1 recreation of GMS 1.4 TScriptInfoForm ("Searching Scripts for \"...\"").
// Hosted as a non-modal ResourceEditorWindow inside WorkspaceWindowManager.
class SearchResultsWindow : public ResourceEditorWindow {
    Q_OBJECT
public:
    using RefreshProvider = std::function<QVector<ScriptSearchMatch>(const ScriptSearchOptions&)>;

    SearchResultsWindow(const QString& resourceKey,
                        const ScriptSearchOptions& options,
                        const QVector<ScriptSearchMatch>& initialMatches,
                        RefreshProvider refreshProvider,
                        QWidget* parent = nullptr);

    void setResults(const ScriptSearchOptions& options, const QVector<ScriptSearchMatch>& matches);

signals:
    void matchActivated(const ScriptSearchMatch& match);

private slots:
    void onSaveResults();
    void onPrintResults();
    void onRefreshResults();

private:
    void applyGridStyle();
    void populateTable();
    void activateRow(int row);

    ScriptSearchOptions m_options;
    QVector<ScriptSearchMatch> m_matches;
    RefreshProvider m_refreshProvider;

    QToolBar* m_toolBar = nullptr;
    QTableWidget* m_table = nullptr;
    QLabel* m_statusLabel = nullptr;
    QLabel* m_countLabel = nullptr;
};

} // namespace gmide
