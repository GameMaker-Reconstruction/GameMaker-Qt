#include "ui/dialogs/SearchInScriptsDialog.h"
#include "core/Gm8ExtensionManager.h"
#include "skin/SkinManager.h"
#include "ui/code/GmlDictionary.h"
#include "ui/editors/DnDActionWidgets.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QFile>
#include <QFileDialog>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QSet>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QToolBar>
#include <QVBoxLayout>

namespace gmide {

namespace {

inline bool isIdentChar(QChar c) noexcept {
    return c.isLetterOrNumber() || c == QLatin1Char('_');
}

struct SearchSymbolClassifier {
    QSet<QString> scripts;
    QSet<QString> sounds;
    QSet<QString> sprites;
    QSet<QString> shaders;
    QSet<QString> timelines;
    QSet<QString> rooms;
    QSet<QString> objects;
    QSet<QString> paths;
    QSet<QString> fonts;
    QSet<QString> extensions;
    QSet<QString> extFunctions;
    QSet<QString> projectConstants;
    ProjectDialect dialect = ProjectDialect::GMS14;

    void build(const Project& project) {
        dialect = project.dialect;
        GmlDictionary::instance().ensureLoaded();

        for (const QString& n : project.sounds.activeNames()) sounds.insert(n);
        for (const QString& n : project.sprites.activeNames()) sprites.insert(n);
        for (const QString& n : project.shaders.activeNames()) shaders.insert(n);
        for (const QString& n : project.timelines.activeNames()) timelines.insert(n);
        for (const QString& n : project.rooms.activeNames()) rooms.insert(n);
        for (const QString& n : project.objects.activeNames()) objects.insert(n);
        for (const QString& n : project.paths.activeNames()) paths.insert(n);
        for (const QString& n : project.fonts.activeNames()) fonts.insert(n);

        for (int i = 0; i < project.scripts.slotCount(); ++i) {
            if (const auto* sc = project.scripts.atSlot(i)) {
                scripts.insert(sc->name);
                if (project.dialect == ProjectDialect::GMS14 && sc->code.contains(QStringLiteral("#define"))) {
                    for (const auto& sec : splitScriptDefineTabs(sc->name, sc->code)) {
                        if (!sec.name.isEmpty()) scripts.insert(sec.name);
                    }
                }
            }
        }
        for (const auto& m : project.macros) {
            if (!m.name.isEmpty()) projectConstants.insert(m.name);
        }
        for (const auto& cfg : project.gmsConfigs) {
            for (const auto& m : cfg.configMacros) {
                if (!m.name.isEmpty()) projectConstants.insert(m.name);
            }
        }
        for (int i = 0; i < project.triggers.slotCount(); ++i) {
            if (const auto* tr = project.triggers.atSlot(i); tr && !tr->constantName.isEmpty()) {
                projectConstants.insert(tr->constantName);
            }
        }
        for (const auto& ext : project.gmsExtensions) {
            if (!ext.name.isEmpty()) extensions.insert(ext.name);
            for (const auto& ef : ext.files) {
                for (const auto& fn : ef.functions) {
                    if (!fn.name.isEmpty()) extFunctions.insert(fn.name);
                }
                for (const auto& c : ef.constants) {
                    if (!c.name.isEmpty()) projectConstants.insert(c.name);
                }
            }
        }
        if (!project.gm8ExtensionPackages.isEmpty()) {
            for (const QString& pkg : project.gm8ExtensionPackages) extensions.insert(pkg);
            const Gm8ExtensionSymbols syms =
                Gm8ExtensionManager::collectActiveSymbols(project.gm8ExtensionPackages, project.filePath);
            for (const auto& fn : syms.functions) extFunctions.insert(fn.name);
            for (const QString& c : syms.constants) projectConstants.insert(c);
        }
    }

