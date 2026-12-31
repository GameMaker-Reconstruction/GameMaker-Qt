#include "ui/dialogs/ProjectCheckWindows.h"
#include "compiler/frontend/GmlBuiltins.h"
#include "compiler/frontend/GmlParser.h"
#include "core/Gm8ExtensionManager.h"
#include "skin/SkinManager.h"
#include "skin/VclWindowFrame.h"
#include "ui/code/GmlDictionary.h"
#include "ui/editors/DnDActionWidgets.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QFile>
#include <QFileDialog>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QSet>
#include <QStatusBar>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QToolBar>
#include <QVBoxLayout>
#include <algorithm>

namespace gmide {

namespace {

bool isValidGmlIdentifier(const QString& name) {
    if (name.isEmpty()) return false;
    const QChar c0 = name[0];
    if (!((c0 >= QLatin1Char('a') && c0 <= QLatin1Char('z')) ||
          (c0 >= QLatin1Char('A') && c0 <= QLatin1Char('Z')) ||
          c0 == QLatin1Char('_'))) {
        return false;
    }
    for (int i = 1; i < name.size(); ++i) {
        const QChar ch = name[i];
        if (!((ch >= QLatin1Char('a') && ch <= QLatin1Char('z')) ||
              (ch >= QLatin1Char('A') && ch <= QLatin1Char('Z')) ||
              (ch >= QLatin1Char('0') && ch <= QLatin1Char('9')) ||
              ch == QLatin1Char('_'))) {
            return false;
        }
    }
    return true;
}

bool isLikelyGlobalBuiltinVar(const QString& name) {
    const std::string utf8 = name.toStdString();
    const auto kind = compiler::GmlBuiltins::lookupVariable(utf8);
    if (kind == compiler::BuiltinVarKind::Global || kind == compiler::BuiltinVarKind::GlobalArray) {
        return true;
    }
    if (kind == compiler::BuiltinVarKind::Instance || kind == compiler::BuiltinVarKind::InstanceArray) {
        return false;
    }
    static const QStringList kGlobalPrefixes = {
        QStringLiteral("view_"),       QStringLiteral("background_"), QStringLiteral("room_"),
        QStringLiteral("keyboard_"),   QStringLiteral("mouse_"),      QStringLiteral("window_"),
        QStringLiteral("display_"),    QStringLiteral("os_"),         QStringLiteral("browser_"),
        QStringLiteral("game_"),       QStringLiteral("working_"),    QStringLiteral("program_"),
        QStringLiteral("temp_"),       QStringLiteral("current_"),    QStringLiteral("argument"),
        QStringLiteral("event_"),      QStringLiteral("async_"),      QStringLiteral("caption_"),
        QStringLiteral("show_"),       QStringLiteral("cursor_"),     QStringLiteral("transition_"),
        QStringLiteral("debug_"),      QStringLiteral("error_"),      QStringLiteral("gamemaker_"),
        QStringLiteral("application_")
    };
    for (const QString& pfx : kGlobalPrefixes) {
        if (name.startsWith(pfx)) return true;
    }
    static const QSet<QString> kGlobals = {
        QStringLiteral("room"), QStringLiteral("score"), QStringLiteral("lives"),
        QStringLiteral("health"), QStringLiteral("fps"), QStringLiteral("fps_real"),
        QStringLiteral("instance_count"), QStringLiteral("instance_id"),
        QStringLiteral("secure_mode"), QStringLiteral("webgl_enabled")
    };
    return kGlobals.contains(name);
}

QString resourceKindLabel(ResourceCategory cat) {
    switch (cat) {
    case ResourceCategory::Sprites:     return QStringLiteral("Sprite name");
    case ResourceCategory::Sounds:      return QStringLiteral("Sound name");
    case ResourceCategory::Backgrounds: return QStringLiteral("Background name");
    case ResourceCategory::Paths:       return QStringLiteral("Path name");
    case ResourceCategory::Scripts:     return QStringLiteral("Script name");
    case ResourceCategory::Shaders:     return QStringLiteral("Shader name");
    case ResourceCategory::Fonts:       return QStringLiteral("Font name");
    case ResourceCategory::Timelines:   return QStringLiteral("Time line name");
    case ResourceCategory::Objects:     return QStringLiteral("Object name");
    case ResourceCategory::Rooms:       return QStringLiteral("Room name");
    case ResourceCategory::Triggers:    return QStringLiteral("Trigger name");
    default:                            return QStringLiteral("Resource name");
    }
}

QString equalToResourceSuffix(ResourceCategory cat) {
    switch (cat) {
    case ResourceCategory::Sprites:     return QStringLiteral("equal to a sprite name.");
    case ResourceCategory::Sounds:      return QStringLiteral("equal to a sound name.");
    case ResourceCategory::Backgrounds: return QStringLiteral("equal to a background name.");
    case ResourceCategory::Paths:       return QStringLiteral("equal to a path name.");
    case ResourceCategory::Scripts:     return QStringLiteral("equal to a script name.");
    case ResourceCategory::Shaders:     return QStringLiteral("equal to a shader name.");
    case ResourceCategory::Fonts:       return QStringLiteral("equal to a font name.");
    case ResourceCategory::Timelines:   return QStringLiteral("equal to a time line name.");
    case ResourceCategory::Objects:     return QStringLiteral("equal to an object name.");
    case ResourceCategory::Rooms:       return QStringLiteral("equal to a room name.");
    case ResourceCategory::Triggers:    return QStringLiteral("equal to a trigger name.");
    default:                            return QStringLiteral("equal to another resource name.");
    }
}

// Single-column classic Delphi TStringGrid matching GMS 1.4 TScriptInfoForm
class InfoReportTable : public QTableWidget {
public:
    explicit InfoReportTable(QWidget* parent = nullptr) : QTableWidget(parent) {}
    std::function<void(int)> onActivateRow;

protected:
    void keyPressEvent(QKeyEvent* event) override {
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
            if (onActivateRow && currentRow() >= 0) {
                onActivateRow(currentRow());
                event->accept();
                return;
            }
        }
        QTableWidget::keyPressEvent(event);
    }
};

QString buildInfoGridStylesheet() {
    // Exact GMS 1.4 TScriptInfoForm TStringGrid ($00DDDDDD silver background, gdsClassic black header rules)
    return QStringLiteral(
        "QTableWidget {"
        "  background-color: #DDDDDD;"
        "  gridline-color: #C0C0C0;"
        "  border: 1px solid #808080;"
        "  selection-background-color: #DDDDDD;"
        "  outline: 0;"
        "}"
        "QTableWidget::item {"
        "  padding: 0px 4px;"
        "  background-color: #DDDDDD;"
        "}"
        "QHeaderView {"
        "  background-color: #DDDDDD;"
        "}"
        "QHeaderView::section {"
        "  background-color: #DDDDDD;"
        "  color: #000000;"
        "  padding: 2px 5px;"
        "  border-top: 1px solid #FFFFFF;"
        "  border-left: 1px solid #FFFFFF;"
        "  border-right: 1px solid #000000;"
        "  border-bottom: 1px solid #000000;"
        "}");
}

QString escapeRtf(const QString& text) {
    QString out;
    out.reserve(text.size() + 16);
    for (QChar ch : text) {
        if (ch == QLatin1Char('\\') || ch == QLatin1Char('{') || ch == QLatin1Char('}')) {
            out += QLatin1Char('\\');
            out += ch;
        } else if (ch.unicode() > 127) {
            out += QStringLiteral("\\u%1?").arg(static_cast<short>(ch.unicode()));
        } else {
            out += ch;
        }
    }
    return out;
}

void saveLinesToFile(QWidget* parent,
                     const QString& dialogTitle,
                     const QString& defaultName,
                     const QString& headerTitle,
                     const QStringList& lines,
                     bool isCleanGreen) {
    const QString path = QFileDialog::getSaveFileName(
        parent,
        dialogTitle,
        defaultName,
        QObject::tr("Documents (*.rtf);;Text Files (*.txt);;All Files (*.*)"));
    if (path.isEmpty()) return;

    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return;

    const bool isRtf = path.endsWith(QStringLiteral(".rtf"), Qt::CaseInsensitive);
    if (isRtf) {
        QString rtf = QStringLiteral(
            "{\\rtf1\\ansi\\deff0"
            "{\\fonttbl{\\f0 MS Sans Serif;}}"
            "{\\colortbl;\\red0\\green0\\blue0;\\red0\\green128\\blue0;\\red192\\green0\\blue0;}"
            "\\f0\\fs18\\b\\cf1 %1\\b0\\par\\par ")
                          .arg(escapeRtf(headerTitle));
        const QString colorTag = isCleanGreen ? QStringLiteral("\\cf2 ") : QStringLiteral("\\cf3 ");
        for (const QString& line : lines) {
            rtf += colorTag + escapeRtf(line) + QStringLiteral("\\par\n");
        }
        rtf += QLatin1Char('}');
        f.write(rtf.toUtf8());
    } else {
        QString txt = headerTitle + QStringLiteral("\n\n");
        for (const QString& line : lines) {
            txt += line + QLatin1Char('\n');
        }
        f.write(txt.toUtf8());
    }
}

// Preserves each row's exact ForegroundRole color (green/red) when selected on #DDDDDD,
// immune to dark-theme QSS selection-color overrides, and draws the GMS 1.4 dotted focus box.
class PreserveForegroundDelegate : public QStyledItemDelegate {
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
            painter->setPen(QPen(QColor(0x80, 0x00, 0x80), 1, Qt::DotLine));
            painter->setBrush(Qt::NoBrush);
            painter->drawRect(opt.rect.adjusted(0, 0, -1, -1));
            painter->restore();
        }
    }
};

