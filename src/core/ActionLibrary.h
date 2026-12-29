#pragma once

#include "core/ProjectDialect.h"

#include <QHash>
#include <QImage>
#include <QPixmap>
#include <QString>
#include <QVector>

namespace gmide {

struct ActionArgDef {
    QString caption;
    int type = 0; // 0=expr, 1=string, 2=both, 3=bool, 4=menu, 5=sprite, 6=sound, 7=bg, 8=path, 9=script, 10=object, 11=room, 12=font, 13=color, 14=timeline, 15=fontString
    QString defaultValue;
    QString menuOptions; // Pipe-separated items for type==4
};

struct ActionDef {
    int libraryId = 1;
    int actionId = 0;
    QString name;
    QImage iconImage;
    bool hidden = false;
    bool advanced = false;
    bool registeredOnly = false;
    QString description;
    QString listText;
    QString hintText;
    int kind = 0;          // 0=normal, 1=beginGroup, 2=endGroup, 3=else, 4=exit, 5=repeat, 6=var, 7=code, 8=placeholder, 9=separator, 10=label
    int interfaceKind = 0; // 0=normal, 1=none, 2=arrows, 5=code, 6=text
    bool isQuestion = false;
    bool showApplyTo = false;
    bool showRelative = false;
    int argCount = 0;
    QVector<ActionArgDef> args;
    int execType = 0; // 0=none, 1=function, 2=code
    QString execFunction;
    QString execCode;
};

struct ActionTab {
    QString caption;
    int libraryId = 1;
    QString author;
    int version = 100;
    double lastChanged = 0.0;
    QString info;
    QString initCode;
    bool advanced = false;
    QVector<ActionDef> actions;
};

// Loads native GameMaker binary .lib DnD action libraries (ver 500/520) for both
// GM 8.x and GMS 1.4. Used both for GM 8.2 YYD ACTION metadata reconstruction
// and for the Object / Timeline drag-and-drop action palette.
class ActionLibraryRegistry {
public:
    static ActionLibraryRegistry& instance();

    void ensureLoaded(ProjectDialect dialect);
    const QVector<ActionTab>& tabs(ProjectDialect dialect);
    const ActionDef* findAction(ProjectDialect dialect, int libId, int actionId);

    static bool loadLibFile(const QString& filePath, ActionTab& outTab, QString* outError = nullptr);

private:
    ActionLibraryRegistry() = default;

    struct DialectSet {
        bool loaded = false;
        QVector<ActionTab> tabs;
        // Key: (uint64(libId) << 32) | uint32(actionId) -> (tabIdx, actIdx)
        QHash<quint64, QPair<int, int>> index;
    };

    DialectSet& setFor(ProjectDialect dialect);
    void loadDirectory(const QString& dirPath, DialectSet& dst);

    DialectSet m_gm8;
    DialectSet m_gms;
};

} // namespace gmide