    bool matchesFilter(const QString& token,
                       bool followedByParen,
                       bool isShader,
                       const ScriptSearchOptions& opts) const {
        if (opts.allFiltersEnabled()) return true;
        if (token.isEmpty()) return false;

        if (scripts.contains(token)) return opts.filterScriptNames;
        if (sounds.contains(token)) return opts.filterSoundNames;
        if (sprites.contains(token)) return opts.filterSpriteNames;
        if (shaders.contains(token)) return opts.filterShaderNames;
        if (timelines.contains(token)) return opts.filterTimelineNames;
        if (rooms.contains(token)) return opts.filterRoomNames;
        if (objects.contains(token)) return opts.filterObjectNames;
        if (paths.contains(token)) return opts.filterPathNames;
        if (fonts.contains(token)) return opts.filterFontNames;
        if (extensions.contains(token)) return opts.filterExtensionNames;
        if (extFunctions.contains(token)) return opts.filterFunctions || opts.filterExtensionNames;

        const auto& dict = GmlDictionary::instance();
        if (isShader) {
            if (dict.shaderBuiltIns(QStringLiteral("GLSL")).contains(token) ||
                dict.shaderBuiltIns(QStringLiteral("HLSL")).contains(token) ||
                followedByParen) {
                return opts.filterFunctions;
            }
        } else {
            if (dict.functions(dialect).contains(token)) {
                return opts.filterFunctions;
            }
            if (projectConstants.contains(token) || dict.constants(dialect).contains(token)) {
                return opts.filterConstants;
            }
            if (dict.builtInVariables(dialect).contains(token)) {
                return opts.filterVariables;
            }
        }

        if (token[0].isDigit() || token[0] == QLatin1Char('$') ||
            token[0] == QLatin1Char('"') || token[0] == QLatin1Char('\'')) {
            return opts.filterConstants;
        }
        if (followedByParen) {
            return opts.filterFunctions;
        }
        if (token[0].isLetter() || token[0] == QLatin1Char('_')) {
            return opts.filterVariables;
        }
        return false;
    }
};

// Scans a multi-line text buffer and invokes `onHit(foundToken, line1Based, col1Based, trimmedLine)`
// for each match honoring Case Sensitivity, Ignore Comments, Whole Word Only, and Filter By.
void scanCodeBuffer(const QString& code,
                    bool isShader,
                    const ScriptSearchOptions& opts,
                    const SearchSymbolClassifier& classifier,
                    const std::function<void(const QString& found, int line1, int col1, const QString& ctx)>& onHit) {
    if (code.isEmpty() || opts.query.isEmpty()) return;

    const Qt::CaseSensitivity cs = opts.caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;
    const QString& query = opts.query;
    const int qLen = query.size();
    const bool queryIsIdentLike = !query.isEmpty() && isIdentChar(query.front()) && isIdentChar(query.back());
    const bool allowSingleQuotes = !isShader;
    const bool backslashEscapes = isShader;

    QString norm = code;
    norm.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    norm.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    const QStringList lines = norm.split(QLatin1Char('\n'));
    bool inBlockComment = false;

    for (int lineIdx = 0; lineIdx < lines.size(); ++lineIdx) {
        const QString& line = lines[lineIdx];
        const int lineLen = line.size();

        // Build per-character comment mask when Ignore Comments is checked (or advance block comment state)
        std::vector<uint8_t> isComment;
        if (opts.ignoreComments) {
            isComment.assign(static_cast<size_t>(lineLen), 0);
            bool inDoubleStr = false;
            bool inSingleStr = false;
            bool inLineComment = false;
            for (int i = 0; i < lineLen; ++i) {
                const QChar c = line[i];
                const QChar next = (i + 1 < lineLen) ? line[i + 1] : QChar();
                if (inLineComment) {
                    isComment[static_cast<size_t>(i)] = 1;
                } else if (inBlockComment) {
                    isComment[static_cast<size_t>(i)] = 1;
                    if (c == QLatin1Char('*') && next == QLatin1Char('/')) {
                        if (i + 1 < lineLen) isComment[static_cast<size_t>(++i)] = 1;
                        inBlockComment = false;
                    }
                } else if (inDoubleStr) {
                    if (backslashEscapes && c == QLatin1Char('\\') && i + 1 < lineLen) ++i;
                    else if (c == QLatin1Char('"')) inDoubleStr = false;
                } else if (inSingleStr) {
                    if (backslashEscapes && c == QLatin1Char('\\') && i + 1 < lineLen) ++i;
                    else if (c == QLatin1Char('\'')) inSingleStr = false;
                } else {
                    if (c == QLatin1Char('/') && next == QLatin1Char('/')) {
                        inLineComment = true;
                        isComment[static_cast<size_t>(i)] = 1;
                    } else if (c == QLatin1Char('/') && next == QLatin1Char('*')) {
                        inBlockComment = true;
                        isComment[static_cast<size_t>(i)] = 1;
                        if (i + 1 < lineLen) isComment[static_cast<size_t>(++i)] = 1;
                    } else if (c == QLatin1Char('"')) {
                        inDoubleStr = true;
                    } else if (allowSingleQuotes && c == QLatin1Char('\'')) {
                        inSingleStr = true;
                    }
                }
            }
        }

        if (lineLen < qLen) continue;
        // Fast skip if the line doesn't contain query at all
        qsizetype pos = line.indexOf(query, 0, cs);
        if (pos < 0) continue;

        const QString trimmedCtx = line.trimmed();
        while (pos >= 0) {
            const int matchStart = static_cast<int>(pos);
            const int matchEnd = matchStart + qLen;

            if (opts.ignoreComments && isComment[static_cast<size_t>(matchStart)]) {
                pos = line.indexOf(query, matchEnd, cs);
                continue;
            }

            // Expand enclosing identifier token (exact GMS 1.4 "Found" column behavior)
            int tokStart = matchStart;
            int tokEnd = matchEnd;
            if (queryIsIdentLike) {
                while (tokStart > 0 && isIdentChar(line[tokStart - 1])) --tokStart;
                while (tokEnd < lineLen && isIdentChar(line[tokEnd])) ++tokEnd;
            }

            if (opts.wholeWordOnly) {
                const bool leftOk = (matchStart == 0) || !isIdentChar(line[matchStart - 1]);
                const bool rightOk = (matchEnd >= lineLen) || !isIdentChar(line[matchEnd]);
                if (!leftOk || !rightOk) {
                    pos = line.indexOf(query, matchStart + 1, cs);
                    continue;
                }
            }

            const QString foundToken = line.mid(tokStart, tokEnd - tokStart);
            int look = tokEnd;
            while (look < lineLen && line[look].isSpace()) ++look;
            const bool followedByParen = (look < lineLen && line[look] == QLatin1Char('('));

            if (classifier.matchesFilter(foundToken, followedByParen, isShader, opts)) {
                onHit(foundToken, lineIdx + 1, tokStart + 1, trimmedCtx);
            }

            // Advance past this token so a short query doesn't emit duplicate rows for the same identifier
            pos = line.indexOf(query, qMax(matchEnd, tokEnd), cs);
        }
    }
}

void scanActionCode(const ActionData& act,
                    const ScriptSearchOptions& opts,
                    const SearchSymbolClassifier& classifier,
                    const std::function<void(const QString& found, int line1, int col1, const QString& ctx)>& onHit) {
    if (act.libId == 1 && act.id == 603) {
        if (!act.arguments.isEmpty()) {
            scanCodeBuffer(act.arguments.first().value, false, opts, classifier, onHit);
        }
        return;
    }
    if (!act.codeString.isEmpty()) {
        scanCodeBuffer(act.codeString, false, opts, classifier, onHit);
    }
    for (const auto& arg : act.arguments) {
        if (!arg.value.isEmpty() && arg.value != QStringLiteral("<undefined>")) {
            scanCodeBuffer(arg.value, false, opts, classifier, onHit);
        }
    }
}

void configureChecklistStyle(QListWidget* list) {
    const bool dark = SkinManager::instance().isDarkSkin();
    if (dark) {
        list->setStyleSheet(QStringLiteral(
            "QListWidget { background-color: #191919; color: #FFFFFF; border: 1px solid #686868; outline: 0; }"
            "QListWidget::item { padding: 0px 2px; height: 15px; }"
            "QListWidget::item:selected { background-color: #2E5B24; color: #FFFFFF; }"));
    } else {
        list->setStyleSheet(QStringLiteral(
            "QListWidget { background-color: #FFFFFF; color: #000000; border: 1px solid #828790; outline: 0; }"
            "QListWidget::item { padding: 0px 2px; height: 15px; }"));
    }
}

} // namespace

// ============================================================================
// Search Engine
// ============================================================================
QVector<ScriptSearchMatch> runScriptSearch(const Project& project, const ScriptSearchOptions& opts) {
    QVector<ScriptSearchMatch> out;
    if (opts.query.isEmpty()) return out;

    SearchSymbolClassifier classifier;
    classifier.build(project);

    // 1. Shaders
    if (opts.searchShaders) {
        for (int i = 0; i < project.shaders.slotCount(); ++i) {
            const auto* sh = project.shaders.atSlot(i);
            if (!sh) continue;
            scanCodeBuffer(sh->vertexCode, true, opts, classifier,
                           [&](const QString& found, int line1, int col1, const QString& ctx) {
                               ScriptSearchMatch m;
                               m.targetKind = ScriptSearchMatch::TargetKind::Shader;
                               m.foundToken = found;
                               m.description = QStringLiteral("Found \"%1\" in shader \"%2 : Vertex Shader\" at line %3, position %4")
                                                   .arg(found, sh->name).arg(line1).arg(col1);
                               m.contextLine = ctx;
                               m.resourceName = sh->name;
                               m.isFragmentShader = false;
                               m.line1Based = line1;
                               m.column1Based = col1;
                               out.append(std::move(m));
                           });
            scanCodeBuffer(sh->fragmentCode, true, opts, classifier,
                           [&](const QString& found, int line1, int col1, const QString& ctx) {
                               ScriptSearchMatch m;
                               m.targetKind = ScriptSearchMatch::TargetKind::Shader;
                               m.foundToken = found;
                               m.description = QStringLiteral("Found \"%1\" in shader \"%2 : Fragment Shader\" at line %3, position %4")
                                                   .arg(found, sh->name).arg(line1).arg(col1);
                               m.contextLine = ctx;
                               m.resourceName = sh->name;
                               m.isFragmentShader = true;
                               m.line1Based = line1;
                               m.column1Based = col1;
                               out.append(std::move(m));
                           });
        }
    }

    // 2. Scripts (with GMS 1.4 `#define` sub-script splitting for exact per-tab line numbers)
    if (opts.searchScripts) {
        for (int i = 0; i < project.scripts.slotCount(); ++i) {
            const auto* sc = project.scripts.atSlot(i);
            if (!sc) continue;
            QVector<ScriptTabSection> tabs;
            if (project.dialect == ProjectDialect::GMS14 && sc->code.contains(QStringLiteral("#define"))) {
                tabs = splitScriptDefineTabs(sc->name, sc->code);
            } else {
                tabs.append({sc->name, sc->code});
            }
            for (const auto& tab : tabs) {
                const QString tabDisplay = tab.name.isEmpty() ? sc->name : tab.name;
                scanCodeBuffer(tab.code, false, opts, classifier,
                               [&](const QString& found, int line1, int col1, const QString& ctx) {
                                   ScriptSearchMatch m;
                                   m.targetKind = ScriptSearchMatch::TargetKind::Script;
                                   m.foundToken = found;
                                   m.description = QStringLiteral("Found \"%1\" in script \"%2\" at line %3, position %4")
                                                       .arg(found, tabDisplay).arg(line1).arg(col1);
                                   m.contextLine = ctx;
                                   m.resourceName = sc->name;
                                   m.subScriptName = tabDisplay;
                                   m.line1Based = line1;
                                   m.column1Based = col1;
                                   out.append(std::move(m));
                               });
            }
        }
    }

    // 3. Objects (all events & actions)
    if (opts.searchObjects) {
        for (int i = 0; i < project.objects.slotCount(); ++i) {
            const auto* obj = project.objects.atSlot(i);
            if (!obj) continue;
            for (const auto& ev : obj->events) {
                const QString evLabel = eventDisplayName(ev);
                for (int ai = 0; ai < ev.actions.size(); ++ai) {
                    scanActionCode(ev.actions[ai], opts, classifier,
                                   [&](const QString& found, int line1, int col1, const QString& ctx) {
                                       ScriptSearchMatch m;
                                       m.targetKind = ScriptSearchMatch::TargetKind::ObjectAction;
                                       m.foundToken = found;
                                       m.description = QStringLiteral("Found \"%1\" in object \"%2\", event %3 at action %4 at line %5, position %6")
                                                           .arg(found, obj->name, evLabel)
                                                           .arg(ai + 1)
                                                           .arg(line1)
                                                           .arg(col1);
                                       m.contextLine = ctx;
                                       m.resourceName = obj->name;
                                       m.eventType = ev.eventType;
                                       m.eventNumb = ev.eventNumb;
                                       m.eventObjName = ev.eventObjName;
                                       m.triggerName = ev.triggerName;
                                       m.actionIndex = ai;
                                       m.line1Based = line1;
                                       m.column1Based = col1;
                                       out.append(std::move(m));
                                   });
                }
            }
        }
    }

    // 4. Rooms (Room Creation Code)
    if (opts.searchRooms) {
        for (int i = 0; i < project.rooms.slotCount(); ++i) {
            const auto* rm = project.rooms.atSlot(i);
            if (!rm || rm->creationCode.isEmpty()) continue;
            scanCodeBuffer(rm->creationCode, false, opts, classifier,
                           [&](const QString& found, int line1, int col1, const QString& ctx) {
                               ScriptSearchMatch m;
                               m.targetKind = ScriptSearchMatch::TargetKind::RoomCreation;
                               m.foundToken = found;
                               m.description = QStringLiteral("Found \"%1\" in room \"%2\" at line %3, position %4")
                                                   .arg(found, rm->name).arg(line1).arg(col1);
                               m.contextLine = ctx;
                               m.resourceName = rm->name;
                               m.line1Based = line1;
                               m.column1Based = col1;
                               out.append(std::move(m));
                           });
        }
    }

    // 5. Instances (Room Instance Creation Codes)
    if (opts.searchInstances) {
        for (int i = 0; i < project.rooms.slotCount(); ++i) {
            const auto* rm = project.rooms.atSlot(i);
            if (!rm) continue;
            for (const auto& inst : rm->instances) {
                if (inst.creationCode.isEmpty()) continue;
                const QString instLabel = inst.name.isEmpty() ? QString::number(inst.id) : inst.name;
                scanCodeBuffer(inst.creationCode, false, opts, classifier,
                               [&](const QString& found, int line1, int col1, const QString& ctx) {
                                   ScriptSearchMatch m;
                                   m.targetKind = ScriptSearchMatch::TargetKind::InstanceCreation;
                                   m.foundToken = found;
                                   m.description = QStringLiteral("Found \"%1\" in room \"%2\" instance %3 at line %4, position %5")
                                                       .arg(found, rm->name, instLabel).arg(line1).arg(col1);
                                   m.contextLine = ctx;
                                   m.resourceName = rm->name;
                                   m.instanceId = inst.id;
                                   m.instanceName = instLabel;
                                   m.line1Based = line1;
                                   m.column1Based = col1;
                                   out.append(std::move(m));
                               });
            }
        }
    }

    // 6. Time Lines
    if (opts.searchTimelines) {
        for (int i = 0; i < project.timelines.slotCount(); ++i) {
            const auto* tl = project.timelines.atSlot(i);
            if (!tl) continue;
            for (const auto& mom : tl->moments) {
                for (int ai = 0; ai < mom.actions.size(); ++ai) {
                    scanActionCode(mom.actions[ai], opts, classifier,
                                   [&](const QString& found, int line1, int col1, const QString& ctx) {
                                       ScriptSearchMatch m;
                                       m.targetKind = ScriptSearchMatch::TargetKind::TimelineAction;
                                       m.foundToken = found;
                                       m.description = QStringLiteral("Found \"%1\" in timeline \"%2\" at step %3's script on line %4, position %5")
                                                           .arg(found, tl->name).arg(mom.step).arg(line1).arg(col1);
                                       m.contextLine = ctx;
                                       m.resourceName = tl->name;
                                       m.momentStep = mom.step;
                                       m.actionIndex = ai;
                                       m.line1Based = line1;
                                       m.column1Based = col1;
                                       out.append(std::move(m));
                                   });
                }
            }
        }
    }

    // 7. Macros / Constants
    if (opts.searchMacros) {
        auto scanMacroList = [&](const QVector<MacroEntry>& macros, const QString& cfgScope, const QString& cfgLabel) {
            for (const auto& mac : macros) {
                const QString ctx = QStringLiteral("%1 = %2").arg(mac.name, mac.value);
                scanCodeBuffer(mac.name, false, opts, classifier,
                               [&](const QString& found, int, int, const QString&) {
                                   ScriptSearchMatch m;
                                   m.targetKind = ScriptSearchMatch::TargetKind::Macro;
                                   m.foundToken = found;
                                   m.description = QStringLiteral("Found \"%1\" in a Macro name of configuration %2")
                                                       .arg(found, cfgLabel);
                                   m.contextLine = ctx;
                                   m.resourceName = cfgScope;
                                   out.append(std::move(m));
                               });
                scanCodeBuffer(mac.value, false, opts, classifier,
                               [&](const QString& found, int, int, const QString&) {
                                   ScriptSearchMatch m;
                                   m.targetKind = ScriptSearchMatch::TargetKind::Macro;
                                   m.foundToken = found;
                                   m.description = QStringLiteral("Found \"%1\" in a Macro value of configuration %2")
                                                       .arg(found, cfgLabel);
                                   m.contextLine = ctx;
                                   m.resourceName = cfgScope;
                                   out.append(std::move(m));
                               });
            }
        };

        scanMacroList(project.macros, QStringLiteral("__ALL__"), QStringLiteral("All Configurations"));
        for (const auto& cfg : project.gmsConfigs) {
            scanMacroList(cfg.configMacros, cfg.name, cfg.name);
        }
    }

    return out;
}

// ============================================================================
// SearchInScriptsDialog (Exact 1:1 GMS 1.4 TSupportSearch, 322x349 client)
// ============================================================================
SearchInScriptsDialog::SearchInScriptsDialog(const ScriptSearchOptions& initialOptions, QWidget* parent)
    : VclDialog(parent, VclTitleBar::AllButtons, false),
      m_options(initialOptions) {
    setWindowTitle(tr("Search in Scripts"));
    setClientFixedSize(322, 349);
    auto* body = contentWidget();

    auto* searchLbl = new QLabel(tr("Search:"), body);
    searchLbl->setGeometry(21, 29, 40, 15);

    m_searchEdit = new QLineEdit(m_options.query, body);
    m_searchEdit->setGeometry(64, 27, 241, 20);
    m_searchEdit->setToolTip(tr("Word(s) to search for"));

    m_caseCheck = new QCheckBox(tr("Case Sensitive Search"), body);
    m_caseCheck->setGeometry(64, 56, 170, 17);
    m_caseCheck->setToolTip(tr("Toggle case sensitive search"));
    m_caseCheck->setChecked(m_options.caseSensitive);

    m_ignoreCommentsCheck = new QCheckBox(tr("Ignore Comments"), body);
    m_ignoreCommentsCheck->setGeometry(64, 79, 170, 17);
    m_ignoreCommentsCheck->setToolTip(tr("Toggle ignoring comments in search"));
    m_ignoreCommentsCheck->setChecked(m_options.ignoreComments);

    m_wholeWordCheck = new QCheckBox(tr("Whole Word Only"), body);
    m_wholeWordCheck->setGeometry(64, 102, 170, 17);
    m_wholeWordCheck->setToolTip(tr("Toggle searching for whole words only"));
    m_wholeWordCheck->setChecked(m_options.wholeWordOnly);

    // --- Left GroupBox: Search In ---
    auto* grpIn = new QGroupBox(tr("Search In:"), body);
    grpIn->setGeometry(21, 125, 132, 167);

    m_searchInList = new QListWidget(grpIn);
    m_searchInList->setGeometry(3, 14, 126, 130);
    m_searchInList->setToolTip(tr("Types to search in"));
    m_searchInList->setUniformItemSizes(true);
    configureChecklistStyle(m_searchInList);

    const QPair<QString, bool> searchInItems[] = {
        {tr("Shaders"),    m_options.searchShaders},
        {tr("Scripts"),    m_options.searchScripts},
        {tr("Objects"),    m_options.searchObjects},
        {tr("Rooms"),      m_options.searchRooms},
        {tr("Instances"),  m_options.searchInstances},
        {tr("Time Lines"), m_options.searchTimelines},
        {tr("Macros"),     m_options.searchMacros},
    };
    for (const auto& entry : searchInItems) {
        auto* it = new QListWidgetItem(entry.first, m_searchInList);
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(entry.second ? Qt::Checked : Qt::Unchecked);
    }

    m_searchEverythingCheck = new QCheckBox(tr("Everything"), grpIn);
    m_searchEverythingCheck->setGeometry(6, 146, 110, 17);
    syncEverythingCheck(m_searchInList, m_searchEverythingCheck);

    // --- Right GroupBox: Filter By ---
    auto* grpFilter = new QGroupBox(tr("Filter By:"), body);
    grpFilter->setGeometry(173, 125, 132, 167);

    m_filterByList = new QListWidget(grpFilter);
    m_filterByList->setGeometry(3, 14, 126, 130);
    m_filterByList->setToolTip(tr("Types to filter by"));
    m_filterByList->setUniformItemSizes(true);
    configureChecklistStyle(m_filterByList);

    const QPair<QString, bool> filterItems[] = {
        {tr("Variables"),       m_options.filterVariables},
        {tr("Constants"),       m_options.filterConstants},
        {tr("Functions"),       m_options.filterFunctions},
        {tr("Script Names"),    m_options.filterScriptNames},
        {tr("Sound Names"),     m_options.filterSoundNames},
        {tr("Sprite Names"),    m_options.filterSpriteNames},
        {tr("Shader Names"),    m_options.filterShaderNames},
        {tr("Time Line Names"), m_options.filterTimelineNames},
        {tr("Room Names"),      m_options.filterRoomNames},
        {tr("Object Names"),    m_options.filterObjectNames},
        {tr("Path Names"),      m_options.filterPathNames},
        {tr("Font Names"),      m_options.filterFontNames},
        {tr("Extension Names"), m_options.filterExtensionNames},
    };
    for (const auto& entry : filterItems) {
        auto* it = new QListWidgetItem(entry.first, m_filterByList);
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(entry.second ? Qt::Checked : Qt::Unchecked);
    }

    m_filterEverythingCheck = new QCheckBox(tr("Everything"), grpFilter);
    m_filterEverythingCheck->setGeometry(6, 146, 110, 17);
    syncEverythingCheck(m_filterByList, m_filterEverythingCheck);

    // --- Bottom Buttons ---
    auto* okBtn = new QPushButton(tr("OK"), body);
    okBtn->setGeometry(49, 298, 75, 25);
    okBtn->setDefault(true);

    auto* cancelBtn = new QPushButton(tr("Cancel"), body);
    cancelBtn->setGeometry(201, 298, 75, 25);

    connect(m_searchInList, &QListWidget::itemChanged, this, [this](QListWidgetItem*) {
        if (!m_syncing) syncEverythingCheck(m_searchInList, m_searchEverythingCheck);
    });
    connect(m_searchEverythingCheck, &QCheckBox::clicked, this, [this](bool checked) {
        applyEverythingCheck(m_searchInList, checked);
    });
    connect(m_filterByList, &QListWidget::itemChanged, this, [this](QListWidgetItem*) {
        if (!m_syncing) syncEverythingCheck(m_filterByList, m_filterEverythingCheck);
    });
    connect(m_filterEverythingCheck, &QCheckBox::clicked, this, [this](bool checked) {
        applyEverythingCheck(m_filterByList, checked);
    });

    auto acceptIfNonEmpty = [this]() {
        if (m_searchEdit->text().isEmpty()) {
            m_searchEdit->setFocus();
            return;
        }
        collectOptions();
        accept();
    };
    connect(okBtn, &QPushButton::clicked, this, acceptIfNonEmpty);
    connect(m_searchEdit, &QLineEdit::returnPressed, this, acceptIfNonEmpty);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    m_searchEdit->setFocus();
    m_searchEdit->selectAll();
}

void SearchInScriptsDialog::syncEverythingCheck(QListWidget* list, QCheckBox* everythingChk) {
    bool allChecked = (list->count() > 0);
    for (int i = 0; i < list->count(); ++i) {
        if (list->item(i)->checkState() != Qt::Checked) {
            allChecked = false;
            break;
        }
    }
    m_syncing = true;
    everythingChk->setChecked(allChecked);
    m_syncing = false;
}

void SearchInScriptsDialog::applyEverythingCheck(QListWidget* list, bool checked) {
    m_syncing = true;
    const Qt::CheckState st = checked ? Qt::Checked : Qt::Unchecked;
    for (int i = 0; i < list->count(); ++i) {
        list->item(i)->setCheckState(st);
    }
    m_syncing = false;
}

void SearchInScriptsDialog::collectOptions() {
    auto isChk = [](QListWidget* list, int row) {
        return row >= 0 && row < list->count() && list->item(row)->checkState() == Qt::Checked;
    };
    m_options.query = m_searchEdit->text();
    m_options.caseSensitive = m_caseCheck->isChecked();
    m_options.ignoreComments = m_ignoreCommentsCheck->isChecked();
    m_options.wholeWordOnly = m_wholeWordCheck->isChecked();

    m_options.searchShaders   = isChk(m_searchInList, 0);
    m_options.searchScripts   = isChk(m_searchInList, 1);
    m_options.searchObjects   = isChk(m_searchInList, 2);
    m_options.searchRooms     = isChk(m_searchInList, 3);
    m_options.searchInstances = isChk(m_searchInList, 4);
    m_options.searchTimelines = isChk(m_searchInList, 5);
    m_options.searchMacros    = isChk(m_searchInList, 6);

    m_options.filterVariables      = isChk(m_filterByList, 0);
    m_options.filterConstants      = isChk(m_filterByList, 1);
    m_options.filterFunctions      = isChk(m_filterByList, 2);
    m_options.filterScriptNames    = isChk(m_filterByList, 3);
    m_options.filterSoundNames     = isChk(m_filterByList, 4);
    m_options.filterSpriteNames    = isChk(m_filterByList, 5);
    m_options.filterShaderNames    = isChk(m_filterByList, 6);
    m_options.filterTimelineNames  = isChk(m_filterByList, 7);
    m_options.filterRoomNames      = isChk(m_filterByList, 8);
    m_options.filterObjectNames    = isChk(m_filterByList, 9);
    m_options.filterPathNames      = isChk(m_filterByList, 10);
    m_options.filterFontNames      = isChk(m_filterByList, 11);
    m_options.filterExtensionNames = isChk(m_filterByList, 12);
}

// ============================================================================
// SearchResultsWindow (Exact 1:1 GMS 1.4 TScriptInfoForm)
// ============================================================================
namespace {

class SearchResultsForegroundDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

protected:
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QStyleOptionViewItem opt(option);
        const bool selected = (opt.state & QStyle::State_Selected);
        opt.state &= ~(QStyle::State_Selected | QStyle::State_HasFocus);
        QStyledItemDelegate::paint(painter, opt, index);
        if (selected) {
            painter->save();
            painter->setPen(QPen(QColor(0x00, 0x00, 0x00), 1, Qt::DotLine));
            painter->setBrush(Qt::NoBrush);
            painter->drawRect(opt.rect.adjusted(0, 0, -1, -1));
            painter->restore();
        }
    }
};