void configureInfoTableCommon(QTableWidget* table, const QString& headerText) {
    table->setColumnCount(1);
    table->setHorizontalHeaderLabels({headerText});
    table->setItemDelegate(new PreserveForegroundDelegate(table));
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(22);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setSelectionBehavior(QAbstractItemView::SelectItems);
    table->setWordWrap(false);
    table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    table->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    table->setShowGrid(true);
    table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    table->horizontalHeader()->setHighlightSections(false);
    table->horizontalHeader()->setStretchLastSection(false);
    table->horizontalHeader()->setFixedHeight(22);
}

void fitSingleColumnWidth(QTableWidget* table, const QString& headerText, const QStringList& texts) {
    const QFontMetrics fm(table->font());
    int maxW = fm.horizontalAdvance(headerText) + 28;
    for (const QString& t : texts) {
        maxW = qMax(maxW, fm.horizontalAdvance(t) + 24);
    }
    table->setColumnWidth(0, qMax(176, maxW));
}

} // namespace

// ============================================================================
// Resource Name Checker (exact GMS 1.4 CheckResourceNames logic)
// ============================================================================
QVector<ResourceNameIssue> runResourceNameCheck(const Project& project) {
    QVector<ResourceNameIssue> issues;

    GmlDictionary::instance().ensureLoaded();
    const auto& dict = GmlDictionary::instance();
    const QSet<QString>& keywords = dict.gmlKeywords();
    const QSet<QString>& builtinFuncs = dict.functions(project.dialect);
    const QSet<QString>& builtinConsts = dict.constants(project.dialect);
    const QSet<QString>& builtinVars = dict.builtInVariables(project.dialect);

    QSet<QString> extraKeywords = keywords;
    static const QStringList kReservedIdents = {
        QStringLiteral("all"), QStringLiteral("noone"), QStringLiteral("self"),
        QStringLiteral("other"), QStringLiteral("global"), QStringLiteral("local"),
        QStringLiteral("true"), QStringLiteral("false")
    };
    for (const QString& kw : kReservedIdents) extraKeywords.insert(kw);

    QSet<QString> allFuncs = builtinFuncs;
    QSet<QString> allConsts = builtinConsts;

    for (const auto& m : project.macros) {
        if (!m.name.isEmpty()) allConsts.insert(m.name);
    }
    for (const auto& cfg : project.gmsConfigs) {
        if (cfg.name == project.activeConfigName) {
            for (const auto& m : cfg.configMacros) {
                if (!m.name.isEmpty()) allConsts.insert(m.name);
            }
            break;
        }
    }
    for (const auto& ext : project.gmsExtensions) {
        for (const auto& ef : ext.files) {
            for (const auto& fn : ef.functions) {
                if (!fn.name.isEmpty()) allFuncs.insert(fn.name);
            }
            for (const auto& c : ef.constants) {
                if (!c.name.isEmpty()) allConsts.insert(c.name);
            }
        }
    }
    if (!project.gm8ExtensionPackages.isEmpty()) {
        const Gm8ExtensionSymbols syms =
            Gm8ExtensionManager::collectActiveSymbols(project.gm8ExtensionPackages, project.filePath);
        for (const auto& fn : syms.functions) {
            if (!fn.name.isEmpty()) allFuncs.insert(fn.name);
        }
        for (const QString& c : syms.constants) {
            if (!c.isEmpty()) allConsts.insert(c);
        }
    }

    struct ResourceEntry {
        ResourceCategory category;
        QString resourceName;  // Top-level resource name to open
        QString checkName;     // Identifier checked (same as resourceName except GMS #define sub-scripts / GM8 trigger constantName)
        QString subScriptName; // Non-empty for GMS #define sub-scripts
    };

    QVector<ResourceEntry> entries;
    QHash<int, QHash<QString, int>> countsByCat;

    auto addEntry = [&](ResourceCategory cat, const QString& resName,
                        const QString& checkName, const QString& subName = QString()) {
        entries.append({cat, resName, checkName, subName});
        countsByCat[static_cast<int>(cat)][checkName] += 1;
    };

    for (const QString& n : project.sprites.activeNames())     addEntry(ResourceCategory::Sprites, n, n);
    for (const QString& n : project.sounds.activeNames())      addEntry(ResourceCategory::Sounds, n, n);
    for (const QString& n : project.backgrounds.activeNames()) addEntry(ResourceCategory::Backgrounds, n, n);
    for (const QString& n : project.paths.activeNames())       addEntry(ResourceCategory::Paths, n, n);

    for (int i = 0; i < project.scripts.slotCount(); ++i) {
        const auto* sc = project.scripts.atSlot(i);
        if (!sc) continue;
        if (project.dialect == ProjectDialect::GMS14 && sc->code.contains(QStringLiteral("#define"))) {
            const auto tabs = splitScriptDefineTabs(sc->name, sc->code);
            for (const auto& tab : tabs) {
                const QString tabName = tab.name.isEmpty() ? sc->name : tab.name;
                addEntry(ResourceCategory::Scripts, sc->name, tabName, tabName);
            }
        } else {
            addEntry(ResourceCategory::Scripts, sc->name, sc->name);
        }
    }

    if (project.dialect == ProjectDialect::GMS14) {
        for (const QString& n : project.shaders.activeNames()) addEntry(ResourceCategory::Shaders, n, n);
    }
    for (const QString& n : project.fonts.activeNames())     addEntry(ResourceCategory::Fonts, n, n);
    for (const QString& n : project.timelines.activeNames()) addEntry(ResourceCategory::Timelines, n, n);
    for (const QString& n : project.objects.activeNames())   addEntry(ResourceCategory::Objects, n, n);
    for (const QString& n : project.rooms.activeNames())     addEntry(ResourceCategory::Rooms, n, n);

    if (project.dialect != ProjectDialect::GMS14) {
        for (int i = 0; i < project.triggers.slotCount(); ++i) {
            const auto* tr = project.triggers.atSlot(i);
            if (!tr) continue;
            // In GM 8.x, trigger display names may contain spaces (e.g. "Early Step");
            // constantName is the GML identifier.
            if (!tr->constantName.isEmpty()) {
                addEntry(ResourceCategory::Triggers, tr->name, tr->constantName);
            }
        }
    }

    static const QVector<ResourceCategory> kCheckCategories = {
        ResourceCategory::Sprites, ResourceCategory::Sounds, ResourceCategory::Backgrounds,
        ResourceCategory::Paths,   ResourceCategory::Scripts, ResourceCategory::Shaders,
        ResourceCategory::Fonts,   ResourceCategory::Timelines, ResourceCategory::Objects,
        ResourceCategory::Rooms,   ResourceCategory::Triggers
    };

    auto pushIssue = [&](const ResourceEntry& e, const QString& reason) {
        ResourceNameIssue iss;
        iss.category = e.category;
        iss.resourceName = e.resourceName;
        iss.subScriptName = e.subScriptName;
        iss.message = QStringLiteral("%1 \"%2\" is %3")
                          .arg(resourceKindLabel(e.category), e.checkName, reason);
        issues.append(std::move(iss));
    };

    QHash<int, QSet<QString>> reportedDup;
    for (const auto& e : entries) {
        const QString& name = e.checkName;
        const int catKey = static_cast<int>(e.category);

        if (!isValidGmlIdentifier(name)) {
            pushIssue(e, QStringLiteral("invalid."));
            continue;
        }

        if (countsByCat[catKey].value(name) > 1) {
            if (!reportedDup[catKey].contains(name)) {
                reportedDup[catKey].insert(name);
                pushIssue(e, QStringLiteral("used twice."));
            }
        }

        for (ResourceCategory otherCat : kCheckCategories) {
            if (otherCat == e.category) continue;
            if (countsByCat[static_cast<int>(otherCat)].contains(name)) {
                pushIssue(e, equalToResourceSuffix(otherCat));
            }
        }

        if (extraKeywords.contains(name)) {
            pushIssue(e, QStringLiteral("equal to a keyword."));
        } else if (allFuncs.contains(name)) {
            pushIssue(e, QStringLiteral("equal to a function name."));
        } else if (allConsts.contains(name)) {
            pushIssue(e, QStringLiteral("equal to a constant name."));
        } else if (builtinVars.contains(name) ||
                   compiler::GmlBuiltins::isAnyBuiltinVariable(name.toStdString())) {
            pushIssue(e, isLikelyGlobalBuiltinVar(name)
                             ? QStringLiteral("equal to a global variable name.")
                             : QStringLiteral("equal to a local variable name."));
        }
    }

    return issues;
}