class ResultsTableWidget : public QTableWidget {
public:
    explicit ResultsTableWidget(QWidget* parent = nullptr) : QTableWidget(parent) {}
    std::function<void(int)> onEnterRow;

protected:
    void keyPressEvent(QKeyEvent* event) override {
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
            if (onEnterRow && currentRow() >= 0) {
                onEnterRow(currentRow());
                event->accept();
                return;
            }
        }
        QTableWidget::keyPressEvent(event);
    }
};

} // namespace

SearchResultsWindow::SearchResultsWindow(const QString& resourceKey,
                                         const ScriptSearchOptions& options,
                                         const QVector<ScriptSearchMatch>& initialMatches,
                                         RefreshProvider refreshProvider,
                                         QWidget* parent)
    : ResourceEditorWindow(resourceKey, parent),
      m_options(options),
      m_matches(initialMatches),
      m_refreshProvider(std::move(refreshProvider)) {
    setSkipClosePrompt(true);
    setWindowTitle(tr("Searching Scripts for \"%1\"").arg(m_options.query));
    resize(780, 460);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto& skin = SkinManager::instance();

    // --- Toolbar (exact TScriptInfoForm.json: OK | Save | Print | Refresh) ---
    m_toolBar = new QToolBar(this);
    m_toolBar->setMovable(false);
    m_toolBar->setIconSize(QSize(16, 16));
    m_toolBar->setFixedHeight(28);

    QAction* actOk = m_toolBar->addAction(skin.toolbarIcon(18), tr("Close"));
    actOk->setToolTip(tr("Close the form"));
    connect(actOk, &QAction::triggered, this, &QWidget::close);
    m_toolBar->addSeparator();

    QAction* actSave = m_toolBar->addAction(skin.toolbarIcon(2), tr("Save"));
    actSave->setToolTip(tr("Save the information to a file"));
    connect(actSave, &QAction::triggered, this, &SearchResultsWindow::onSaveResults);
    m_toolBar->addSeparator();

    QAction* actPrint = m_toolBar->addAction(skin.toolbarIcon(3), tr("Print"));
    actPrint->setToolTip(tr("Copy formatted results to clipboard"));
    connect(actPrint, &QAction::triggered, this, &SearchResultsWindow::onPrintResults);
    m_toolBar->addSeparator();

    QAction* actRefresh = m_toolBar->addAction(skin.toolbarIcon(84), tr("Refresh"));
    actRefresh->setToolTip(tr("Refresh the Information"));
    connect(actRefresh, &QAction::triggered, this, &SearchResultsWindow::onRefreshResults);

    root->addWidget(m_toolBar, 0);

    // --- 3-Column Results Grid (Found | Search Description | Search Context) ---
    auto* table = new ResultsTableWidget(this);
    table->onEnterRow = [this](int row) { activateRow(row); };
    m_table = table;
    m_table->setItemDelegate(new SearchResultsForegroundDelegate(m_table));
    m_table->setColumnCount(3);
    m_table->setHorizontalHeaderLabels({tr("Found"), tr("Search Description"), tr("Search Context")});
    m_table->verticalHeader()->setVisible(false);
    m_table->verticalHeader()->setDefaultSectionSize(20);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setSelectionBehavior(QAbstractItemView::SelectItems);
    m_table->setWordWrap(false);
    m_table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_table->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_table->setShowGrid(true);
    m_table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_table->horizontalHeader()->setHighlightSections(false);
    m_table->horizontalHeader()->setStretchLastSection(false);
    m_table->setColumnWidth(0, 160);
    m_table->setColumnWidth(1, 520);
    m_table->setColumnWidth(2, 340);

    root->addWidget(m_table, 1);

    // --- Bottom Status Bar ("Click on a line to open the script") ---
    auto* statusBar = new QWidget(this);
    statusBar->setFixedHeight(20);
    auto* statusLay = new QHBoxLayout(statusBar);
    statusLay->setContentsMargins(6, 1, 8, 1);
    statusLay->setSpacing(8);
    m_statusLabel = new QLabel(tr("Click on a line to open the script"), statusBar);
    m_countLabel = new QLabel(statusBar);
    m_countLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    statusLay->addWidget(m_statusLabel, 1);
    statusLay->addWidget(m_countLabel, 0);
    root->addWidget(statusBar, 0);

    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        activateRow(row);
    });
    connect(&SkinManager::instance(), &SkinManager::skinChanged, this, [this, actOk, actSave, actPrint, actRefresh]() {
        auto& s = SkinManager::instance();
        actOk->setIcon(s.toolbarIcon(18));
        actSave->setIcon(s.toolbarIcon(2));
        actPrint->setIcon(s.toolbarIcon(3));
        actRefresh->setIcon(s.toolbarIcon(84));
        applyGridStyle();
    });

    applyGridStyle();
    populateTable();
    setDirty(false);
}

void SearchResultsWindow::setResults(const ScriptSearchOptions& options,
                                     const QVector<ScriptSearchMatch>& matches) {
    m_options = options;
    m_matches = matches;
    setWindowTitle(tr("Searching Scripts for \"%1\"").arg(m_options.query));
    populateTable();
}

void SearchResultsWindow::applyGridStyle() {
    // Exact GMS 1.4 TScriptInfoForm TStringGrid visual look:
    // Silver-gray cell grid (#E4E4E4), crisp #B8B8B8 cell gridlines, light header (#EAEAEA),
    // and classic navy-blue (#0000A0) result text with dotted selection outline.
    m_table->setStyleSheet(QStringLiteral(
        "QTableWidget {"
        "  background-color: #E4E4E4;"
        "  color: #0000A0;"
        "  gridline-color: #B4B4B4;"
        "  border: 1px solid #808080;"
        "  selection-background-color: #D2D2D2;"
        "  selection-color: #0000A0;"
        "}"
        "QTableWidget::item {"
        "  padding: 0px 4px;"
        "  color: #0000A0;"
        "}"
        "QTableWidget::item:selected {"
        "  background-color: #DCDCDC;"
        "  color: #0000A0;"
        "  border: 1px dotted #000000;"
        "}"
        "QHeaderView::section {"
        "  background-color: #ECECEC;"
        "  color: #000000;"
        "  padding: 2px 4px;"
        "  border-top: 1px solid #FFFFFF;"
        "  border-left: 1px solid #FFFFFF;"
        "  border-right: 1px solid #9A9A9A;"
        "  border-bottom: 1px solid #9A9A9A;"
        "}"));
}