// ============================================================================
// Script Syntax Checker (exact GMS 1.4 CheckAllScripts logic)
// ============================================================================
QVector<ScriptErrorIssue> runCheckAllScripts(const Project& project) {
    QVector<ScriptErrorIssue> issues;

    compiler::CompileSymbolTable symbols;
    for (const auto& mc : project.macros) {
        if (!mc.name.trimmed().isEmpty()) {
            symbols.macros[mc.name.trimmed().toStdString()] = mc.value.toStdString();
        }
    }
    for (const auto& cfg : project.gmsConfigs) {
        if (cfg.name == project.activeConfigName) {
            for (const auto& mc : cfg.configMacros) {
                if (!mc.name.trimmed().isEmpty()) {
                    symbols.macros[mc.name.trimmed().toStdString()] = mc.value.toStdString();
                }
            }
            break;
        }
    }
    for (const auto& ext : project.gmsExtensions) {
        for (const auto& ef : ext.files) {
            for (const auto& c : ef.constants) {
                if (!c.name.isEmpty()) {
                    symbols.macros[c.name.toStdString()] = c.value.toStdString();
                }
            }
        }
    }
    if (!project.gm8ExtensionPackages.isEmpty()) {
        const Gm8ExtensionSymbols syms =
            Gm8ExtensionManager::collectActiveSymbols(project.gm8ExtensionPackages, project.filePath);
        for (const QString& c : syms.constants) {
            if (!c.isEmpty()) {
                symbols.macros[c.toStdString()] = "0";
            }
        }
    }

    // Register project resource names so enum member validation never shadows resource identifiers
    auto regRes = [&](const QStringList& names) {
        for (const QString& n : names) {
            if (!n.isEmpty()) symbols.resources[n.toStdString()] = 0;
        }
    };
    regRes(project.sprites.activeNames());
    regRes(project.sounds.activeNames());
    regRes(project.backgrounds.activeNames());
    regRes(project.paths.activeNames());
    regRes(project.shaders.activeNames());
    regRes(project.fonts.activeNames());
    regRes(project.timelines.activeNames());
    regRes(project.objects.activeNames());
    regRes(project.rooms.activeNames());

    // Pre-scan all project sources for globalvar & enum declarations before checking scripts
    {
        compiler::GmlGlobalPrescanner prescanner;
        auto scanCode = [&](const QString& code) {
            if (code.isEmpty()) return;
            const QByteArray u = code.toUtf8();
            prescanner.scanSource(std::string_view(u.constData(), static_cast<size_t>(u.size())), symbols);
        };
        for (int i = 0; i < project.scripts.slotCount(); ++i) {
            if (const auto* sc = project.scripts.atSlot(i)) scanCode(sc->code);
        }
        for (int i = 0; i < project.objects.slotCount(); ++i) {
            if (const auto* obj = project.objects.atSlot(i)) {
                for (const auto& ev : obj->events) {
                    for (const auto& act : ev.actions) {
                        if ((act.kind == 7 || (act.libId == 1 && act.id == 603)) && !act.arguments.isEmpty()) {
                            scanCode(act.arguments.first().value);
                        }
                    }
                }
            }
        }
        for (int i = 0; i < project.timelines.slotCount(); ++i) {
            if (const auto* tl = project.timelines.atSlot(i)) {
                for (const auto& mom : tl->moments) {
                    for (const auto& act : mom.actions) {
                        if ((act.kind == 7 || (act.libId == 1 && act.id == 603)) && !act.arguments.isEmpty()) {
                            scanCode(act.arguments.first().value);
                        }
                    }
                }
            }
        }
        for (int i = 0; i < project.rooms.slotCount(); ++i) {
            if (const auto* rm = project.rooms.atSlot(i)) {
                scanCode(rm->creationCode);
                for (const auto& inst : rm->instances) scanCode(inst.creationCode);
            }
        }
        prescanner.resolveEnums(symbols);
    }

    auto parseAndCollect = [&](const QString& unitLabel,
                               const QString& code,
                               const std::function<void(int line, int col, const QString& msg)>& emitError) {
        if (code.trimmed().isEmpty()) return;
        const QByteArray utf8 = code.toUtf8();
        compiler::GmlProgram prog;
        QVector<compiler::CompileDiagnostic> diags;
        compiler::GmlParser::parse(
            std::string_view(utf8.constData(), static_cast<size_t>(utf8.size())),
            unitLabel, symbols, prog, diags);
        int lastLine = -1;
        QString lastMsg;
        for (const auto& d : diags) {
            if (d.severity != compiler::DiagnosticSeverity::Error) continue;
            const int ln = qMax(1, d.line);
            const int col = qMax(1, d.column);
            if (ln == lastLine && d.message == lastMsg) continue;
            lastLine = ln;
            lastMsg = d.message;
            emitError(ln, col, d.message);
        }
    };

    // 1. Scripts (with GMS 1.4 #define sub-script splitting)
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
            const QString tabName = tab.name.isEmpty() ? sc->name : tab.name;
            parseAndCollect(tabName, tab.code, [&](int line, int col, const QString& msg) {
                ScriptErrorIssue iss;
                iss.target.targetKind = ScriptSearchMatch::TargetKind::Script;
                iss.target.resourceName = sc->name;
                iss.target.subScriptName = tabName;
                iss.target.line1Based = line;
                iss.target.column1Based = col;
                iss.message = QStringLiteral("In Script %1 at line %2 : %3").arg(tabName).arg(line).arg(msg);
                issues.append(std::move(iss));
            });
        }
    }

    // Helper matching GM 8.1/GMS 1.4 CheckAllScripts per-action syntax checking:
    // - ACT_CODE (kind == 7 / lib 1 id 603): parse arg[0] as full GML program
    // - Other executable DnD actions (exeType 1 or 2): validate only ARG_EXPRESSION (kind == 0)
    //   arguments as GML expressions; never parse resource names (e.g. font "88Zen") or strings.
    auto checkAction = [&](const QString& unitLabel,
                           const ActionData& act,
                           const std::function<void(int line, int col, const QString& msg)>& emitError) {
        if (act.kind == 7 || (act.libId == 1 && act.id == 603)) {
            if (!act.arguments.isEmpty()) {
                parseAndCollect(unitLabel, act.arguments.first().value, emitError);
            }
            return;
        }
        if (act.execType == 1 || act.execType == 2) {
            for (const auto& arg : act.arguments) {
                if (arg.kind != 0) continue; // Only ARG_EXPRESSION (0)
                const QString expr = arg.value.trimmed();
                if (expr.isEmpty() || expr == QStringLiteral("<undefined>")) continue;
                const QString wrapped = QStringLiteral("var __gm_expr = (%1);").arg(expr);
                parseAndCollect(unitLabel, wrapped, emitError);
            }
        }
    };

    // 2. Objects (check each action individually so action number & line jump precisely)
    for (int i = 0; i < project.objects.slotCount(); ++i) {
        const auto* obj = project.objects.atSlot(i);
        if (!obj) continue;
        for (const auto& ev : obj->events) {
            const QString evLabel = eventDisplayName(ev);
            for (int ai = 0; ai < ev.actions.size(); ++ai) {
                checkAction(obj->name, ev.actions[ai], [&](int line, int col, const QString& msg) {
                    ScriptErrorIssue iss;
                    iss.target.targetKind = ScriptSearchMatch::TargetKind::ObjectAction;
                    iss.target.resourceName = obj->name;
                    iss.target.eventType = ev.eventType;
                    iss.target.eventNumb = ev.eventNumb;
                    iss.target.eventObjName = ev.eventObjName;
                    iss.target.triggerName = ev.triggerName;
                    iss.target.actionIndex = ai;
                    iss.target.line1Based = line;
                    iss.target.column1Based = col;
                    iss.message = QStringLiteral("In Object %1, in Event %2 action number %3 at line %4 : %5")
                                      .arg(obj->name, evLabel)
                                      .arg(ai + 1)
                                      .arg(line)
                                      .arg(msg);
                    issues.append(std::move(iss));
                });
            }
        }
    }

    // 3. Timelines (per-moment, per-action)
    for (int i = 0; i < project.timelines.slotCount(); ++i) {
        const auto* tl = project.timelines.atSlot(i);
        if (!tl) continue;
        for (const auto& mom : tl->moments) {
            for (int ai = 0; ai < mom.actions.size(); ++ai) {
                checkAction(tl->name, mom.actions[ai], [&](int line, int col, const QString& msg) {
                    ScriptErrorIssue iss;
                    iss.target.targetKind = ScriptSearchMatch::TargetKind::TimelineAction;
                    iss.target.resourceName = tl->name;
                    iss.target.momentStep = mom.step;
                    iss.target.actionIndex = ai;
                    iss.target.line1Based = line;
                    iss.target.column1Based = col;
                    iss.message = QStringLiteral("In Timeline %1, in moment %2 action number %3 at line %4 : %5")
                                      .arg(tl->name)
                                      .arg(mom.step)
                                      .arg(ai + 1)
                                      .arg(line)
                                      .arg(msg);
                    issues.append(std::move(iss));
                });
            }
        }
    }

    // 4. Rooms (Room Creation Code & Instance Creation Code)
    for (int i = 0; i < project.rooms.slotCount(); ++i) {
        const auto* rm = project.rooms.atSlot(i);
        if (!rm) continue;
        parseAndCollect(rm->name, rm->creationCode, [&](int line, int col, const QString& msg) {
            ScriptErrorIssue iss;
            iss.target.targetKind = ScriptSearchMatch::TargetKind::RoomCreation;
            iss.target.resourceName = rm->name;
            iss.target.line1Based = line;
            iss.target.column1Based = col;
            iss.message = QStringLiteral("In Room %1, Room creation Code at line %2 : %3")
                              .arg(rm->name)
                              .arg(line)
                              .arg(msg);
            issues.append(std::move(iss));
        });
        for (const auto& inst : rm->instances) {
            parseAndCollect(rm->name, inst.creationCode, [&](int line, int col, const QString& msg) {
                ScriptErrorIssue iss;
                iss.target.targetKind = ScriptSearchMatch::TargetKind::InstanceCreation;
                iss.target.resourceName = rm->name;
                iss.target.instanceId = inst.id;
                iss.target.instanceName = inst.name;
                iss.target.line1Based = line;
                iss.target.column1Based = col;
                iss.message = QStringLiteral("In Room %1, in Instance Creation Code, object name: %2 at coordinate: %3,%4 at line %5 : %6")
                                  .arg(rm->name, inst.objName)
                                  .arg(inst.x)
                                  .arg(inst.y)
                                  .arg(line)
                                  .arg(msg);
                issues.append(std::move(iss));
            });
        }
    }

    // 5. GM 8.x Triggers (condition may be either a full GML script body such as `return 0`
    //    or a single boolean expression such as `x > 100`)
    if (project.dialect != ProjectDialect::GMS14) {
        for (int i = 0; i < project.triggers.slotCount(); ++i) {
            const auto* tr = project.triggers.atSlot(i);
            if (!tr || tr->condition.trimmed().isEmpty()) continue;

            const QByteArray directUtf8 = tr->condition.toUtf8();
            compiler::GmlProgram prog1;
            QVector<compiler::CompileDiagnostic> diags1;
            compiler::GmlParser::parse(
                std::string_view(directUtf8.constData(), static_cast<size_t>(directUtf8.size())),
                tr->name, symbols, prog1, diags1);
            bool directHasErr = false;
            for (const auto& d : diags1) {
                if (d.severity == compiler::DiagnosticSeverity::Error) { directHasErr = true; break; }
            }
            if (!directHasErr) continue;

            const QString wrapped = QStringLiteral("if (%1) {}").arg(tr->condition);
            const QByteArray wrappedUtf8 = wrapped.toUtf8();
            compiler::GmlProgram prog2;
            QVector<compiler::CompileDiagnostic> diags2;
            compiler::GmlParser::parse(
                std::string_view(wrappedUtf8.constData(), static_cast<size_t>(wrappedUtf8.size())),
                tr->name, symbols, prog2, diags2);
            bool wrappedHasErr = false;
            for (const auto& d : diags2) {
                if (d.severity == compiler::DiagnosticSeverity::Error) { wrappedHasErr = true; break; }
            }
            if (!wrappedHasErr) continue;

            int lastLine = -1;
            QString lastMsg;
            for (const auto& d : diags1) {
                if (d.severity != compiler::DiagnosticSeverity::Error) continue;
                const int ln = qMax(1, d.line);
                if (ln == lastLine && d.message == lastMsg) continue;
                lastLine = ln;
                lastMsg = d.message;
                ScriptErrorIssue iss;
                iss.isTrigger = true;
                iss.triggerName = tr->name;
                iss.message = QStringLiteral("In Trigger %1 at line %2 : %3").arg(tr->name).arg(ln).arg(d.message);
                issues.append(std::move(iss));
            }
        }
    }

    return issues;
}