void SearchResultsWindow::populateTable() {
    m_table->setUpdatesEnabled(false);
    m_table->clearContents();

    if (m_matches.isEmpty()) {
        m_table->setRowCount(1);
        auto* emptyItem = new QTableWidgetItem(tr("<No matches found>"));
        emptyItem->setForeground(QColor(0x00, 0x00, 0xA0));
        m_table->setItem(0, 0, emptyItem);
        m_table->setItem(0, 1, new QTableWidgetItem());
        m_table->setItem(0, 2, new QTableWidgetItem());
        m_countLabel->setText(tr("0 matches"));
    } else {
        const int n = m_matches.size();
        m_table->setRowCount(n);
        const QColor navy(0x00, 0x00, 0xA0);
        for (int r = 0; r < n; ++r) {
            const auto& m = m_matches[r];
            auto* c0 = new QTableWidgetItem(m.foundToken);
            auto* c1 = new QTableWidgetItem(m.description);
            auto* c2 = new QTableWidgetItem(m.contextLine);
            c0->setForeground(navy);
            c1->setForeground(navy);
            c2->setForeground(navy);
            c1->setToolTip(m.description);
            c2->setToolTip(m.contextLine);
            m_table->setItem(r, 0, c0);
            m_table->setItem(r, 1, c1);
            m_table->setItem(r, 2, c2);
        }
        m_table->setCurrentCell(0, 0);
        m_countLabel->setText(n == 1 ? tr("1 match") : tr("%1 matches").arg(n));
    }

    m_table->setUpdatesEnabled(true);
}

void SearchResultsWindow::activateRow(int row) {
    if (row < 0 || row >= m_matches.size()) return;
    emit matchActivated(m_matches[row]);
}

void SearchResultsWindow::onSaveResults() {
    const QString path = QFileDialog::getSaveFileName(
        this,
        tr("Save Search Results"),
        QStringLiteral("search_results.txt"),
        tr("Text Files (*.txt);;CSV Files (*.csv);;All Files (*.*)"));
    if (path.isEmpty()) return;

    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return;

    const bool isCsv = path.endsWith(QStringLiteral(".csv"), Qt::CaseInsensitive);
    QString out;
    if (isCsv) {
        auto csvEsc = [](QString s) {
            s.replace(QLatin1Char('"'), QStringLiteral("\"\""));
            return QLatin1Char('"') + s + QLatin1Char('"');
        };
        out += QStringLiteral("Found,Search Description,Search Context\n");
        for (const auto& m : m_matches) {
            out += csvEsc(m.foundToken) + QLatin1Char(',') +
                   csvEsc(m.description) + QLatin1Char(',') +
                   csvEsc(m.contextLine) + QLatin1Char('\n');
        }
    } else {
        out += QStringLiteral("Searching Scripts for \"%1\" (%2 match(es))\n\n")
                   .arg(m_options.query)
                   .arg(m_matches.size());
        for (const auto& m : m_matches) {
            out += m.foundToken + QLatin1Char('\t') + m.description + QLatin1Char('\t') + m.contextLine + QLatin1Char('\n');
        }
    }
    f.write(out.toUtf8());
}

void SearchResultsWindow::onPrintResults() {
    QString out = QStringLiteral("Searching Scripts for \"%1\" (%2 match(es))\n")
                      .arg(m_options.query)
                      .arg(m_matches.size());
    for (const auto& m : m_matches) {
        out += m.foundToken + QLatin1Char('\t') + m.description + QLatin1Char('\t') + m.contextLine + QLatin1Char('\n');
    }
    if (auto* cb = QApplication::clipboard()) {
        cb->setText(out);
    }
    m_statusLabel->setText(tr("Copied %1 result(s) to clipboard").arg(m_matches.size()));
}

void SearchResultsWindow::onRefreshResults() {
    if (!m_refreshProvider) return;
    m_matches = m_refreshProvider(m_options);
    populateTable();
    m_statusLabel->setText(tr("Click on a line to open the script"));
}

} // namespace gmide