// ============================================================================
// ResourceNameCheckWindow ("Checking Resource Names", 1:1 TScriptInfoForm)
// ============================================================================
ResourceNameCheckWindow::ResourceNameCheckWindow(const QString& resourceKey,
                                                 const QVector<ResourceNameIssue>& initialIssues,
                                                 RefreshProvider refreshProvider,
                                                 QWidget* parent)
    : ResourceEditorWindow(resourceKey, parent),
      m_issues(initialIssues),
      m_refreshProvider(std::move(refreshProvider)) {
    setSkipClosePrompt(true);
    setWindowTitle(tr("Checking Resource Names"));
    resize(780, 460);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto& skin = SkinManager::instance();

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
    connect(actSave, &QAction::triggered, this, &ResourceNameCheckWindow::onSaveReport);
    m_toolBar->addSeparator();

    QAction* actPrint = m_toolBar->addAction(skin.toolbarIcon(3), tr("Print"));
    actPrint->setToolTip(tr("Print the information"));
    connect(actPrint, &QAction::triggered, this, &ResourceNameCheckWindow::onPrintReport);
    m_toolBar->addSeparator();

    QAction* actRefresh = m_toolBar->addAction(skin.toolbarIcon(84), tr("Refresh"));
    actRefresh->setToolTip(tr("Refresh the Information"));
    connect(actRefresh, &QAction::triggered, this, &ResourceNameCheckWindow::onRefreshReport);

    root->addWidget(m_toolBar, 0);

    auto* table = new InfoReportTable(this);
    table->onActivateRow = [this](int row) { activateRow(row); };
    m_table = table;
    configureInfoTableCommon(m_table, tr("Name Errors"));
    root->addWidget(m_table, 1);

    m_statusBar = new QStatusBar(this);
    m_statusBar->setSizeGripEnabled(true);
    m_statusBar->setFixedHeight(20);
    m_statusLabel = new QLabel(tr("Click on a line to open the resource"), m_statusBar);
    m_statusBar->addWidget(m_statusLabel, 1);
    root->addWidget(m_statusBar, 0);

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

void ResourceNameCheckWindow::setIssues(const QVector<ResourceNameIssue>& issues) {
    m_issues = issues;
    populateTable();
}

void ResourceNameCheckWindow::applyGridStyle() {
    m_table->setStyleSheet(buildInfoGridStylesheet());
}

void ResourceNameCheckWindow::populateTable() {
    m_table->setUpdatesEnabled(false);
    m_table->clearContents();

    QStringList displayTexts;
    if (m_issues.isEmpty()) {
        // Exact GMS 1.4 look: green "<No name conflicts were found>" + 1 blank trailing grid row
        m_table->setRowCount(2);
        const QString cleanText = tr("<No name conflicts were found>");
        auto* item = new QTableWidgetItem(cleanText);
        item->setForeground(QColor(0x00, 0x80, 0x00));
        m_table->setItem(0, 0, item);
        auto* blank = new QTableWidgetItem();
        blank->setFlags(Qt::ItemIsEnabled);
        m_table->setItem(1, 0, blank);
        m_table->setCurrentCell(0, 0);
        displayTexts.append(cleanText);
    } else {
        m_table->setRowCount(m_issues.size());
        const QColor errRed(0xC0, 0x00, 0x00);
        for (int r = 0; r < m_issues.size(); ++r) {
            auto* item = new QTableWidgetItem(m_issues[r].message);
            item->setForeground(errRed);
            item->setToolTip(m_issues[r].message);
            m_table->setItem(r, 0, item);
            displayTexts.append(m_issues[r].message);
        }
        m_table->setCurrentCell(0, 0);
    }

    fitSingleColumnWidth(m_table, tr("Name Errors"), displayTexts);
    m_table->setUpdatesEnabled(true);
}

void ResourceNameCheckWindow::activateRow(int row) {
    if (row < 0 || row >= m_issues.size()) return;
    const auto& iss = m_issues[row];
    emit issueActivated(iss.category, iss.resourceName, iss.subScriptName);
}

void ResourceNameCheckWindow::onSaveReport() {
    QStringList lines;
    if (m_issues.isEmpty()) {
        lines.append(tr("<No name conflicts were found>"));
    } else {
        for (const auto& iss : m_issues) lines.append(iss.message);
    }
    saveLinesToFile(this, tr("Save Name Check Results"), QStringLiteral("resource_names.rtf"),
                    tr("Checking Resource Names"), lines, m_issues.isEmpty());
}

void ResourceNameCheckWindow::onPrintReport() {
    QString out = tr("Checking Resource Names") + QStringLiteral("\n");
    if (m_issues.isEmpty()) {
        out += tr("<No name conflicts were found>") + QLatin1Char('\n');
    } else {
        for (const auto& iss : m_issues) out += iss.message + QLatin1Char('\n');
    }
    if (auto* cb = QApplication::clipboard()) {
        cb->setText(out);
    }
    m_statusLabel->setText(tr("Copied results to clipboard"));
}

void ResourceNameCheckWindow::onRefreshReport() {
    if (!m_refreshProvider) return;
    m_issues = m_refreshProvider();
    populateTable();
    m_statusLabel->setText(tr("Click on a line to open the resource"));
}

// ============================================================================
// ScriptCheckWindow ("Checking All Scripts", 1:1 TScriptInfoForm)
// ============================================================================
ScriptCheckWindow::ScriptCheckWindow(const QString& resourceKey,
                                     const QVector<ScriptErrorIssue>& initialIssues,
                                     RefreshProvider refreshProvider,
                                     QWidget* parent)
    : ResourceEditorWindow(resourceKey, parent),
      m_issues(initialIssues),
      m_refreshProvider(std::move(refreshProvider)) {
    setSkipClosePrompt(true);
    setWindowTitle(tr("Checking All Scripts"));
    resize(780, 460);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto& skin = SkinManager::instance();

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
    connect(actSave, &QAction::triggered, this, &ScriptCheckWindow::onSaveReport);
    m_toolBar->addSeparator();

    QAction* actPrint = m_toolBar->addAction(skin.toolbarIcon(3), tr("Print"));
    actPrint->setToolTip(tr("Print the information"));
    connect(actPrint, &QAction::triggered, this, &ScriptCheckWindow::onPrintReport);
    m_toolBar->addSeparator();

    QAction* actRefresh = m_toolBar->addAction(skin.toolbarIcon(84), tr("Refresh"));
    actRefresh->setToolTip(tr("Refresh the Information"));
    connect(actRefresh, &QAction::triggered, this, &ScriptCheckWindow::onRefreshReport);

    root->addWidget(m_toolBar, 0);

    auto* table = new InfoReportTable(this);
    table->onActivateRow = [this](int row) { activateRow(row); };
    m_table = table;
    configureInfoTableCommon(m_table, tr("Script Errors"));
    root->addWidget(m_table, 1);

    m_statusBar = new QStatusBar(this);
    m_statusBar->setSizeGripEnabled(true);
    m_statusBar->setFixedHeight(20);
    m_statusLabel = new QLabel(tr("Click on a line to open the script"), m_statusBar);
    m_statusBar->addWidget(m_statusLabel, 1);
    root->addWidget(m_statusBar, 0);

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

void ScriptCheckWindow::setIssues(const QVector<ScriptErrorIssue>& issues) {
    m_issues = issues;
    populateTable();
}

void ScriptCheckWindow::applyGridStyle() {
    m_table->setStyleSheet(buildInfoGridStylesheet());
}

void ScriptCheckWindow::populateTable() {
    m_table->setUpdatesEnabled(false);
    m_table->clearContents();

    QStringList displayTexts;
    if (m_issues.isEmpty()) {
        // Exact GMS 1.4 look: green "<No errors were found>" + 1 blank trailing grid row
        m_table->setRowCount(2);
        const QString cleanText = tr("<No errors were found>");
        auto* item = new QTableWidgetItem(cleanText);
        item->setForeground(QColor(0x00, 0x80, 0x00));
        m_table->setItem(0, 0, item);
        auto* blank = new QTableWidgetItem();
        blank->setFlags(Qt::ItemIsEnabled);
        m_table->setItem(1, 0, blank);
        m_table->setCurrentCell(0, 0);
        displayTexts.append(cleanText);
    } else {
        m_table->setRowCount(m_issues.size());
        const QColor errRed(0xC0, 0x00, 0x00);
        for (int r = 0; r < m_issues.size(); ++r) {
            auto* item = new QTableWidgetItem(m_issues[r].message);
            item->setForeground(errRed);
            item->setToolTip(m_issues[r].message);
            m_table->setItem(r, 0, item);
            displayTexts.append(m_issues[r].message);
        }
        m_table->setCurrentCell(0, 0);
    }

    fitSingleColumnWidth(m_table, tr("Script Errors"), displayTexts);
    m_table->setUpdatesEnabled(true);
}

void ScriptCheckWindow::activateRow(int row) {
    if (row < 0 || row >= m_issues.size()) return;
    emit issueActivated(m_issues[row]);
}

void ScriptCheckWindow::onSaveReport() {
    QStringList lines;
    if (m_issues.isEmpty()) {
        lines.append(tr("<No errors were found>"));
    } else {
        for (const auto& iss : m_issues) lines.append(iss.message);
    }
    saveLinesToFile(this, tr("Save Script Check Results"), QStringLiteral("script_errors.rtf"),
                    tr("Checking All Scripts"), lines, m_issues.isEmpty());
}

void ScriptCheckWindow::onPrintReport() {
    QString out = tr("Checking All Scripts") + QStringLiteral("\n");
    if (m_issues.isEmpty()) {
        out += tr("<No errors were found>") + QLatin1Char('\n');
    } else {
        for (const auto& iss : m_issues) out += iss.message + QLatin1Char('\n');
    }
    if (auto* cb = QApplication::clipboard()) {
        cb->setText(out);
    }
    m_statusLabel->setText(tr("Copied results to clipboard"));
}

void ScriptCheckWindow::onRefreshReport() {
    if (!m_refreshProvider) return;
    m_issues = m_refreshProvider();
    populateTable();
    m_statusLabel->setText(tr("Click on a line to open the script"));
}

// ============================================================================
// Builders for GMS 1.4 Scripts -> Show Built-in Variables / Functions /
// Extension Functions / Constants / Resource Names
// ============================================================================
QVector<SymbolInfoRow> buildBuiltInVariablesInfo(ProjectDialect dialect) {
    auto& dict = GmlDictionary::instance();
    dict.ensureLoaded();

    QStringList globals;
    QStringList instances;
    const auto& vars = dict.builtInVariables(dialect);
    for (const QString& v : vars) {
        if (v.isEmpty()) continue;
        if (isLikelyGlobalBuiltinVar(v)) {
            globals.append(v);
        } else {
            instances.append(v);
        }
    }
    std::sort(globals.begin(), globals.end());
    std::sort(instances.begin(), instances.end());

    QVector<SymbolInfoRow> rows;
    rows.reserve(globals.size() + instances.size());
    const QColor globalRed(0x80, 0x00, 0x00);
    const QColor instBlue(0x00, 0x00, 0x80);
    for (const QString& g : globals) {
        rows.append({QStringLiteral("global:  %1").arg(g), globalRed});
    }
    for (const QString& inst : instances) {
        rows.append({QStringLiteral("instance:  %1").arg(inst), instBlue});
    }
    return rows;
}

QVector<SymbolInfoRow> buildBuiltInFunctionsInfo(ProjectDialect dialect) {
    auto& dict = GmlDictionary::instance();
    dict.ensureLoaded();

    QStringList funcs(dict.functions(dialect).begin(), dict.functions(dialect).end());
    std::sort(funcs.begin(), funcs.end());

    QVector<SymbolInfoRow> rows;
    rows.reserve(funcs.size());
    const QColor funcBlue(0x00, 0x00, 0x80);
    for (const QString& fn : funcs) {
        if (!fn.isEmpty()) {
            rows.append({fn, funcBlue});
        }
    }
    return rows;
}

QVector<SymbolInfoRow> buildExtensionSymbolsInfo(const Project& project) {
    QSet<QString> funcSet;
    QSet<QString> constSet;
    for (const auto& ext : project.gmsExtensions) {
        for (const auto& ef : ext.files) {
            for (const auto& fn : ef.functions) {
                if (!fn.name.trimmed().isEmpty()) funcSet.insert(fn.name.trimmed());
            }
            for (const auto& c : ef.constants) {
                if (!c.name.trimmed().isEmpty()) constSet.insert(c.name.trimmed());
            }
        }
    }
    if (!project.gm8ExtensionPackages.isEmpty()) {
        const Gm8ExtensionSymbols syms =
            Gm8ExtensionManager::collectActiveSymbols(project.gm8ExtensionPackages, project.filePath);
        for (const auto& fn : syms.functions) {
            if (!fn.name.trimmed().isEmpty()) funcSet.insert(fn.name.trimmed());
        }
        for (const QString& c : syms.constants) {
            if (!c.trimmed().isEmpty()) constSet.insert(c.trimmed());
        }
    }

    QStringList funcs(funcSet.begin(), funcSet.end());
    QStringList consts(constSet.begin(), constSet.end());
    std::sort(funcs.begin(), funcs.end());
    std::sort(consts.begin(), consts.end());

    QVector<SymbolInfoRow> rows;
    rows.reserve(funcs.size() + consts.size());
    const QColor funcBlue(0x00, 0x00, 0x80);
    const QColor constRed(0x80, 0x00, 0x00);
    for (const QString& fn : funcs) rows.append({fn, funcBlue});
    for (const QString& c : consts) rows.append({c, constRed});
    return rows;
}

QVector<SymbolInfoRow> buildConstantsInfo(const Project& project) {
    auto& dict = GmlDictionary::instance();
    dict.ensureLoaded();

    QSet<QString> all = dict.constants(project.dialect);
    for (const auto& m : project.macros) {
        if (!m.name.trimmed().isEmpty()) all.insert(m.name.trimmed());
    }
    for (const auto& cfg : project.gmsConfigs) {
        if (cfg.name == project.activeConfigName) {
            for (const auto& m : cfg.configMacros) {
                if (!m.name.trimmed().isEmpty()) all.insert(m.name.trimmed());
            }
            break;
        }
    }
    for (int i = 0; i < project.triggers.slotCount(); ++i) {
        if (const auto* tr = project.triggers.atSlot(i)) {
            if (!tr->constantName.trimmed().isEmpty()) all.insert(tr->constantName.trimmed());
        }
    }
    for (const auto& ext : project.gmsExtensions) {
        for (const auto& ef : ext.files) {
            for (const auto& c : ef.constants) {
                if (!c.name.trimmed().isEmpty()) all.insert(c.name.trimmed());
            }
        }
    }
    if (!project.gm8ExtensionPackages.isEmpty()) {
        const Gm8ExtensionSymbols syms =
            Gm8ExtensionManager::collectActiveSymbols(project.gm8ExtensionPackages, project.filePath);
        for (const QString& c : syms.constants) {
            if (!c.trimmed().isEmpty()) all.insert(c.trimmed());
        }
    }

    QStringList sorted(all.begin(), all.end());
    std::sort(sorted.begin(), sorted.end());

    QVector<SymbolInfoRow> rows;
    rows.reserve(sorted.size());
    const QColor constRed(0x80, 0x00, 0x00);
    for (const QString& name : sorted) {
        if (!name.isEmpty()) rows.append({name, constRed});
    }
    return rows;
}

QVector<SymbolInfoRow> buildResourceNamesInfo(const Project& project) {
    struct Entry {
        QString sortKey;
        QString displayText;
        ResourceCategory category;
        QString resourceName;
        QString subScriptName;
    };
    QVector<Entry> entries;
    auto addList = [&](ResourceCategory cat, const QStringList& names, const QString& kindStr) {
        for (const QString& n : names) {
            if (n.isEmpty()) continue;
            entries.append({n, QStringLiteral("%1: %2").arg(n, kindStr), cat, n, QString()});
        }
    };
    addList(ResourceCategory::Sprites, project.sprites.activeNames(), QStringLiteral("sprite"));
    addList(ResourceCategory::Sounds, project.sounds.activeNames(), QStringLiteral("sound"));
    addList(ResourceCategory::Backgrounds, project.backgrounds.activeNames(), QStringLiteral("background"));
    addList(ResourceCategory::Paths, project.paths.activeNames(), QStringLiteral("path"));
    for (int i = 0; i < project.scripts.slotCount(); ++i) {
        const auto* sc = project.scripts.atSlot(i);
        if (!sc || sc->name.isEmpty()) continue;
        if (project.dialect == ProjectDialect::GMS14 && sc->code.contains(QStringLiteral("#define"))) {
            const auto tabs = splitScriptDefineTabs(sc->name, sc->code);
            for (const auto& t : tabs) {
                if (t.name.isEmpty()) continue;
                entries.append({t.name, QStringLiteral("%1: script").arg(t.name),
                                ResourceCategory::Scripts, sc->name, t.name});
            }
        } else {
            entries.append({sc->name, QStringLiteral("%1: script").arg(sc->name),
                            ResourceCategory::Scripts, sc->name, QString()});
        }
    }
    addList(ResourceCategory::Shaders, project.shaders.activeNames(), QStringLiteral("shader"));
    addList(ResourceCategory::Fonts, project.fonts.activeNames(), QStringLiteral("font"));
    addList(ResourceCategory::Timelines, project.timelines.activeNames(), QStringLiteral("time line"));
    addList(ResourceCategory::Objects, project.objects.activeNames(), QStringLiteral("object"));
    addList(ResourceCategory::Rooms, project.rooms.activeNames(), QStringLiteral("room"));
    addList(ResourceCategory::Triggers, project.triggers.activeNames(), QStringLiteral("trigger"));

    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        if (a.sortKey != b.sortKey) return a.sortKey < b.sortKey;
        return a.displayText < b.displayText;
    });

    QVector<SymbolInfoRow> rows;
    rows.reserve(entries.size());
    const QColor resPurple(0x80, 0x00, 0x80);
    for (const auto& e : entries) {
        rows.append({e.displayText, resPurple, true, e.category, e.resourceName, e.subScriptName});
    }
    return rows;
}

// ============================================================================
// SymbolInfoListWindow (1:1 GMS 1.4 TScriptInfoForm)
// ============================================================================
SymbolInfoListWindow::SymbolInfoListWindow(const QString& resourceKey,
                                           const QString& windowTitle,
                                           const QString& columnHeader,
                                           const QString& defaultStatusText,
                                           const QString& emptyPlaceholder,
                                           const QString& defaultSaveFileName,
                                           const QVector<SymbolInfoRow>& initialRows,
                                           RefreshProvider refreshProvider,
                                           QWidget* parent)
    : ResourceEditorWindow(resourceKey, parent),
      m_windowTitle(windowTitle),
      m_columnHeader(columnHeader),
      m_defaultStatusText(defaultStatusText),
      m_emptyPlaceholder(emptyPlaceholder),
      m_defaultSaveFileName(defaultSaveFileName),
      m_rows(initialRows),
      m_refreshProvider(std::move(refreshProvider)) {
    setSkipClosePrompt(true);
    setWindowTitle(m_windowTitle);
    resize(780, 460);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto& skin = SkinManager::instance();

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
    connect(actSave, &QAction::triggered, this, &SymbolInfoListWindow::onSaveReport);
    m_toolBar->addSeparator();

    QAction* actPrint = m_toolBar->addAction(skin.toolbarIcon(3), tr("Print"));
    actPrint->setToolTip(tr("Print the information"));
    connect(actPrint, &QAction::triggered, this, &SymbolInfoListWindow::onPrintReport);
    m_toolBar->addSeparator();

    QAction* actRefresh = m_toolBar->addAction(skin.toolbarIcon(84), tr("Refresh"));
    actRefresh->setToolTip(tr("Refresh the Information"));
    connect(actRefresh, &QAction::triggered, this, &SymbolInfoListWindow::onRefreshReport);

    root->addWidget(m_toolBar, 0);

    auto* table = new InfoReportTable(this);
    table->onActivateRow = [this](int row) { activateRow(row); };
    m_table = table;
    configureInfoTableCommon(m_table, m_columnHeader);
    root->addWidget(m_table, 1);

    m_statusBar = new QStatusBar(this);
    m_statusBar->setSizeGripEnabled(true);
    m_statusBar->setFixedHeight(20);
    m_statusLabel = new QLabel(m_defaultStatusText, m_statusBar);
    m_statusBar->addWidget(m_statusLabel, 1);
    root->addWidget(m_statusBar, 0);

    if (!m_defaultStatusText.isEmpty()) {
        connect(m_table, &QTableWidget::cellClicked, this, [this](int row, int) {
            activateRow(row);
        });
    } else {
        connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
            activateRow(row);
        });
    }

    connect(&SkinManager::instance(), &SkinManager::skinChanged, this,
            [this, actOk, actSave, actPrint, actRefresh]() {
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

void SymbolInfoListWindow::setRows(const QVector<SymbolInfoRow>& rows) {
    m_rows = rows;
    populateTable();
}

void SymbolInfoListWindow::applyGridStyle() {
    m_table->setStyleSheet(buildInfoGridStylesheet());
}

void SymbolInfoListWindow::populateTable() {
    m_table->setUpdatesEnabled(false);
    m_table->clearContents();

    QStringList displayTexts;
    if (m_rows.isEmpty()) {
        m_table->setRowCount(2);
        const QString cleanText = m_emptyPlaceholder.isEmpty() ? tr("<None>") : m_emptyPlaceholder;
        auto* item = new QTableWidgetItem(cleanText);
        item->setForeground(QColor(0x00, 0x80, 0x00));
        m_table->setItem(0, 0, item);
        auto* blank = new QTableWidgetItem();
        blank->setFlags(Qt::ItemIsEnabled);
        m_table->setItem(1, 0, blank);
        m_table->setCurrentCell(0, 0);
        displayTexts.append(cleanText);
    } else {
        m_table->setRowCount(m_rows.size());
        displayTexts.reserve(m_rows.size());
        for (int r = 0; r < m_rows.size(); ++r) {
            auto* item = new QTableWidgetItem(m_rows[r].text);
            item->setForeground(m_rows[r].color);
            item->setToolTip(m_rows[r].text);
            m_table->setItem(r, 0, item);
            displayTexts.append(m_rows[r].text);
        }
        m_table->setCurrentCell(0, 0);
    }

    fitSingleColumnWidth(m_table, m_columnHeader, displayTexts);
    m_table->setUpdatesEnabled(true);
}

void SymbolInfoListWindow::activateRow(int row) {
    if (row < 0 || row >= m_rows.size()) return;
    const auto& r = m_rows[row];
    if (r.hasResourceTarget) {
        emit resourceActivated(r.category, r.resourceName, r.subScriptName);
    }
}

void SymbolInfoListWindow::onSaveReport() {
    QStringList lines;
    if (m_rows.isEmpty()) {
        lines.append(m_emptyPlaceholder.isEmpty() ? tr("<None>") : m_emptyPlaceholder);
    } else {
        lines.reserve(m_rows.size());
        for (const auto& r : m_rows) lines.append(r.text);
    }
    saveLinesToFile(this, tr("Save Information"), m_defaultSaveFileName,
                    m_windowTitle, lines, m_rows.isEmpty());
}

void SymbolInfoListWindow::onPrintReport() {
    QString out = m_windowTitle + QLatin1Char('\n');
    if (m_rows.isEmpty()) {
        out += (m_emptyPlaceholder.isEmpty() ? tr("<None>") : m_emptyPlaceholder) + QLatin1Char('\n');
    } else {
        for (const auto& r : m_rows) out += r.text + QLatin1Char('\n');
    }
    if (auto* cb = QApplication::clipboard()) {
        cb->setText(out);
    }
    m_statusLabel->setText(tr("Copied results to clipboard"));
}

void SymbolInfoListWindow::onRefreshReport() {
    if (!m_refreshProvider) return;
    m_rows = m_refreshProvider();
    populateTable();
    m_statusLabel->setText(m_defaultStatusText);
}

// ============================================================================
// FindResourceDialog ("Finding a Resource", 1:1 GMS 1.4 InputQuery dialog)
// ============================================================================
bool FindResourceDialog::askResourceName(QWidget* parent, QString& outName) {
    VclDialog dlg(parent, VclTitleBar::CloseButton, false);
    dlg.setWindowTitle(QObject::tr("Finding a Resource"));

    QWidget* body = dlg.contentWidget();
    auto* lay = new QVBoxLayout(body);
    lay->setContentsMargins(12, 10, 12, 12);
    lay->setSpacing(6);

    auto* lbl = new QLabel(QObject::tr("Resource name:"), body);
    lay->addWidget(lbl);

    auto* edit = new QLineEdit(outName, body);
    edit->setFixedHeight(21);
    edit->setStyleSheet(QStringLiteral(
        "QLineEdit { background-color: #FFFFFF; color: #000000; border: 1px solid #808080; padding: 1px 3px; }"));
    edit->selectAll();
    lay->addWidget(edit);

    lay->addSpacing(8);

    auto* btnRow = new QHBoxLayout();
    btnRow->setContentsMargins(0, 0, 0, 0);
    btnRow->setSpacing(8);
    btnRow->addStretch(1);

    auto* btnOk = new QPushButton(QObject::tr("OK"), body);
    btnOk->setFixedSize(75, 23);
    btnOk->setDefault(true);

    auto* btnCancel = new QPushButton(QObject::tr("Cancel"), body);
    btnCancel->setFixedSize(75, 23);

    btnRow->addWidget(btnOk);
    btnRow->addWidget(btnCancel);
    btnRow->addStretch(1);
    lay->addLayout(btnRow);

    QObject::connect(btnOk, &QPushButton::clicked, &dlg, &QDialog::accept);
    QObject::connect(btnCancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    QObject::connect(edit, &QLineEdit::returnPressed, &dlg, &QDialog::accept);

    dlg.setFixedSize(268, 128);
    edit->setFocus();
    if (dlg.exec() != QDialog::Accepted) {
        return false;
    }
    outName = edit->text().trimmed();
    return true;
}

} // namespace gmide
