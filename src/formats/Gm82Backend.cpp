#include "formats/Gm82Backend.h"
#include "core/ActionLibrary.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QTextStream>
#include <algorithm>

namespace gmide {

namespace {

using KvMap = QMap<QString, QString>;

QString readTextFile(const QString& filePath, bool* existsOut = nullptr) {
    QFile f(filePath);
    if (!f.exists() || !f.open(QIODevice::ReadOnly)) {
        if (existsOut) *existsOut = false;
        return {};
    }
    if (existsOut) *existsOut = true;
    return QString::fromUtf8(f.readAll());
}

QByteArray readBinaryFile(const QString& filePath, bool* existsOut = nullptr) {
    QFile f(filePath);
    if (!f.exists() || !f.open(QIODevice::ReadOnly)) {
        if (existsOut) *existsOut = false;
        return {};
    }
    if (existsOut) *existsOut = true;
    return f.readAll();
}

bool writeTextFile(const QString& filePath, const QString& text) {
    QDir().mkpath(QFileInfo(filePath).absolutePath());
    QSaveFile f(filePath);
    if (!f.open(QIODevice::WriteOnly)) {
        return false;
    }
    const QByteArray utf8 = text.toUtf8();
    return f.write(utf8) == utf8.size() && f.commit();
}

bool writeBinaryFile(const QString& filePath, const QByteArray& bytes) {
    QDir().mkpath(QFileInfo(filePath).absolutePath());
    QSaveFile f(filePath);
    if (!f.open(QIODevice::WriteOnly)) {
        return false;
    }
    return f.write(bytes) == bytes.size() && f.commit();
}

QStringList splitLines(const QString& text) {
    QString norm = text;
    norm.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    norm.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    QStringList lines = norm.split(QLatin1Char('\n'));
    if (!lines.isEmpty() && lines.last().isEmpty()) {
        lines.removeLast();
    }
    return lines;
}

KvMap parseKvFile(const QString& filePath, bool* existsOut = nullptr) {
    KvMap kv;
    const QString text = readTextFile(filePath, existsOut);
    for (const QString& line : splitLines(text)) {
        const int eq = line.indexOf(QLatin1Char('='));
        if (eq > 0) {
            kv.insert(line.left(eq).trimmed(), line.mid(eq + 1));
        }
    }
    return kv;
}

int kvInt(const KvMap& kv, const QString& k, int def = 0) {
    const auto it = kv.constFind(k);
    if (it == kv.constEnd() || it->isEmpty()) return def;
    bool ok = false;
    const int v = it->toInt(&ok);
    return ok ? v : def;
}

quint32 kvUInt(const KvMap& kv, const QString& k, quint32 def = 0) {
    const auto it = kv.constFind(k);
    if (it == kv.constEnd() || it->isEmpty()) return def;
    bool ok = false;
    const quint32 v = it->toUInt(&ok);
    return ok ? v : def;
}

double kvDouble(const KvMap& kv, const QString& k, double def = 0.0) {
    const auto it = kv.constFind(k);
    if (it == kv.constEnd() || it->isEmpty()) return def;
    bool ok = false;
    const double v = it->toDouble(&ok);
    return ok ? v : def;
}

bool kvBool(const KvMap& kv, const QString& k, bool def = false) {
    return kvInt(kv, k, def ? 1 : 0) != 0;
}

QString kvStr(const KvMap& kv, const QString& k, const QString& def = QString()) {
    const auto it = kv.constFind(k);
    return (it == kv.constEnd()) ? def : *it;
}

// Exact match to gm82save undelimit / try_delimit
QString undelimitYyd(QString s) {
    s.replace(QStringLiteral("*\\/"), QStringLiteral("*/"));
    s.replace(QStringLiteral("\\n"), QStringLiteral("\n"));
    s.replace(QStringLiteral("\\r"), QStringLiteral("\r"));
    s.replace(QStringLiteral("\\\\"), QStringLiteral("\\"));
    return s;
}

QString delimitYyd(QString s) {
    s.replace(QStringLiteral("\\"), QStringLiteral("\\\\"));
    s.replace(QStringLiteral("\r"), QStringLiteral("\\r"));
    s.replace(QStringLiteral("\n"), QStringLiteral("\\n"));
    s.replace(QStringLiteral("*/"), QStringLiteral("*\\/"));
    return s;
}

bool isResourceArgType(int type) {
    return (type >= 5 && type <= 14) && type != 13;
}

QByteArray normalizeToBmpBytes(const QByteArray& raw) {
    if (raw.isEmpty()) return {};
    if (raw.size() >= 2 && raw[0] == 'B' && raw[1] == 'M') return raw;
    QImage img;
    if (!img.loadFromData(raw)) return raw;
    QByteArray bmp;
    QBuffer buf(&bmp);
    buf.open(QIODevice::WriteOnly);
    if (img.convertToFormat(QImage::Format_RGB888).save(&buf, "BMP") && !bmp.isEmpty()) {
        return bmp;
    }
    return raw;
}

// ============================================================================
// index.yyd & tree.yyd helpers
// ============================================================================
QStringList readIndexYyd(const QString& filePath) {
    bool exists = false;
    const QString text = readTextFile(filePath, &exists);
    if (!exists) {
        return {};
    }
    return splitLines(text);
}

bool writeIndexYyd(const QString& filePath, const QStringList& slotsList) {
    QString out;
    for (const QString& s : slotsList) {
        out += s + QStringLiteral("\r\n");
    }
    return writeTextFile(filePath, out);
}

ResourceTreeNode readTreeYyd(const QString& filePath, const QString& rootName) {
    ResourceTreeNode root;
    root.name = rootName;
    root.isGroup = true;

    bool exists = false;
    const QString text = readTextFile(filePath, &exists);
    if (!exists) {
        return root;
    }

    QVector<ResourceTreeNode*> stack;
    stack.append(&root);

    for (const QString& rawLine : splitLines(text)) {
        if (rawLine.isEmpty()) {
            continue;
        }
        int depth = 0;
        while (depth < rawLine.size() && rawLine[depth] == QLatin1Char('\t')) {
            ++depth;
        }
        if (depth >= rawLine.size()) {
            continue;
        }
        const QChar marker = rawLine[depth];
        const QString label = rawLine.mid(depth + 1);

        while (stack.size() > depth + 1) {
            stack.removeLast();
        }
        ResourceTreeNode* parent = stack.last();

        ResourceTreeNode node;
        node.name = label;
        node.isGroup = (marker == QLatin1Char('+'));
        parent->children.append(std::move(node));
        if (marker == QLatin1Char('+')) {
            stack.append(&parent->children.last());
        }
    }
    return root;
}

void serializeTreeYydNodes(const QVector<ResourceTreeNode>& nodes, int depth, QString& out) {
    const QString indent(depth, QLatin1Char('\t'));
    for (const ResourceTreeNode& n : nodes) {
        if (n.isGroup) {
            out += indent + QLatin1Char('+') + n.name + QStringLiteral("\r\n");
            serializeTreeYydNodes(n.children, depth + 1, out);
        } else {
            out += indent + QLatin1Char('|') + n.name + QStringLiteral("\r\n");
        }
    }
}

bool writeTreeYyd(const QString& filePath, const ResourceTreeNode* tree) {
    QString out;
    if (tree) {
        serializeTreeYydNodes(tree->children, 0, out);
    }
    return writeTextFile(filePath, out);
}

// ============================================================================
// GM 8.2 Event name <-> (eventType, eventNumb, eventObjName, triggerName)
// ============================================================================
bool parseEventHeader(const QString& header, ObjectEvent& ev) {
    const int us = header.indexOf(QLatin1Char('_'));
    if (us <= 0) {
        return false;
    }
    const QString typeStr = header.left(us);
    const QString param = header.mid(us + 1);

    if (typeStr == QStringLiteral("Create"))         { ev.eventType = 0; ev.eventNumb = param.toInt(); return true; }
    if (typeStr == QStringLiteral("Destroy"))        { ev.eventType = 1; ev.eventNumb = param.toInt(); return true; }
    if (typeStr == QStringLiteral("Alarm"))          { ev.eventType = 2; ev.eventNumb = param.toInt(); return true; }
    if (typeStr == QStringLiteral("Step"))           { ev.eventType = 3; ev.eventNumb = param.toInt(); return true; }
    if (typeStr == QStringLiteral("Collision"))      { ev.eventType = 4; ev.eventNumb = 0; ev.eventObjName = param; return true; }
    if (typeStr == QStringLiteral("Keyboard"))       { ev.eventType = 5; ev.eventNumb = param.toInt(); return true; }
    if (typeStr == QStringLiteral("Mouse"))          { ev.eventType = 6; ev.eventNumb = param.toInt(); return true; }
    if (typeStr == QStringLiteral("Other"))          { ev.eventType = 7; ev.eventNumb = param.toInt(); return true; }
    if (typeStr == QStringLiteral("Draw"))           { ev.eventType = 8; ev.eventNumb = param.toInt(); return true; }
    if (typeStr == QStringLiteral("KeyPress"))       { ev.eventType = 9; ev.eventNumb = param.toInt(); return true; }
    if (typeStr == QStringLiteral("KeyRelease"))     { ev.eventType = 10; ev.eventNumb = param.toInt(); return true; }
    if (typeStr == QStringLiteral("Trigger"))        { ev.eventType = 11; ev.eventNumb = 0; ev.triggerName = param; return true; }
    return false;
}

QString formatEventHeader(const ObjectEvent& ev) {
    switch (ev.eventType) {
    case 0:  return QStringLiteral("Create_%1").arg(ev.eventNumb);
    case 1:  return QStringLiteral("Destroy_%1").arg(ev.eventNumb);
    case 2:  return QStringLiteral("Alarm_%1").arg(ev.eventNumb);
    case 3:  return QStringLiteral("Step_%1").arg(ev.eventNumb);
    case 4:  return QStringLiteral("Collision_%1").arg(ev.eventObjName);
    case 5:  return QStringLiteral("Keyboard_%1").arg(ev.eventNumb);
    case 6:  return QStringLiteral("Mouse_%1").arg(ev.eventNumb);
    case 7:  return QStringLiteral("Other_%1").arg(ev.eventNumb);
    case 8:  return QStringLiteral("Draw_%1").arg(ev.eventNumb);
    case 9:  return QStringLiteral("KeyPress_%1").arg(ev.eventNumb);
    case 10: return QStringLiteral("KeyRelease_%1").arg(ev.eventNumb);
    case 11: return QStringLiteral("Trigger_%1").arg(ev.triggerName);
    default: return QStringLiteral("Other_%1").arg(ev.eventNumb);
    }
}

// ============================================================================
// YYD ACTION block parser & emitter
// ============================================================================
const QString kYydActionMarker = QStringLiteral("/*\"/*'/**//* YYD ACTION");

ActionData makeCodeAction(const QString& code, const QString& who = QStringLiteral("self")) {
    ActionData a;
    a.libId = 1;
    a.id = 603;
    a.kind = 7;
    a.useRelative = false;
    a.isQuestion = false;
    a.useApplyTo = true;
    a.execType = 2;
    a.whoName = who.isEmpty() ? QStringLiteral("self") : who;
    ActionArgument arg;
    arg.kind = 1;
    arg.value = code;
    a.arguments.append(std::move(arg));
    return a;
}

QVector<ActionData> parseYydActionsBody(const QString& body) {
    QVector<ActionData> actions;
    QString norm = body;
    norm.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));

    if (!norm.contains(kYydActionMarker)) {
        if (!norm.trimmed().isEmpty()) {
            actions.append(makeCodeAction(norm));
        }
        return actions;
    }

    int pos = 0;
    while (pos < norm.size()) {
        const int start = norm.indexOf(kYydActionMarker, pos);
        if (start < 0) {
            break;
        }
        const int endComment = norm.indexOf(QStringLiteral("*/"), start + kYydActionMarker.size());
        if (endComment < 0) {
            break;
        }
        const QString headerBlock = norm.mid(start + kYydActionMarker.size(),
                                             endComment - (start + kYydActionMarker.size()));
        int bodyStart = endComment + 2;
        if (bodyStart < norm.size() && norm[bodyStart] == QLatin1Char('\n')) {
            ++bodyStart;
        }
        const int nextStart = norm.indexOf(kYydActionMarker, bodyStart);
        const QString trailingBody = (nextStart < 0) ? norm.mid(bodyStart) : norm.mid(bodyStart, nextStart - bodyStart);

        KvMap kv;
        for (const QString& line : headerBlock.split(QLatin1Char('\n'))) {
            const int eq = line.indexOf(QLatin1Char('='));
            if (eq > 0) {
                kv.insert(line.left(eq).trimmed(), line.mid(eq + 1));
            }
        }

        ActionData a;
        a.libId = kvInt(kv, QStringLiteral("lib_id"), 1);
        a.id = kvInt(kv, QStringLiteral("action_id"), 603);
        a.relative = kvBool(kv, QStringLiteral("relative"), false);
        a.isNot = kvBool(kv, QStringLiteral("invert"), false);
        a.whoName = kvStr(kv, QStringLiteral("applies_to"), QStringLiteral("self"));

        // Hydrate exact metadata from native .lib action registry
        const ActionDef* def = ActionLibraryRegistry::instance().findAction(ProjectDialect::GM82, a.libId, a.id);
        if (def) {
            a.kind = def->kind;
            a.useRelative = def->showRelative;
            a.isQuestion = def->isQuestion;
            a.useApplyTo = def->showApplyTo;
            a.execType = def->execType;
            a.functionName = def->execFunction;
            a.codeString = def->execCode;
        } else {
            // Reasonable fallbacks when a custom external .lib is not installed
            a.useRelative = kv.contains(QStringLiteral("relative"));
            a.useApplyTo = kv.contains(QStringLiteral("applies_to"));
            a.kind = 0;
            a.execType = 2;
        }

        if (a.kind == 7 || (a.libId == 1 && a.id == 603)) {
            a.kind = 7;
            a.useApplyTo = true;
            a.execType = 2;
            a.arguments = {{1, trailingBody}};
        } else if (a.kind == 5 || (a.libId == 1 && a.id == 423)) {
            a.kind = 5;
            a.execType = 0;
            a.arguments = {{0, kv.contains(QStringLiteral("repeats"))
                                   ? kvStr(kv, QStringLiteral("repeats"))
                                   : kvStr(kv, QStringLiteral("arg0"), QStringLiteral("1"))}};
        } else if (a.kind == 6 || (a.libId == 1 && a.id == 611)) {
            a.kind = 6;
            a.useRelative = true;
            a.useApplyTo = true;
            a.execType = 2;
            a.arguments = {
                {1, kv.contains(QStringLiteral("var_name"))
                        ? kvStr(kv, QStringLiteral("var_name"))
                        : kvStr(kv, QStringLiteral("arg0"))},
                {0, kv.contains(QStringLiteral("var_value"))
                        ? kvStr(kv, QStringLiteral("var_value"))
                        : kvStr(kv, QStringLiteral("arg1"))},
            };
        } else if (a.libId == 1 && a.id == 422) {
            a.kind = 1;
            a.execType = 0;
            a.arguments.clear();
        } else if (a.libId == 1 && a.id == 424) {
            a.kind = 2;
            a.execType = 0;
            a.arguments.clear();
        } else if (a.libId == 1 && a.id == 421) {
            a.kind = 3;
            a.execType = 0;
            a.arguments.clear();
        } else if (a.libId == 1 && a.id == 425) {
            a.kind = 4;
            a.execType = 0;
            a.arguments.clear();
        } else {
            int maxArg = def ? def->argCount : 0;
            for (int i = 0; i < 8; ++i) {
                if (kv.contains(QStringLiteral("arg%1").arg(i))) {
                    maxArg = qMax(maxArg, i + 1);
                }
            }
            // Compatibility with legacy non-standard 612 headers if encountered
            if (a.libId == 1 && a.id == 612 && !kv.contains(QStringLiteral("arg0")) &&
                kv.contains(QStringLiteral("var_name"))) {
                a.kind = 0;
                a.isQuestion = true;
                a.useApplyTo = true;
                a.arguments = {
                    {1, kvStr(kv, QStringLiteral("var_name"))},
                    {0, kvStr(kv, QStringLiteral("var_value"))},
                    {4, kvStr(kv, QStringLiteral("operation"), QStringLiteral("0"))},
                };
            } else {
                a.arguments.reserve(maxArg);
                for (int i = 0; i < maxArg; ++i) {
                    ActionArgument arg;
                    arg.kind = (def && i < def->args.size()) ? def->args[i].type : 0;
                    const QString rawVal = kvStr(kv, QStringLiteral("arg%1").arg(i),
                                                 (def && i < def->args.size()) ? def->args[i].defaultValue : QString());
                    arg.value = isResourceArgType(arg.kind) ? rawVal : undelimitYyd(rawVal);
                    if (arg.value == QStringLiteral("<undefined>")) {
                        arg.value.clear();
                    }
                    a.arguments.append(std::move(arg));
                }
            }
        }

        actions.append(std::move(a));
        if (nextStart < 0) {
            break;
        }
        pos = nextStart;
    }

    return actions;
}

QString serializeYydActions(const QVector<ActionData>& actions) {
    QString out;
    for (const ActionData& a : actions) {
        out += kYydActionMarker + QStringLiteral("\r\n");
        out += QStringLiteral("lib_id=%1\r\n").arg(a.libId);
        out += QStringLiteral("action_id=%1\r\n").arg(a.id);

        if (a.kind == 7 || (a.libId == 1 && a.id == 603)) {
            out += QStringLiteral("applies_to=%1\r\n").arg(a.whoName.isEmpty() ? QStringLiteral("self") : a.whoName);
            out += QStringLiteral("*/\r\n");
            QString code = a.arguments.isEmpty() ? QString() : a.arguments.first().value;
            if (!code.isEmpty()) {
                code.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
                code.replace(QLatin1Char('\n'), QStringLiteral("\r\n"));
                out += code;
                if (!code.endsWith(QStringLiteral("\r\n"))) {
                    out += QStringLiteral("\r\n");
                }
            }
            continue;
        }

        if (a.kind == 5 || (a.libId == 1 && a.id == 423)) {
            out += QStringLiteral("repeats=%1\r\n").arg(a.arguments.isEmpty() ? QStringLiteral("1") : a.arguments[0].value);
            out += QStringLiteral("*/\r\n");
            continue;
        }

        if (a.kind == 6 || (a.libId == 1 && a.id == 611)) {
            out += QStringLiteral("relative=%1\r\n").arg(a.relative ? 1 : 0);
            out += QStringLiteral("applies_to=%1\r\n").arg(a.whoName.isEmpty() ? QStringLiteral("self") : a.whoName);
            out += QStringLiteral("var_name=%1\r\n").arg(a.arguments.size() > 0 ? a.arguments[0].value : QString());
            out += QStringLiteral("var_value=%1\r\n").arg(a.arguments.size() > 1 ? a.arguments[1].value : QString());
            out += QStringLiteral("*/\r\n");
            continue;
        }

        if (a.libId == 1 && (a.id == 422 || a.id == 424 || a.id == 421 || a.id == 425)) {
            out += QStringLiteral("*/\r\n");
            continue;
        }

        if (a.useRelative) {
            out += QStringLiteral("relative=%1\r\n").arg(a.relative ? 1 : 0);
        }
        if (a.useApplyTo) {
            out += QStringLiteral("applies_to=%1\r\n").arg(a.whoName.isEmpty() ? QStringLiteral("self") : a.whoName);
        }
        out += QStringLiteral("invert=%1\r\n").arg(a.isNot ? 1 : 0);
        for (int i = 0; i < a.arguments.size(); ++i) {
            const QString val = isResourceArgType(a.arguments[i].kind)
                                    ? a.arguments[i].value
                                    : delimitYyd(a.arguments[i].value);
            out += QStringLiteral("arg%1=%2\r\n").arg(i).arg(val);
        }
        out += QStringLiteral("*/\r\n");
    }
    return out;
}

// Splits a #define-delimited GM 8.2 GML file into (headerName, body) pairs
QVector<QPair<QString, QString>> splitDefineSections(const QString& text) {
    QVector<QPair<QString, QString>> sections;
    QString norm = text;
    norm.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    norm = stripSingleTrailingNewline(norm);

    const QStringList lines = norm.split(QLatin1Char('\n'));
    QString currentHeader;
    QStringList currentBody;
    bool inSection = false;

    auto flushSection = [&]() {
        QString body = currentBody.join(QLatin1Char('\n'));
        if (!currentBody.isEmpty()) {
            body += QLatin1Char('\n');
        }
        sections.append({currentHeader, std::move(body)});
    };

    for (const QString& line : lines) {
        if (line.startsWith(QStringLiteral("#define "))) {
            if (inSection) {
                flushSection();
            }
            currentHeader = line.mid(8).trimmed();
            currentBody.clear();
            inSection = true;
        } else if (inSection) {
            currentBody.append(line);
        }
    }
    if (inSection) {
        flushSection();
    }
    return sections;
}

} // namespace

bool Gm82Backend::canHandlePath(const QString& path) const {
    return path.toLower().endsWith(QStringLiteral(".gm82"));
}

ProjectIoResult Gm82Backend::load(const QString& path, Project& outProject, const ProjectIoOptions& options) {
    ProjectIoResult res;
    QFileInfo fi(path);
    if (!fi.exists()) {
        res.errorMessage = QStringLiteral("Project file not found: %1").arg(path);
        return res;
    }

    const QDir rootDir = fi.dir();
    bool rootExists = false;
    const KvMap rootKv = parseKvFile(path, &rootExists);
    if (!rootExists) {
        res.errorMessage = QStringLiteral("Unable to read GM 8.2 project file: %1").arg(path);
        return res;
    }

    Project p = Project::createEmpty(ProjectDialect::GM82);
    p.filePath = fi.absoluteFilePath();
    p.projectName = fi.completeBaseName();
    p.gameId = kvUInt(rootKv, QStringLiteral("gameid"), 100000);

    // Pre-read resource index.yyd lists so we have exact progress counts without double I/O
    const QStringList trigIdx = readIndexYyd(QDir(rootDir.filePath(QStringLiteral("triggers"))).filePath(QStringLiteral("index.yyd")));
    const QStringList sndIdx  = readIndexYyd(QDir(rootDir.filePath(QStringLiteral("sounds"))).filePath(QStringLiteral("index.yyd")));
    const QStringList sprIdx  = readIndexYyd(QDir(rootDir.filePath(QStringLiteral("sprites"))).filePath(QStringLiteral("index.yyd")));
    const QStringList bgIdx   = readIndexYyd(QDir(rootDir.filePath(QStringLiteral("backgrounds"))).filePath(QStringLiteral("index.yyd")));
    const QStringList pathIdx = readIndexYyd(QDir(rootDir.filePath(QStringLiteral("paths"))).filePath(QStringLiteral("index.yyd")));
    const QStringList scrIdx  = readIndexYyd(QDir(rootDir.filePath(QStringLiteral("scripts"))).filePath(QStringLiteral("index.yyd")));
    const QStringList fntIdx  = readIndexYyd(QDir(rootDir.filePath(QStringLiteral("fonts"))).filePath(QStringLiteral("index.yyd")));
    const QStringList tlIdx   = readIndexYyd(QDir(rootDir.filePath(QStringLiteral("timelines"))).filePath(QStringLiteral("index.yyd")));
    const QStringList objIdx  = readIndexYyd(QDir(rootDir.filePath(QStringLiteral("objects"))).filePath(QStringLiteral("index.yyd")));
    const QStringList rmIdx   = readIndexYyd(QDir(rootDir.filePath(QStringLiteral("rooms"))).filePath(QStringLiteral("index.yyd")));
    const QStringList dfIdx   = readIndexYyd(QDir(rootDir.filePath(QStringLiteral("datafiles"))).filePath(QStringLiteral("index.yyd")));

    auto countNonEmpty = [](const QStringList& lst) {
        int n = 0;
        for (const QString& s : lst) if (!s.isEmpty()) ++n;
        return n;
    };
    const int totalItems = qMax(1,
        1 +
        countNonEmpty(trigIdx) + countNonEmpty(sndIdx) + countNonEmpty(sprIdx) +
        countNonEmpty(bgIdx) + countNonEmpty(pathIdx) + countNonEmpty(scrIdx) +
        countNonEmpty(fntIdx) + countNonEmpty(tlIdx) + countNonEmpty(objIdx) +
        countNonEmpty(rmIdx) + countNonEmpty(dfIdx));
    int doneItems = 0;
    auto reportLoad = [&](const QString& label) {
        if (!options.onProgress) return;
        const int pct = qBound(0, (doneItems * 100) / totalItems, 100);
        options.onProgress(pct, label);
        ++doneItems;
    };
    reportLoad(QStringLiteral("settings"));

    // Project metadata from .gm82 root
    auto& gs = p.gm8Settings;
    gs.author = kvStr(rootKv, QStringLiteral("info_author"));
    gs.version = kvStr(rootKv, QStringLiteral("info_version"), QStringLiteral("1.0"));
    gs.information = undelimitYyd(kvStr(rootKv, QStringLiteral("info_information")));
    gs.company = kvStr(rootKv, QStringLiteral("exe_company"));
    gs.product = kvStr(rootKv, QStringLiteral("exe_product"));
    gs.copyright = kvStr(rootKv, QStringLiteral("exe_copyright"));
    gs.description = kvStr(rootKv, QStringLiteral("exe_description"));
    {
        const QStringList vparts = kvStr(rootKv, QStringLiteral("exe_version"), QStringLiteral("1.0.0.0")).split(QLatin1Char('.'));
        if (vparts.size() >= 1) gs.versionMajor = vparts[0].toUInt();
        if (vparts.size() >= 2) gs.versionMinor = vparts[1].toUInt();
        if (vparts.size() >= 3) gs.versionRelease = vparts[2].toUInt();
        if (vparts.size() >= 4) gs.versionBuild = vparts[3].toUInt();
    }

    // --- Settings directory ---
    {
        const QDir sdir(rootDir.filePath(QStringLiteral("settings")));
        const KvMap skv = parseKvFile(sdir.filePath(QStringLiteral("settings.txt")));
        if (!skv.isEmpty()) {
            gs.fullscreen = kvBool(skv, QStringLiteral("fullscreen"), false);
            gs.interpolatePixels = kvBool(skv, QStringLiteral("interpolate_pixels"), false);
            gs.dontDrawBorder = kvBool(skv, QStringLiteral("dont_draw_border"), false);
            gs.displayCursor = kvBool(skv, QStringLiteral("display_cursor"), true);
            gs.scaling = kvInt(skv, QStringLiteral("scaling"), -1);
            gs.allowResize = kvBool(skv, QStringLiteral("allow_resize"), false);
            gs.alwaysOnTop = kvBool(skv, QStringLiteral("window_on_top"), false);
            gs.clearColor = kvUInt(skv, QStringLiteral("clear_color"), 0);
            gs.setResolution = kvBool(skv, QStringLiteral("set_resolution"), false);
            gs.colorDepth = kvInt(skv, QStringLiteral("color_depth"), 0);
            gs.resolution = kvInt(skv, QStringLiteral("resolution"), 0);
            gs.frequency = kvInt(skv, QStringLiteral("frequency"), 0);
            gs.dontShowButtons = kvBool(skv, QStringLiteral("dont_show_buttons"), false);
            gs.vsync = kvBool(skv, QStringLiteral("vsync"), false);
            gs.swapCreationEvents = kvBool(skv, QStringLiteral("swap_creation_events"), false);
            gs.disableScreensaver = kvBool(skv, QStringLiteral("disable_screensaver"), true);
            gs.f4FullscreenToggle = kvBool(skv, QStringLiteral("f4_fullscreen_toggle"), true);
            gs.f1HelpMenu = kvBool(skv, QStringLiteral("f1_help_menu"), true);
            gs.escCloseGame = kvBool(skv, QStringLiteral("esc_close_game"), true);
            gs.f5SaveF6Load = kvBool(skv, QStringLiteral("f5_save_f6_load"), true);
            gs.f9Screenshot = kvBool(skv, QStringLiteral("f9_screenshot"), true);
            gs.treatCloseAsEsc = kvBool(skv, QStringLiteral("treat_close_as_esc"), true);
            gs.priority = kvInt(skv, QStringLiteral("priority"), 0);
            gs.freezeOnLoseFocus = kvBool(skv, QStringLiteral("freeze_on_lose_focus"), false);
            gs.customLoadImage = kvBool(skv, QStringLiteral("custom_loader"), false);
            gs.loadingBarMode = kvInt(skv, QStringLiteral("custom_bar"), 1);
            gs.loadTransparent = kvBool(skv, QStringLiteral("transparent"), false);
            gs.loadAlpha = kvInt(skv, QStringLiteral("translucency"), 255);
            gs.scaleProgressBar = kvBool(skv, QStringLiteral("scale_progress_bar"), true);
            gs.showErrorMessages = kvBool(skv, QStringLiteral("show_error_messages"), true);
            gs.logErrors = kvBool(skv, QStringLiteral("log_errors"), false);
            gs.alwaysAbort = kvBool(skv, QStringLiteral("always_abort"), false);
            gs.zeroUninitializedVars = kvBool(skv, QStringLiteral("zero_uninitialized_vars"), false);
            gs.errorOnUninitializedArgs = kvBool(skv, QStringLiteral("error_on_uninitialized_args"), false);
        }
        const bool barHasBg = skv.isEmpty() ? true : kvBool(skv, QStringLiteral("bar_has_bg"), true);
        const bool barHasFg = skv.isEmpty() ? true : kvBool(skv, QStringLiteral("bar_has_fg"), true);

        gs.iconBytes = readBinaryFile(sdir.filePath(QStringLiteral("icon.ico")));
        // Official GM 8.2 saves loader.bmp / back.bmp / front.bmp; keep .png fallbacks for legacy projects
        gs.loadImageBytes = readBinaryFile(sdir.filePath(QStringLiteral("loader.bmp")));
        if (gs.loadImageBytes.isEmpty()) {
            gs.loadImageBytes = readBinaryFile(sdir.filePath(QStringLiteral("loading.png")));
        }
        if (gs.loadingBarMode == 2 && barHasBg) {
            gs.loadingBarBackPng = readBinaryFile(sdir.filePath(QStringLiteral("back.bmp")));
            if (gs.loadingBarBackPng.isEmpty()) {
                gs.loadingBarBackPng = readBinaryFile(sdir.filePath(QStringLiteral("back.png")));
            }
        }
        if (gs.loadingBarMode == 2 && barHasFg) {
            gs.loadingBarFrontPng = readBinaryFile(sdir.filePath(QStringLiteral("front.bmp")));
            if (gs.loadingBarFrontPng.isEmpty()) {
                gs.loadingBarFrontPng = readBinaryFile(sdir.filePath(QStringLiteral("front.png")));
            }
        }

        // Constants
        const QString ctxt = readTextFile(sdir.filePath(QStringLiteral("constants.txt")));
        for (const QString& line : splitLines(ctxt)) {
            const int eq = line.indexOf(QLatin1Char('='));
            if (eq > 0) {
                p.macros.append({line.left(eq).trimmed(), line.mid(eq + 1)});
            }
        }

        // Extensions
        const QString etxt = readTextFile(sdir.filePath(QStringLiteral("extensions.txt")));
        for (const QString& line : splitLines(etxt)) {
            if (!line.trimmed().isEmpty()) {
                p.gm8ExtensionPackages.append(line.trimmed());
            }
        }

        // Game Info
        const KvMap gikv = parseKvFile(sdir.filePath(QStringLiteral("game_information.txt")));
        if (!gikv.isEmpty()) {
            p.gameInfo.bgColor = kvUInt(gikv, QStringLiteral("color"), 0xE1FFFFu);
            p.gameInfo.newWindow = kvBool(gikv, QStringLiteral("new_window"), false);
            p.gameInfo.caption = kvStr(gikv, QStringLiteral("caption"), QStringLiteral("Game Information"));
            p.gameInfo.left = kvInt(gikv, QStringLiteral("left"), -1);
            p.gameInfo.top = kvInt(gikv, QStringLiteral("top"), -1);
            p.gameInfo.width = kvInt(gikv, QStringLiteral("width"), 600);
            p.gameInfo.height = kvInt(gikv, QStringLiteral("height"), 400);
            p.gameInfo.border = kvBool(gikv, QStringLiteral("border"), true);
            p.gameInfo.resizable = kvBool(gikv, QStringLiteral("resizable"), true);
            p.gameInfo.onTop = kvBool(gikv, QStringLiteral("window_on_top"), false);
            p.gameInfo.freezeGame = kvBool(gikv, QStringLiteral("freeze_game"), true);
        }
        bool rtfExists = false;
        const QString rtf = readTextFile(sdir.filePath(QStringLiteral("game_information.rtf")), &rtfExists);
        if (rtfExists) {
            p.gameInfo.rtfText = rtf;
        }
    }

    // --- Triggers ---
    {
        const QDir dir(rootDir.filePath(QStringLiteral("triggers")));
        for (const QString& name : trigIdx) {
            if (name.isEmpty()) { p.triggers.appendEmptySlot(); continue; }
            reportLoad(QStringLiteral("triggers\\") + name);
            const KvMap kv = parseKvFile(dir.filePath(name + QStringLiteral(".txt")));
            TriggerResource tr;
            tr.name = name;
            tr.constantName = kvStr(kv, QStringLiteral("constant"));
            tr.momentKind = kvInt(kv, QStringLiteral("kind"), 0);
            tr.condition = readTextFile(dir.filePath(name + QStringLiteral(".gml"))).trimmed();
            p.triggers.append(std::move(tr));
        }
    }

    // --- Sounds ---
    {
        const QDir dir(rootDir.filePath(QStringLiteral("sounds")));
        for (const QString& name : sndIdx) {
            if (name.isEmpty()) { p.sounds.appendEmptySlot(); continue; }
            reportLoad(QStringLiteral("sounds\\") + name);
            const KvMap kv = parseKvFile(dir.filePath(name + QStringLiteral(".txt")));
            SoundResource s;
            s.name = name;
            s.extension = kvStr(kv, QStringLiteral("extension"), QStringLiteral(".wav"));
            s.origName = kvStr(kv, QStringLiteral("source"), name + s.extension);
            s.kind = kvInt(kv, QStringLiteral("kind"), 0);
            s.effects = kvInt(kv, QStringLiteral("effects"), 0);
            s.volume = kvDouble(kv, QStringLiteral("volume"), 1.0);
            s.pan = kvDouble(kv, QStringLiteral("pan"), 0.0);
            s.preload = kvBool(kv, QStringLiteral("preload"), true);
            if (kvBool(kv, QStringLiteral("exists"), true)) {
                s.data = readBinaryFile(dir.filePath(name + s.extension));
            }
            p.sounds.append(std::move(s));
        }
        p.trees.insert(ResourceCategory::Sounds, readTreeYyd(dir.filePath(QStringLiteral("tree.yyd")), QStringLiteral("Sounds")));
    }

    // --- Sprites ---
    {
        const QDir dir(rootDir.filePath(QStringLiteral("sprites")));
        for (const QString& name : sprIdx) {
            if (name.isEmpty()) { p.sprites.appendEmptySlot(); continue; }
            reportLoad(QStringLiteral("sprites\\") + name);
            const QDir sdir(dir.filePath(name));
            const KvMap kv = parseKvFile(sdir.filePath(QStringLiteral("sprite.txt")));
            SpriteResource s;
            s.name = name;
            s.originX = kvInt(kv, QStringLiteral("origin_x"), 0);
            s.originY = kvInt(kv, QStringLiteral("origin_y"), 0);
            s.colKind = kvInt(kv, QStringLiteral("collision_shape"), 1);
            s.alphaTolerance = kvInt(kv, QStringLiteral("alpha_tolerance"), 0);
            s.separateMasks = kvBool(kv, QStringLiteral("per_frame_colliders"), false);
            s.bboxMode = kvInt(kv, QStringLiteral("bbox_type"), 0);
            s.bboxLeft = kvInt(kv, QStringLiteral("bbox_left"), 0);
            s.bboxTop = kvInt(kv, QStringLiteral("bbox_top"), 0);
            s.bboxRight = kvInt(kv, QStringLiteral("bbox_right"), 0);
            s.bboxBottom = kvInt(kv, QStringLiteral("bbox_bottom"), 0);
            const int frameCount = kvInt(kv, QStringLiteral("frames"), 0);
            s.frames.reserve(frameCount);
            for (int fi = 0; fi < frameCount; ++fi) {
                QImage img(sdir.filePath(QStringLiteral("%1.png").arg(fi)));
                if (!img.isNull()) {
                    img = img.convertToFormat(QImage::Format_ARGB32);
                }
                s.frames.append(std::move(img));
            }
            p.sprites.append(std::move(s));
        }
        p.trees.insert(ResourceCategory::Sprites, readTreeYyd(dir.filePath(QStringLiteral("tree.yyd")), QStringLiteral("Sprites")));
    }

    // --- Backgrounds ---
    {
        const QDir dir(rootDir.filePath(QStringLiteral("backgrounds")));
        for (const QString& name : bgIdx) {
            if (name.isEmpty()) { p.backgrounds.appendEmptySlot(); continue; }
            reportLoad(QStringLiteral("backgrounds\\") + name);
            const KvMap kv = parseKvFile(dir.filePath(name + QStringLiteral(".txt")));
            BackgroundResource bg;
            bg.name = name;
            bg.isTileset = kvBool(kv, QStringLiteral("tileset"), false);
            bg.tileWidth = kvInt(kv, QStringLiteral("tile_width"), 16);
            bg.tileHeight = kvInt(kv, QStringLiteral("tile_height"), 16);
            bg.tileHOffset = kvInt(kv, QStringLiteral("tile_hoffset"), 0);
            bg.tileVOffset = kvInt(kv, QStringLiteral("tile_voffset"), 0);
            bg.tileHSep = kvInt(kv, QStringLiteral("tile_hsep"), 0);
            bg.tileVSep = kvInt(kv, QStringLiteral("tile_vsep"), 0);
            if (kvBool(kv, QStringLiteral("exists"), true)) {
                QImage img(dir.filePath(name + QStringLiteral(".png")));
                if (!img.isNull()) {
                    bg.image = img.convertToFormat(QImage::Format_ARGB32);
                }
            }
            p.backgrounds.append(std::move(bg));
        }
        p.trees.insert(ResourceCategory::Backgrounds, readTreeYyd(dir.filePath(QStringLiteral("tree.yyd")), QStringLiteral("Backgrounds")));
    }

    // --- Paths ---
    {
        const QDir dir(rootDir.filePath(QStringLiteral("paths")));
        for (const QString& name : pathIdx) {
            if (name.isEmpty()) { p.paths.appendEmptySlot(); continue; }
            reportLoad(QStringLiteral("paths\\") + name);
            const QDir pdir(dir.filePath(name));
            const KvMap kv = parseKvFile(pdir.filePath(QStringLiteral("path.txt")));
            PathResource pt;
            pt.name = name;
            pt.kind = kvInt(kv, QStringLiteral("connection"), 0);
            pt.closed = kvBool(kv, QStringLiteral("closed"), true);
            pt.precision = kvInt(kv, QStringLiteral("precision"), 4);
            pt.backRoomName = kvStr(kv, QStringLiteral("background"));
            pt.hSnap = kvInt(kv, QStringLiteral("snap_x"), 16);
            pt.vSnap = kvInt(kv, QStringLiteral("snap_y"), 16);
            for (const QString& line : splitLines(readTextFile(pdir.filePath(QStringLiteral("points.txt"))))) {
                const QStringList cols = line.split(QLatin1Char(','));
                if (cols.size() >= 3) {
                    pt.points.append({cols[0].toDouble(), cols[1].toDouble(), cols[2].toDouble()});
                }
            }
            p.paths.append(std::move(pt));
        }
        p.trees.insert(ResourceCategory::Paths, readTreeYyd(dir.filePath(QStringLiteral("tree.yyd")), QStringLiteral("Paths")));
    }

    // --- Scripts ---
    {
        const QDir dir(rootDir.filePath(QStringLiteral("scripts")));
        for (const QString& name : scrIdx) {
            if (name.isEmpty()) { p.scripts.appendEmptySlot(); continue; }
            reportLoad(QStringLiteral("scripts\\") + name);
            ScriptResource sc;
            sc.name = name;
            sc.code = readTextFile(dir.filePath(name + QStringLiteral(".gml")));
            p.scripts.append(std::move(sc));
        }
        p.trees.insert(ResourceCategory::Scripts, readTreeYyd(dir.filePath(QStringLiteral("tree.yyd")), QStringLiteral("Scripts")));
    }

    // --- Fonts ---
    {
        const QDir dir(rootDir.filePath(QStringLiteral("fonts")));
        for (const QString& name : fntIdx) {
            if (name.isEmpty()) { p.fonts.appendEmptySlot(); continue; }
            reportLoad(QStringLiteral("fonts\\") + name);
            const KvMap kv = parseKvFile(dir.filePath(name + QStringLiteral(".txt")));
            FontResource f;
            f.name = name;
            f.fontName = kvStr(kv, QStringLiteral("name"), QStringLiteral("Arial"));
            f.size = kvInt(kv, QStringLiteral("size"), 12);
            f.bold = kvBool(kv, QStringLiteral("bold"), false);
            f.italic = kvBool(kv, QStringLiteral("italic"), false);
            f.charset = kvInt(kv, QStringLiteral("charset"), 1);
            f.aa = kvInt(kv, QStringLiteral("aa_level"), 3);
            f.ranges = {{kvInt(kv, QStringLiteral("range_start"), 32), kvInt(kv, QStringLiteral("range_end"), 127)}};
            f.atlasDirty = true;
            p.fonts.append(std::move(f));
        }
        p.trees.insert(ResourceCategory::Fonts, readTreeYyd(dir.filePath(QStringLiteral("tree.yyd")), QStringLiteral("Fonts")));
    }

    // --- Timelines ---
    {
        const QDir dir(rootDir.filePath(QStringLiteral("timelines")));
        for (const QString& name : tlIdx) {
            if (name.isEmpty()) { p.timelines.appendEmptySlot(); continue; }
            reportLoad(QStringLiteral("timelines\\") + name);
            TimelineResource tl;
            tl.name = name;
            const QString gml = readTextFile(dir.filePath(name + QStringLiteral(".gml")));
            for (const auto& sec : splitDefineSections(gml)) {
                TimelineMoment m;
                m.step = sec.first.toInt();
                m.actions = parseYydActionsBody(sec.second);
                tl.moments.append(std::move(m));
            }
            p.timelines.append(std::move(tl));
        }
        p.trees.insert(ResourceCategory::Timelines, readTreeYyd(dir.filePath(QStringLiteral("tree.yyd")), QStringLiteral("Time Lines")));
    }

    // --- Objects ---
    {
        const QDir dir(rootDir.filePath(QStringLiteral("objects")));
        for (const QString& name : objIdx) {
            if (name.isEmpty()) { p.objects.appendEmptySlot(); continue; }
            reportLoad(QStringLiteral("objects\\") + name);
            const KvMap kv = parseKvFile(dir.filePath(name + QStringLiteral(".txt")));
            ObjectResource obj;
            obj.name = name;
            obj.spriteName = kvStr(kv, QStringLiteral("sprite"));
            obj.visible = kvBool(kv, QStringLiteral("visible"), true);
            obj.solid = kvBool(kv, QStringLiteral("solid"), false);
            obj.persistent = kvBool(kv, QStringLiteral("persistent"), false);
            obj.depth = kvInt(kv, QStringLiteral("depth"), 0);
            obj.parentName = kvStr(kv, QStringLiteral("parent"));
            obj.maskName = kvStr(kv, QStringLiteral("mask"));

            const QString gml = readTextFile(dir.filePath(name + QStringLiteral(".gml")));
            for (const auto& sec : splitDefineSections(gml)) {
                ObjectEvent ev;
                if (parseEventHeader(sec.first, ev)) {
                    ev.actions = parseYydActionsBody(sec.second);
                    obj.events.append(std::move(ev));
                }
            }
            p.objects.append(std::move(obj));
        }
        p.trees.insert(ResourceCategory::Objects, readTreeYyd(dir.filePath(QStringLiteral("tree.yyd")), QStringLiteral("Objects")));
    }

    // --- Rooms ---
    {
        const QDir dir(rootDir.filePath(QStringLiteral("rooms")));
        quint32 nextInstId = 100001;
        quint32 nextTileId = 10000001;
        for (const QString& name : rmIdx) {
            if (name.isEmpty()) { p.rooms.appendEmptySlot(); continue; }
            reportLoad(QStringLiteral("rooms\\") + name);
            const QDir rdir(dir.filePath(name));
            const KvMap kv = parseKvFile(rdir.filePath(QStringLiteral("room.txt")));
            RoomResource rm;
            rm.name = name;
            rm.caption = kvStr(kv, QStringLiteral("caption"));
            rm.width = kvInt(kv, QStringLiteral("width"), 640);
            rm.height = kvInt(kv, QStringLiteral("height"), 480);
            rm.hSnap = kvInt(kv, QStringLiteral("snap_x"), 16);
            rm.vSnap = kvInt(kv, QStringLiteral("snap_y"), 16);
            rm.isometric = kvBool(kv, QStringLiteral("isometric"), false);
            rm.speed = kvInt(kv, QStringLiteral("roomspeed"), 30);
            rm.persistent = kvBool(kv, QStringLiteral("roompersistent"), false);
            rm.bgColor = kvUInt(kv, QStringLiteral("bg_color"), 0xC0C0C0u);
            rm.showBgColor = kvBool(kv, QStringLiteral("clear_screen"), true);
            rm.clearViewBackground = kvBool(kv, QStringLiteral("clear_view"), true);
            rm.creationCode = readTextFile(rdir.filePath(QStringLiteral("code.gml")));

            for (int i = 0; i < 8; ++i) {
                auto& bg = rm.backgrounds[i];
                const QString n = QString::number(i);
                bg.visible = kvBool(kv, QStringLiteral("bg_visible") + n, false);
                bg.foreground = kvBool(kv, QStringLiteral("bg_is_foreground") + n, false);
                bg.bgName = kvStr(kv, QStringLiteral("bg_source") + n);
                bg.x = kvInt(kv, QStringLiteral("bg_xoffset") + n, 0);
                bg.y = kvInt(kv, QStringLiteral("bg_yoffset") + n, 0);
                bg.tileH = kvBool(kv, QStringLiteral("bg_tile_h") + n, true);
                bg.tileV = kvBool(kv, QStringLiteral("bg_tile_v") + n, true);
                bg.hSpeed = kvInt(kv, QStringLiteral("bg_hspeed") + n, 0);
                bg.vSpeed = kvInt(kv, QStringLiteral("bg_vspeed") + n, 0);
                bg.stretch = kvBool(kv, QStringLiteral("bg_stretch") + n, false);
            }

            rm.enableViews = kvBool(kv, QStringLiteral("views_enabled"), false);
            for (int i = 0; i < 8; ++i) {
                auto& v = rm.views[i];
                const QString n = QString::number(i);
                v.visible = kvBool(kv, QStringLiteral("view_visible") + n, false);
                v.xView = kvInt(kv, QStringLiteral("view_xview") + n, 0);
                v.yView = kvInt(kv, QStringLiteral("view_yview") + n, 0);
                v.wView = kvInt(kv, QStringLiteral("view_wview") + n, 640);
                v.hView = kvInt(kv, QStringLiteral("view_hview") + n, 480);
                v.xPort = kvInt(kv, QStringLiteral("view_xport") + n, 0);
                v.yPort = kvInt(kv, QStringLiteral("view_yport") + n, 0);
                v.wPort = kvInt(kv, QStringLiteral("view_wport") + n, 640);
                v.hPort = kvInt(kv, QStringLiteral("view_hport") + n, 480);
                v.hBorder = kvInt(kv, QStringLiteral("view_fol_hbord") + n, 32);
                v.vBorder = kvInt(kv, QStringLiteral("view_fol_vbord") + n, 32);
                v.hSpeed = kvInt(kv, QStringLiteral("view_fol_hspeed") + n, -1);
                v.vSpeed = kvInt(kv, QStringLiteral("view_fol_vspeed") + n, -1);
                v.followObjName = kvStr(kv, QStringLiteral("view_fol_target") + n);
            }

            auto& ms = rm.makerSettings;
            ms.isSet = kvBool(kv, QStringLiteral("remember"), false);
            ms.editorWidth = kvInt(kv, QStringLiteral("editor_width"), 640);
            ms.editorHeight = kvInt(kv, QStringLiteral("editor_height"), 480);
            ms.showGrid = kvBool(kv, QStringLiteral("show_grid"), true);
            ms.showObjects = kvBool(kv, QStringLiteral("show_objects"), true);
            ms.showTiles = kvBool(kv, QStringLiteral("show_tiles"), true);
            ms.showBackgrounds = kvBool(kv, QStringLiteral("show_backgrounds"), true);
            ms.showForegrounds = kvBool(kv, QStringLiteral("show_foregrounds"), true);
            ms.showViews = kvBool(kv, QStringLiteral("show_views"), false);
            ms.deleteUnderlyingObjects = kvBool(kv, QStringLiteral("delete_underlying_objects"), false);
            ms.deleteUnderlyingTiles = kvBool(kv, QStringLiteral("delete_underlying_tiles"), false);
            ms.currentTab = kvInt(kv, QStringLiteral("tab"), 0);
            ms.scrollX = kvInt(kv, QStringLiteral("editor_x"), 0);
            ms.scrollY = kvInt(kv, QStringLiteral("editor_y"), 0);

            // Instances: objName,x,y,HEXHASH,locked,scaleX,scaleY,colour,rotation,hasCode
            // Exact match to gm82save/src/load.rs: HEXHASH is the instance's persistent symbolic name
            // (used for <HEXHASH>.gml and <roomName>_<HEXHASH> constants), while runtime inst.id is
            // assigned sequentially from 100001+ so it never overflows signed 32-bit int in GM 8.x runtime!
            QSet<QString> usedRoomHashes;
            for (const QString& line : splitLines(readTextFile(rdir.filePath(QStringLiteral("instances.txt"))))) {
                const QStringList cols = line.split(QLatin1Char(','));
                if (cols.size() < 4) continue;
                RoomInstance inst;
                inst.objName = cols[0].trimmed();
                inst.x = cols[1].toInt();
                inst.y = cols[2].toInt();
                const QString origHexId = cols[3].trimmed();
                QString hexId = origHexId.toUpper();
                if (hexId.isEmpty() || usedRoomHashes.contains(hexId)) {
                    do {
                        hexId = QStringLiteral("%1")
                                    .arg(QRandomGenerator::global()->generate(), 8, 16, QLatin1Char('0'))
                                    .toUpper();
                    } while (usedRoomHashes.contains(hexId));
                }
                usedRoomHashes.insert(hexId);
                inst.id = nextInstId++;
                inst.name = QStringLiteral("inst_%1").arg(hexId);
                if (cols.size() > 4) inst.locked = (cols[4].toInt() != 0);
                if (cols.size() > 5) inst.scaleX = cols[5].toDouble();
                if (cols.size() > 6) inst.scaleY = cols[6].toDouble();
                if (cols.size() > 7) inst.colour = cols[7].toUInt();
                if (cols.size() > 8) inst.rotation = cols[8].toDouble();
                const bool hasCode = (cols.size() > 9) ? (cols[9].toInt() != 0) : !origHexId.isEmpty();
                if (hasCode && !origHexId.isEmpty()) {
                    inst.creationCode = readTextFile(rdir.filePath(origHexId + QStringLiteral(".gml")));
                }
                p.lastInstanceId = qMax(p.lastInstanceId, inst.id);
                rm.instances.append(std::move(inst));
            }

            // Tile layers: layers.txt lists depths; each <depth>.txt has bg,x,y,xo,yo,w,h,locked,sx,sy,col
            for (const QString& depthStr : splitLines(readTextFile(rdir.filePath(QStringLiteral("layers.txt"))))) {
                const QString dtrim = depthStr.trimmed();
                if (dtrim.isEmpty()) continue;
                const int depth = dtrim.toInt();
                for (const QString& line : splitLines(readTextFile(rdir.filePath(dtrim + QStringLiteral(".txt"))))) {
                    const QStringList cols = line.split(QLatin1Char(','));
                    if (cols.size() < 7) continue;
                    RoomTile t;
                    t.bgName = cols[0].trimmed();
                    t.x = cols[1].toInt();
                    t.y = cols[2].toInt();
                    t.xo = cols[3].toInt();
                    t.yo = cols[4].toInt();
                    t.w = cols[5].toInt();
                    t.h = cols[6].toInt();
                    t.depth = depth;
                    t.id = nextTileId++;
                    t.name = QStringLiteral("tile_%1").arg(t.id, 8, 16, QLatin1Char('0')).toUpper();
                    if (cols.size() > 7) t.locked = (cols[7].toInt() != 0);
                    if (cols.size() > 8) t.scaleX = cols[8].toDouble();
                    if (cols.size() > 9) t.scaleY = cols[9].toDouble();
                    if (cols.size() > 10) t.colour = cols[10].toUInt();
                    p.lastTileId = qMax(p.lastTileId, t.id);
                    rm.tiles.append(std::move(t));
                }
            }

            const int slot = p.rooms.append(std::move(rm));
            p.roomOrder.append(slot);
        }
        p.trees.insert(ResourceCategory::Rooms, readTreeYyd(dir.filePath(QStringLiteral("tree.yyd")), QStringLiteral("Rooms")));
    }

    // --- Datafiles (Included Files) ---
    {
        const QDir dir(rootDir.filePath(QStringLiteral("datafiles")));
        for (const QString& name : dfIdx) {
            if (name.isEmpty()) continue;
            reportLoad(QStringLiteral("datafiles\\") + name);
            const KvMap kv = parseKvFile(dir.filePath(name + QStringLiteral(".txt")));
            IncludedFileResource inc;
            inc.name = name;
            inc.origName = name;
            inc.filePath = name;
            inc.store = kvBool(kv, QStringLiteral("store"), true);
            inc.freeData = kvBool(kv, QStringLiteral("free"), false);
            inc.overwrite = kvBool(kv, QStringLiteral("overwrite"), true);
            inc.removeEnd = kvBool(kv, QStringLiteral("remove"), true);
            inc.exportAction = kvInt(kv, QStringLiteral("export"), 1);
            inc.exportDir = kv.contains(QStringLiteral("export_folder"))
                                ? kvStr(kv, QStringLiteral("export_folder"))
                                : kvStr(kv, QStringLiteral("export_dir"));
            inc.data = readBinaryFile(dir.filePath(QStringLiteral("include/") + name));
            inc.size = static_cast<quint32>(inc.data.size());
            inc.configCopyToMask.insert(QStringLiteral("Default"), -1);
            p.includedFiles.append(std::move(inc));
        }
    }

    p.synchronizeTreesAndOrders();
    p.dirty = false;
    p.dirtyState.clearAllClean();
    outProject = std::move(p);
    res.ok = true;
    return res;
}

ProjectIoResult Gm82Backend::save(const QString& path, const Project& project, const ProjectIoOptions& options) {
    ProjectIoResult res;
    res.warnings = project.collectConversionWarnings(ProjectDialect::GM82);

    QFileInfo fi(path);
    const QDir rootDir = fi.dir();
    if (!QDir().mkpath(rootDir.absolutePath())) {
        res.errorMessage = QStringLiteral("Unable to create directory: %1").arg(rootDir.absolutePath());
        return res;
    }

    const ProjectDirtyState& ds = project.dirtyState;
    const bool incremental = options.incremental && !ds.fullSaveRequired;
    const bool writeRoot = !incremental || ds.projectIndexDirty || ds.settingsDirty || !QFile::exists(path);
    const bool writeSettings = !incremental || ds.settingsDirty || ds.gameInfoDirty;
    const bool writeTriggersCat = !incremental || ds.triggersDirty || ds.hasCategoryChanges(ResourceCategory::Triggers);
    const bool writeSoundsCat = !incremental || ds.hasCategoryChanges(ResourceCategory::Sounds);
    const bool writeSpritesCat = !incremental || ds.hasCategoryChanges(ResourceCategory::Sprites);
    const bool writeBackgroundsCat = !incremental || ds.hasCategoryChanges(ResourceCategory::Backgrounds);
    const bool writePathsCat = !incremental || ds.hasCategoryChanges(ResourceCategory::Paths);
    const bool writeScriptsCat = !incremental || ds.hasCategoryChanges(ResourceCategory::Scripts);
    const bool writeFontsCat = !incremental || ds.hasCategoryChanges(ResourceCategory::Fonts);
    const bool writeTimelinesCat = !incremental || ds.hasCategoryChanges(ResourceCategory::Timelines);
    const bool writeObjectsCat = !incremental || ds.hasCategoryChanges(ResourceCategory::Objects);
    const bool writeRoomsCat = !incremental || ds.hasCategoryChanges(ResourceCategory::Rooms);
    const bool writeDatafilesCat = !incremental || ds.includedFilesDirty || ds.hasCategoryChanges(ResourceCategory::IncludedFiles);

    auto shouldWriteRes = [&](ResourceCategory cat, const QString& name) {
        return !incremental || ds.isResourceDirty(cat, name);
    };
    auto countDirtySlots = [&](ResourceCategory cat, const auto& slotList) {
        if (!incremental) return slotList.activeCount();
        int n = 0;
        for (int i = 0; i < slotList.slotCount(); ++i) {
            if (const auto* item = slotList.atSlot(i); item && ds.isResourceDirty(cat, item->name)) ++n;
        }
        return n;
    };

    int totalItems = (writeRoot ? 1 : 0) + (writeSettings ? 1 : 0);
    if (writeTriggersCat) totalItems += (!incremental || ds.triggersDirty) ? project.triggers.activeCount() : countDirtySlots(ResourceCategory::Triggers, project.triggers);
    if (writeSoundsCat) totalItems += countDirtySlots(ResourceCategory::Sounds, project.sounds);
    if (writeSpritesCat) totalItems += countDirtySlots(ResourceCategory::Sprites, project.sprites);
    if (writeBackgroundsCat) totalItems += countDirtySlots(ResourceCategory::Backgrounds, project.backgrounds);
    if (writePathsCat) totalItems += countDirtySlots(ResourceCategory::Paths, project.paths);
    if (writeScriptsCat) totalItems += countDirtySlots(ResourceCategory::Scripts, project.scripts);
    if (writeFontsCat) totalItems += countDirtySlots(ResourceCategory::Fonts, project.fonts);
    if (writeTimelinesCat) totalItems += countDirtySlots(ResourceCategory::Timelines, project.timelines);
    if (writeObjectsCat) totalItems += countDirtySlots(ResourceCategory::Objects, project.objects);
    if (writeRoomsCat) totalItems += countDirtySlots(ResourceCategory::Rooms, project.rooms);
    if (writeDatafilesCat) totalItems += project.includedFiles.size();
    totalItems = qMax(1, totalItems);
    int doneItems = 0;
    auto reportSave = [&](const QString& label) {
        if (!options.onProgress) return;
        const int pct = qBound(0, (doneItems * 100) / totalItems, 100);
        options.onProgress(pct, label);
        ++doneItems;
    };

    // --- Root <Name>.gm82 ---
    if (writeRoot) {
        reportSave(fi.fileName());
        const auto& gs = project.gm8Settings;
        QString out;
        out += QStringLiteral("gm82_version=5\r\n");
        out += QStringLiteral("gameid=%1\r\n\r\n").arg(project.gameId);
        out += QStringLiteral("info_author=%1\r\n").arg(gs.author);
        out += QStringLiteral("info_version=%1\r\n").arg(gs.version);
        out += QStringLiteral("info_information=%1\r\n\r\n").arg(delimitYyd(gs.information));
        out += QStringLiteral("exe_company=%1\r\n").arg(gs.company);
        out += QStringLiteral("exe_product=%1\r\n").arg(gs.product);
        out += QStringLiteral("exe_copyright=%1\r\n").arg(gs.copyright);
        out += QStringLiteral("exe_description=%1\r\n").arg(gs.description);
        out += QStringLiteral("exe_version=%1.%2.%3.%4\r\n\r\n")
                   .arg(gs.versionMajor).arg(gs.versionMinor).arg(gs.versionRelease).arg(gs.versionBuild);
        out += QStringLiteral("has_backgrounds=%1\r\n").arg(project.backgrounds.activeCount() > 0 ? 1 : 0);
        out += QStringLiteral("has_datafiles=%1\r\n").arg(project.includedFiles.isEmpty() ? 0 : 1);
        out += QStringLiteral("has_fonts=%1\r\n").arg(project.fonts.activeCount() > 0 ? 1 : 0);
        out += QStringLiteral("has_objects=%1\r\n").arg(project.objects.activeCount() > 0 ? 1 : 0);
        out += QStringLiteral("has_paths=%1\r\n").arg(project.paths.activeCount() > 0 ? 1 : 0);
        out += QStringLiteral("has_scripts=%1\r\n").arg(project.scripts.activeCount() > 0 ? 1 : 0);
        out += QStringLiteral("has_sounds=%1\r\n").arg(project.sounds.activeCount() > 0 ? 1 : 0);
        out += QStringLiteral("has_sprites=%1\r\n").arg(project.sprites.activeCount() > 0 ? 1 : 0);
        out += QStringLiteral("has_timelines=%1\r\n").arg(project.timelines.activeCount() > 0 ? 1 : 0);
        out += QStringLiteral("has_triggers=%1\r\n").arg(project.triggers.activeCount() > 0 ? 1 : 0);
        if (!writeTextFile(path, out)) {
            res.errorMessage = QStringLiteral("Failed writing %1").arg(path);
            return res;
        }
    }

    // --- settings/ ---
    if (writeSettings) {
        reportSave(QStringLiteral("settings"));
        const QDir sdir(rootDir.filePath(QStringLiteral("settings")));
        const auto& gs = project.gm8Settings;
        QString s;
        s += QStringLiteral("fullscreen=%1\r\n").arg(gs.fullscreen ? 1 : 0);
        s += QStringLiteral("interpolate_pixels=%1\r\n").arg(gs.interpolatePixels ? 1 : 0);
        s += QStringLiteral("dont_draw_border=%1\r\n").arg(gs.dontDrawBorder ? 1 : 0);
        s += QStringLiteral("display_cursor=%1\r\n").arg(gs.displayCursor ? 1 : 0);
        s += QStringLiteral("scaling=%1\r\n").arg(gs.scaling);
        s += QStringLiteral("allow_resize=%1\r\n").arg(gs.allowResize ? 1 : 0);
        s += QStringLiteral("window_on_top=%1\r\n").arg(gs.alwaysOnTop ? 1 : 0);
        s += QStringLiteral("clear_color=%1\r\n").arg(gs.clearColor);
        s += QStringLiteral("set_resolution=%1\r\n").arg(gs.setResolution ? 1 : 0);
        s += QStringLiteral("color_depth=%1\r\n").arg(gs.colorDepth);
        s += QStringLiteral("resolution=%1\r\n").arg(gs.resolution);
        s += QStringLiteral("frequency=%1\r\n").arg(gs.frequency);
        s += QStringLiteral("dont_show_buttons=%1\r\n").arg(gs.dontShowButtons ? 1 : 0);
        s += QStringLiteral("vsync=%1\r\n").arg(gs.vsync ? 1 : 0);
        s += QStringLiteral("swap_creation_events=%1\r\n").arg(gs.swapCreationEvents ? 1 : 0);
        s += QStringLiteral("disable_screensaver=%1\r\n").arg(gs.disableScreensaver ? 1 : 0);
        s += QStringLiteral("f4_fullscreen_toggle=%1\r\n").arg(gs.f4FullscreenToggle ? 1 : 0);
        s += QStringLiteral("f1_help_menu=%1\r\n").arg(gs.f1HelpMenu ? 1 : 0);
        s += QStringLiteral("esc_close_game=%1\r\n").arg(gs.escCloseGame ? 1 : 0);
        s += QStringLiteral("f5_save_f6_load=%1\r\n").arg(gs.f5SaveF6Load ? 1 : 0);
        s += QStringLiteral("f9_screenshot=%1\r\n").arg(gs.f9Screenshot ? 1 : 0);
        s += QStringLiteral("treat_close_as_esc=%1\r\n").arg(gs.treatCloseAsEsc ? 1 : 0);
        s += QStringLiteral("priority=%1\r\n").arg(gs.priority);
        s += QStringLiteral("freeze_on_lose_focus=%1\r\n").arg(gs.freezeOnLoseFocus ? 1 : 0);
        s += QStringLiteral("custom_loader=%1\r\n").arg(gs.customLoadImage ? 1 : 0);
        s += QStringLiteral("custom_bar=%1\r\n").arg(gs.loadingBarMode);
        s += QStringLiteral("bar_has_bg=%1\r\n").arg(gs.loadingBarBackPng.isEmpty() ? 0 : 1);
        s += QStringLiteral("bar_has_fg=%1\r\n").arg(gs.loadingBarFrontPng.isEmpty() ? 0 : 1);
        s += QStringLiteral("transparent=%1\r\n").arg(gs.loadTransparent ? 1 : 0);
        s += QStringLiteral("translucency=%1\r\n").arg(gs.loadAlpha);
        s += QStringLiteral("scale_progress_bar=%1\r\n").arg(gs.scaleProgressBar ? 1 : 0);
        s += QStringLiteral("show_error_messages=%1\r\n").arg(gs.showErrorMessages ? 1 : 0);
        s += QStringLiteral("log_errors=%1\r\n").arg(gs.logErrors ? 1 : 0);
        s += QStringLiteral("always_abort=%1\r\n").arg(gs.alwaysAbort ? 1 : 0);
        s += QStringLiteral("zero_uninitialized_vars=%1\r\n").arg(gs.zeroUninitializedVars ? 1 : 0);
        s += QStringLiteral("error_on_uninitialized_args=%1\r\n").arg(gs.errorOnUninitializedArgs ? 1 : 0);
        writeTextFile(sdir.filePath(QStringLiteral("settings.txt")), s);

        if (!gs.iconBytes.isEmpty()) writeBinaryFile(sdir.filePath(QStringLiteral("icon.ico")), gs.iconBytes);
        if (gs.customLoadImage && !gs.loadImageBytes.isEmpty()) {
            writeBinaryFile(sdir.filePath(QStringLiteral("loader.bmp")), normalizeToBmpBytes(gs.loadImageBytes));
        }
        if (gs.loadingBarMode == 2) {
            if (!gs.loadingBarBackPng.isEmpty()) {
                writeBinaryFile(sdir.filePath(QStringLiteral("back.bmp")), normalizeToBmpBytes(gs.loadingBarBackPng));
            }
            if (!gs.loadingBarFrontPng.isEmpty()) {
                writeBinaryFile(sdir.filePath(QStringLiteral("front.bmp")), normalizeToBmpBytes(gs.loadingBarFrontPng));
            }
        }

        QString constTxt;
        for (const auto& m : project.macros) {
            constTxt += QStringLiteral("%1=%2\r\n").arg(m.name, m.value);
        }
        writeTextFile(sdir.filePath(QStringLiteral("constants.txt")), constTxt);

        QStringList exts = project.gm8ExtensionPackages;
        if (exts.isEmpty()) {
            for (const auto& e : project.gmsExtensions) exts.append(e.name);
        }
        writeTextFile(sdir.filePath(QStringLiteral("extensions.txt")), exts.join(QStringLiteral("\r\n")) + (exts.isEmpty() ? QString() : QStringLiteral("\r\n")));

        const auto& gi = project.gameInfo;
        QString giTxt;
        giTxt += QStringLiteral("color=%1\r\n").arg(gi.bgColor);
        giTxt += QStringLiteral("new_window=%1\r\n").arg(gi.newWindow ? 1 : 0);
        giTxt += QStringLiteral("caption=%1\r\n").arg(gi.caption);
        giTxt += QStringLiteral("left=%1\r\n").arg(gi.left);
        giTxt += QStringLiteral("top=%1\r\n").arg(gi.top);
        giTxt += QStringLiteral("width=%1\r\n").arg(gi.width);
        giTxt += QStringLiteral("height=%1\r\n").arg(gi.height);
        giTxt += QStringLiteral("border=%1\r\n").arg(gi.border ? 1 : 0);
        giTxt += QStringLiteral("resizable=%1\r\n").arg(gi.resizable ? 1 : 0);
        giTxt += QStringLiteral("window_on_top=%1\r\n").arg(gi.onTop ? 1 : 0);
        giTxt += QStringLiteral("freeze_game=%1\r\n").arg(gi.freezeGame ? 1 : 0);
        writeTextFile(sdir.filePath(QStringLiteral("game_information.txt")), giTxt);
        writeTextFile(sdir.filePath(QStringLiteral("game_information.rtf")), gi.rtfText);
    }

    // --- triggers/ ---
    if (writeTriggersCat) {
        const QDir dir(rootDir.filePath(QStringLiteral("triggers")));
        QStringList idx;
        for (int i = 0; i < project.triggers.slotCount(); ++i) {
            if (const auto* t = project.triggers.atSlot(i)) {
                idx.append(t->name);
                if (!incremental || ds.triggersDirty || ds.isResourceDirty(ResourceCategory::Triggers, t->name)) {
                    reportSave(QStringLiteral("triggers\\") + t->name);
                    QString txt = QStringLiteral("constant=%1\r\nkind=%2\r\n").arg(t->constantName).arg(t->momentKind);
                    writeTextFile(dir.filePath(t->name + QStringLiteral(".txt")), txt);
                    writeTextFile(dir.filePath(t->name + QStringLiteral(".gml")), t->condition + QStringLiteral("\r\n"));
                }
            } else {
                idx.append(QString());
            }
        }
        if (incremental) {
            for (const QString& del : ds.deletedResources.value(ResourceCategory::Triggers)) {
                if (project.triggers.findByName(del)) continue;
                QFile::remove(dir.filePath(del + QStringLiteral(".txt")));
                QFile::remove(dir.filePath(del + QStringLiteral(".gml")));
            }
        }
        writeIndexYyd(dir.filePath(QStringLiteral("index.yyd")), idx);
    }

    // --- sounds/ ---
    if (writeSoundsCat) {
        const QDir dir(rootDir.filePath(QStringLiteral("sounds")));
        QStringList idx;
        for (int i = 0; i < project.sounds.slotCount(); ++i) {
            if (const auto* s = project.sounds.atSlot(i)) {
                idx.append(s->name);
                if (!shouldWriteRes(ResourceCategory::Sounds, s->name)) continue;
                reportSave(QStringLiteral("sounds\\") + s->name);
                QString txt;
                txt += QStringLiteral("extension=%1\r\n").arg(s->extension);
                txt += QStringLiteral("exists=%1\r\n").arg(s->data.isEmpty() ? 0 : 1);
                txt += QStringLiteral("source=%1\r\n").arg(s->origName.isEmpty() ? (s->name + s->extension) : s->origName);
                txt += QStringLiteral("kind=%1\r\n").arg(s->kind);
                txt += QStringLiteral("effects=%1\r\n").arg(s->effects);
                txt += QStringLiteral("volume=%1\r\n").arg(s->volume);
                txt += QStringLiteral("pan=%1\r\n").arg(s->pan);
                txt += QStringLiteral("preload=%1\r\n").arg(s->preload ? 1 : 0);
                writeTextFile(dir.filePath(s->name + QStringLiteral(".txt")), txt);
                if (!s->data.isEmpty()) {
                    writeBinaryFile(dir.filePath(s->name + s->extension), s->data);
                }
            } else {
                idx.append(QString());
            }
        }
        if (incremental) {
            static const char* kAudioExts[] = {".wav", ".ogg", ".mp3", ".mid", ".midi"};
            for (const QString& del : ds.deletedResources.value(ResourceCategory::Sounds)) {
                if (project.sounds.findByName(del)) continue;
                QFile::remove(dir.filePath(del + QStringLiteral(".txt")));
                for (const char* ae : kAudioExts) QFile::remove(dir.filePath(del + QLatin1String(ae)));
            }
        }
        writeIndexYyd(dir.filePath(QStringLiteral("index.yyd")), idx);
        writeTreeYyd(dir.filePath(QStringLiteral("tree.yyd")), project.findCategoryTree(ResourceCategory::Sounds));
    }

    // --- sprites/ ---
    if (writeSpritesCat) {
        const QDir dir(rootDir.filePath(QStringLiteral("sprites")));
        QStringList idx;
        for (int i = 0; i < project.sprites.slotCount(); ++i) {
            if (const auto* s = project.sprites.atSlot(i)) {
                idx.append(s->name);
                if (!shouldWriteRes(ResourceCategory::Sprites, s->name)) continue;
                reportSave(QStringLiteral("sprites\\") + s->name);
                const QDir sdir(dir.filePath(s->name));
                QDir().mkpath(sdir.absolutePath());
                QString txt;
                txt += QStringLiteral("frames=%1\r\n").arg(s->frames.size());
                txt += QStringLiteral("origin_x=%1\r\n").arg(s->originX);
                txt += QStringLiteral("origin_y=%1\r\n").arg(s->originY);
                txt += QStringLiteral("collision_shape=%1\r\n").arg(s->colKind);
                txt += QStringLiteral("alpha_tolerance=%1\r\n").arg(s->alphaTolerance);
                txt += QStringLiteral("per_frame_colliders=%1\r\n").arg(s->separateMasks ? 1 : 0);
                txt += QStringLiteral("bbox_type=%1\r\n").arg(s->bboxMode);
                txt += QStringLiteral("bbox_left=%1\r\n").arg(s->bboxLeft);
                txt += QStringLiteral("bbox_top=%1\r\n").arg(s->bboxTop);
                txt += QStringLiteral("bbox_right=%1\r\n").arg(s->bboxRight);
                txt += QStringLiteral("bbox_bottom=%1\r\n").arg(s->bboxBottom);
                writeTextFile(sdir.filePath(QStringLiteral("sprite.txt")), txt);
                for (int fi = 0; fi < s->frames.size(); ++fi) {
                    s->frames[fi].save(sdir.filePath(QStringLiteral("%1.png").arg(fi)), "PNG");
                }
                for (int staleIdx = s->frames.size(); ; ++staleIdx) {
                    const QString sp = sdir.filePath(QStringLiteral("%1.png").arg(staleIdx));
                    if (!QFile::exists(sp)) break;
                    QFile::remove(sp);
                }
            } else {
                idx.append(QString());
            }
        }
        if (incremental) {
            for (const QString& del : ds.deletedResources.value(ResourceCategory::Sprites)) {
                if (project.sprites.findByName(del)) continue;
                QDir(dir.filePath(del)).removeRecursively();
            }
        }
        writeIndexYyd(dir.filePath(QStringLiteral("index.yyd")), idx);
        writeTreeYyd(dir.filePath(QStringLiteral("tree.yyd")), project.findCategoryTree(ResourceCategory::Sprites));
    }

    // --- backgrounds/ ---
    if (writeBackgroundsCat) {
        const QDir dir(rootDir.filePath(QStringLiteral("backgrounds")));
        QStringList idx;
        for (int i = 0; i < project.backgrounds.slotCount(); ++i) {
            if (const auto* bg = project.backgrounds.atSlot(i)) {
                idx.append(bg->name);
                if (!shouldWriteRes(ResourceCategory::Backgrounds, bg->name)) continue;
                reportSave(QStringLiteral("backgrounds\\") + bg->name);
                QString txt;
                txt += QStringLiteral("exists=%1\r\n").arg(bg->image.isNull() ? 0 : 1);
                txt += QStringLiteral("tileset=%1\r\n").arg(bg->isTileset ? 1 : 0);
                txt += QStringLiteral("tile_width=%1\r\n").arg(bg->tileWidth);
                txt += QStringLiteral("tile_height=%1\r\n").arg(bg->tileHeight);
                txt += QStringLiteral("tile_hoffset=%1\r\n").arg(bg->tileHOffset);
                txt += QStringLiteral("tile_voffset=%1\r\n").arg(bg->tileVOffset);
                txt += QStringLiteral("tile_hsep=%1\r\n").arg(bg->tileHSep);
                txt += QStringLiteral("tile_vsep=%1\r\n").arg(bg->tileVSep);
                writeTextFile(dir.filePath(bg->name + QStringLiteral(".txt")), txt);
                if (!bg->image.isNull()) {
                    QDir().mkpath(dir.absolutePath());
                    bg->image.save(dir.filePath(bg->name + QStringLiteral(".png")), "PNG");
                }
            } else {
                idx.append(QString());
            }
        }
        if (incremental) {
            for (const QString& del : ds.deletedResources.value(ResourceCategory::Backgrounds)) {
                if (project.backgrounds.findByName(del)) continue;
                QFile::remove(dir.filePath(del + QStringLiteral(".txt")));
                QFile::remove(dir.filePath(del + QStringLiteral(".png")));
            }
        }
        writeIndexYyd(dir.filePath(QStringLiteral("index.yyd")), idx);
        writeTreeYyd(dir.filePath(QStringLiteral("tree.yyd")), project.findCategoryTree(ResourceCategory::Backgrounds));
    }

    // --- paths/ ---
    if (writePathsCat) {
        const QDir dir(rootDir.filePath(QStringLiteral("paths")));
        QStringList idx;
        for (int i = 0; i < project.paths.slotCount(); ++i) {
            if (const auto* pt = project.paths.atSlot(i)) {
                idx.append(pt->name);
                if (!shouldWriteRes(ResourceCategory::Paths, pt->name)) continue;
                reportSave(QStringLiteral("paths\\") + pt->name);
                const QDir pdir(dir.filePath(pt->name));
                QString txt;
                txt += QStringLiteral("connection=%1\r\n").arg(pt->kind);
                txt += QStringLiteral("closed=%1\r\n").arg(pt->closed ? 1 : 0);
                txt += QStringLiteral("precision=%1\r\n").arg(pt->precision);
                txt += QStringLiteral("background=%1\r\n").arg(pt->backRoomName);
                txt += QStringLiteral("snap_x=%1\r\n").arg(pt->hSnap);
                txt += QStringLiteral("snap_y=%1\r\n").arg(pt->vSnap);
                writeTextFile(pdir.filePath(QStringLiteral("path.txt")), txt);

                QString pts;
                for (const auto& pp : pt->points) {
                    pts += QStringLiteral("%1,%2,%3\r\n").arg(pp.x).arg(pp.y).arg(pp.speed);
                }
                writeTextFile(pdir.filePath(QStringLiteral("points.txt")), pts);
            } else {
                idx.append(QString());
            }
        }
        if (incremental) {
            for (const QString& del : ds.deletedResources.value(ResourceCategory::Paths)) {
                if (project.paths.findByName(del)) continue;
                QDir(dir.filePath(del)).removeRecursively();
            }
        }
        writeIndexYyd(dir.filePath(QStringLiteral("index.yyd")), idx);
        writeTreeYyd(dir.filePath(QStringLiteral("tree.yyd")), project.findCategoryTree(ResourceCategory::Paths));
    }

    // --- scripts/ ---
    if (writeScriptsCat) {
        const QDir dir(rootDir.filePath(QStringLiteral("scripts")));
        QStringList idx;
        for (int i = 0; i < project.scripts.slotCount(); ++i) {
            if (const auto* sc = project.scripts.atSlot(i)) {
                idx.append(sc->name);
                if (!shouldWriteRes(ResourceCategory::Scripts, sc->name)) continue;
                reportSave(QStringLiteral("scripts\\") + sc->name);
                writeTextFile(dir.filePath(sc->name + QStringLiteral(".gml")), sc->code);
            } else {
                idx.append(QString());
            }
        }
        if (incremental) {
            for (const QString& del : ds.deletedResources.value(ResourceCategory::Scripts)) {
                if (!project.scripts.findByName(del)) QFile::remove(dir.filePath(del + QStringLiteral(".gml")));
            }
        }
        writeIndexYyd(dir.filePath(QStringLiteral("index.yyd")), idx);
        writeTreeYyd(dir.filePath(QStringLiteral("tree.yyd")), project.findCategoryTree(ResourceCategory::Scripts));
    }

    // --- fonts/ ---
    if (writeFontsCat) {
        const QDir dir(rootDir.filePath(QStringLiteral("fonts")));
        QStringList idx;
        for (int i = 0; i < project.fonts.slotCount(); ++i) {
            if (const auto* f = project.fonts.atSlot(i)) {
                idx.append(f->name);
                if (!shouldWriteRes(ResourceCategory::Fonts, f->name)) continue;
                reportSave(QStringLiteral("fonts\\") + f->name);
                const int rStart = f->ranges.isEmpty() ? 32 : f->ranges.first().start;
                const int rEnd = f->ranges.isEmpty() ? 127 : f->ranges.first().end;
                QString txt;
                txt += QStringLiteral("name=%1\r\n").arg(f->fontName);
                txt += QStringLiteral("size=%1\r\n").arg(f->size);
                txt += QStringLiteral("bold=%1\r\n").arg(f->bold ? 1 : 0);
                txt += QStringLiteral("italic=%1\r\n").arg(f->italic ? 1 : 0);
                txt += QStringLiteral("charset=%1\r\n").arg(f->charset);
                txt += QStringLiteral("aa_level=%1\r\n").arg(f->aa);
                txt += QStringLiteral("range_start=%1\r\n").arg(rStart);
                txt += QStringLiteral("range_end=%1\r\n").arg(rEnd);
                writeTextFile(dir.filePath(f->name + QStringLiteral(".txt")), txt);
            } else {
                idx.append(QString());
            }
        }
        if (incremental) {
            for (const QString& del : ds.deletedResources.value(ResourceCategory::Fonts)) {
                if (!project.fonts.findByName(del)) QFile::remove(dir.filePath(del + QStringLiteral(".txt")));
            }
        }
        writeIndexYyd(dir.filePath(QStringLiteral("index.yyd")), idx);
        writeTreeYyd(dir.filePath(QStringLiteral("tree.yyd")), project.findCategoryTree(ResourceCategory::Fonts));
    }

    // --- timelines/ ---
    if (writeTimelinesCat) {
        const QDir dir(rootDir.filePath(QStringLiteral("timelines")));
        QStringList idx;
        for (int i = 0; i < project.timelines.slotCount(); ++i) {
            if (const auto* tl = project.timelines.atSlot(i)) {
                idx.append(tl->name);
                if (!shouldWriteRes(ResourceCategory::Timelines, tl->name)) continue;
                reportSave(QStringLiteral("timelines\\") + tl->name);
                QString gml;
                for (const auto& m : tl->moments) {
                    gml += QStringLiteral("#define %1\r\n").arg(m.step);
                    gml += serializeYydActions(m.actions);
                }
                writeTextFile(dir.filePath(tl->name + QStringLiteral(".gml")), gml);
            } else {
                idx.append(QString());
            }
        }
        if (incremental) {
            for (const QString& del : ds.deletedResources.value(ResourceCategory::Timelines)) {
                if (!project.timelines.findByName(del)) QFile::remove(dir.filePath(del + QStringLiteral(".gml")));
            }
        }
        writeIndexYyd(dir.filePath(QStringLiteral("index.yyd")), idx);
        writeTreeYyd(dir.filePath(QStringLiteral("tree.yyd")), project.findCategoryTree(ResourceCategory::Timelines));
    }

    // --- objects/ ---
    if (writeObjectsCat) {
        const QDir dir(rootDir.filePath(QStringLiteral("objects")));
        QStringList idx;
        for (int i = 0; i < project.objects.slotCount(); ++i) {
            if (const auto* obj = project.objects.atSlot(i)) {
                idx.append(obj->name);
                if (!shouldWriteRes(ResourceCategory::Objects, obj->name)) continue;
                reportSave(QStringLiteral("objects\\") + obj->name);
                QString txt;
                txt += QStringLiteral("sprite=%1\r\n").arg(obj->spriteName);
                txt += QStringLiteral("visible=%1\r\n").arg(obj->visible ? 1 : 0);
                txt += QStringLiteral("solid=%1\r\n").arg(obj->solid ? 1 : 0);
                txt += QStringLiteral("persistent=%1\r\n").arg(obj->persistent ? 1 : 0);
                txt += QStringLiteral("depth=%1\r\n").arg(obj->depth);
                txt += QStringLiteral("parent=%1\r\n").arg(obj->parentName);
                txt += QStringLiteral("mask=%1\r\n").arg(obj->maskName);
                writeTextFile(dir.filePath(obj->name + QStringLiteral(".txt")), txt);

                QString gml;
                for (const auto& ev : obj->events) {
                    gml += QStringLiteral("#define %1\r\n").arg(formatEventHeader(ev));
                    gml += serializeYydActions(ev.actions);
                }
                writeTextFile(dir.filePath(obj->name + QStringLiteral(".gml")), gml);
            } else {
                idx.append(QString());
            }
        }
        if (incremental) {
            for (const QString& del : ds.deletedResources.value(ResourceCategory::Objects)) {
                if (project.objects.findByName(del)) continue;
                QFile::remove(dir.filePath(del + QStringLiteral(".txt")));
                QFile::remove(dir.filePath(del + QStringLiteral(".gml")));
            }
        }
        writeIndexYyd(dir.filePath(QStringLiteral("index.yyd")), idx);
        writeTreeYyd(dir.filePath(QStringLiteral("tree.yyd")), project.findCategoryTree(ResourceCategory::Objects));
    }

    // --- rooms/ ---
    if (writeRoomsCat) {
        const QDir dir(rootDir.filePath(QStringLiteral("rooms")));
        QStringList idx;
        for (int i = 0; i < project.rooms.slotCount(); ++i) {
            if (const auto* rm = project.rooms.atSlot(i)) {
                idx.append(rm->name);
                if (!shouldWriteRes(ResourceCategory::Rooms, rm->name)) continue;
                reportSave(QStringLiteral("rooms\\") + rm->name);
                const QDir rdir(dir.filePath(rm->name));
                QString txt;
                txt += QStringLiteral("caption=%1\r\n").arg(rm->caption);
                txt += QStringLiteral("width=%1\r\n").arg(rm->width);
                txt += QStringLiteral("height=%1\r\n").arg(rm->height);
                txt += QStringLiteral("snap_x=%1\r\n").arg(rm->hSnap);
                txt += QStringLiteral("snap_y=%1\r\n").arg(rm->vSnap);
                txt += QStringLiteral("isometric=%1\r\n").arg(rm->isometric ? 1 : 0);
                txt += QStringLiteral("roomspeed=%1\r\n").arg(rm->speed);
                txt += QStringLiteral("roompersistent=%1\r\n").arg(rm->persistent ? 1 : 0);
                txt += QStringLiteral("bg_color=%1\r\n").arg(rm->bgColor);
                txt += QStringLiteral("clear_screen=%1\r\n").arg(rm->showBgColor ? 1 : 0);
                txt += QStringLiteral("clear_view=%1\r\n\r\n").arg(rm->clearViewBackground ? 1 : 0);

                for (int bi = 0; bi < 8; ++bi) {
                    const auto& bg = rm->backgrounds[bi];
                    const QString n = QString::number(bi);
                    txt += QStringLiteral("bg_visible%1=%2\r\n").arg(n).arg(bg.visible ? 1 : 0);
                    txt += QStringLiteral("bg_is_foreground%1=%2\r\n").arg(n).arg(bg.foreground ? 1 : 0);
                    txt += QStringLiteral("bg_source%1=%2\r\n").arg(n, bg.bgName);
                    txt += QStringLiteral("bg_xoffset%1=%2\r\n").arg(n).arg(bg.x);
                    txt += QStringLiteral("bg_yoffset%1=%2\r\n").arg(n).arg(bg.y);
                    txt += QStringLiteral("bg_tile_h%1=%2\r\n").arg(n).arg(bg.tileH ? 1 : 0);
                    txt += QStringLiteral("bg_tile_v%1=%2\r\n").arg(n).arg(bg.tileV ? 1 : 0);
                    txt += QStringLiteral("bg_hspeed%1=%2\r\n").arg(n).arg(bg.hSpeed);
                    txt += QStringLiteral("bg_vspeed%1=%2\r\n").arg(n).arg(bg.vSpeed);
                    txt += QStringLiteral("bg_stretch%1=%2\r\n").arg(n).arg(bg.stretch ? 1 : 0);
                }

                txt += QStringLiteral("\r\nviews_enabled=%1\r\n").arg(rm->enableViews ? 1 : 0);
                for (int vi = 0; vi < 8; ++vi) {
                    const auto& v = rm->views[vi];
                    const QString n = QString::number(vi);
                    txt += QStringLiteral("view_visible%1=%2\r\n").arg(n).arg(v.visible ? 1 : 0);
                    txt += QStringLiteral("view_xview%1=%2\r\n").arg(n).arg(v.xView);
                    txt += QStringLiteral("view_yview%1=%2\r\n").arg(n).arg(v.yView);
                    txt += QStringLiteral("view_wview%1=%2\r\n").arg(n).arg(v.wView);
                    txt += QStringLiteral("view_hview%1=%2\r\n").arg(n).arg(v.hView);
                    txt += QStringLiteral("view_xport%1=%2\r\n").arg(n).arg(v.xPort);
                    txt += QStringLiteral("view_yport%1=%2\r\n").arg(n).arg(v.yPort);
                    txt += QStringLiteral("view_wport%1=%2\r\n").arg(n).arg(v.wPort);
                    txt += QStringLiteral("view_hport%1=%2\r\n").arg(n).arg(v.hPort);
                    txt += QStringLiteral("view_fol_hbord%1=%2\r\n").arg(n).arg(v.hBorder);
                    txt += QStringLiteral("view_fol_vbord%1=%2\r\n").arg(n).arg(v.vBorder);
                    txt += QStringLiteral("view_fol_hspeed%1=%2\r\n").arg(n).arg(v.hSpeed);
                    txt += QStringLiteral("view_fol_vspeed%1=%2\r\n").arg(n).arg(v.vSpeed);
                    txt += QStringLiteral("view_fol_target%1=%2\r\n").arg(n, v.followObjName);
                }

                const auto& ms = rm->makerSettings;
                txt += QStringLiteral("\r\nremember=%1\r\n").arg(ms.isSet ? 1 : 0);
                txt += QStringLiteral("editor_width=%1\r\n").arg(ms.editorWidth);
                txt += QStringLiteral("editor_height=%1\r\n").arg(ms.editorHeight);
                txt += QStringLiteral("show_grid=%1\r\n").arg(ms.showGrid ? 1 : 0);
                txt += QStringLiteral("show_objects=%1\r\n").arg(ms.showObjects ? 1 : 0);
                txt += QStringLiteral("show_tiles=%1\r\n").arg(ms.showTiles ? 1 : 0);
                txt += QStringLiteral("show_backgrounds=%1\r\n").arg(ms.showBackgrounds ? 1 : 0);
                txt += QStringLiteral("show_foregrounds=%1\r\n").arg(ms.showForegrounds ? 1 : 0);
                txt += QStringLiteral("show_views=%1\r\n").arg(ms.showViews ? 1 : 0);
                txt += QStringLiteral("delete_underlying_objects=%1\r\n").arg(ms.deleteUnderlyingObjects ? 1 : 0);
                txt += QStringLiteral("delete_underlying_tiles=%1\r\n").arg(ms.deleteUnderlyingTiles ? 1 : 0);
                txt += QStringLiteral("tab=%1\r\n").arg(ms.currentTab);
                txt += QStringLiteral("editor_x=%1\r\n").arg(ms.scrollX);
                txt += QStringLiteral("editor_y=%1\r\n").arg(ms.scrollY);
                writeTextFile(rdir.filePath(QStringLiteral("room.txt")), txt);

                if (!rm->creationCode.isEmpty()) {
                    writeTextFile(rdir.filePath(QStringLiteral("code.gml")), rm->creationCode);
                }

                QString instTxt;
                for (const auto& inst : rm->instances) {
                    QString hexId = inst.name;
                    if (hexId.startsWith(QStringLiteral("inst_"), Qt::CaseInsensitive)) {
                        hexId = hexId.mid(5);
                    }
                    if (hexId.isEmpty()) {
                        hexId = QStringLiteral("%1").arg(inst.id, 8, 16, QLatin1Char('0')).toUpper();
                    }
                    const bool hasCode = !inst.creationCode.isEmpty();
                    instTxt += QStringLiteral("%1,%2,%3,%4,%5,%6,%7,%8,%9,%10\r\n")
                                   .arg(inst.objName)
                                   .arg(inst.x).arg(inst.y)
                                   .arg(hexId)
                                   .arg(inst.locked ? 1 : 0)
                                   .arg(inst.scaleX).arg(inst.scaleY)
                                   .arg(inst.colour)
                                   .arg(inst.rotation)
                                   .arg(hasCode ? 1 : 0);
                    if (hasCode) {
                        writeTextFile(rdir.filePath(hexId + QStringLiteral(".gml")), inst.creationCode);
                    }
                }
                writeTextFile(rdir.filePath(QStringLiteral("instances.txt")), instTxt);

                // Group tiles by depth
                QMap<int, QVector<const RoomTile*>> byDepth;
                for (const auto& t : rm->tiles) {
                    byDepth[t.depth].append(&t);
                }
                QString layersTxt;
                for (auto it = byDepth.constBegin(); it != byDepth.constEnd(); ++it) {
                    layersTxt += QStringLiteral("%1\r\n").arg(it.key());
                    QString dtxt;
                    for (const RoomTile* t : it.value()) {
                        dtxt += QStringLiteral("%1,%2,%3,%4,%5,%6,%7,%8,%9,%10,%11\r\n")
                                    .arg(t->bgName)
                                    .arg(t->x).arg(t->y)
                                    .arg(t->xo).arg(t->yo)
                                    .arg(t->w).arg(t->h)
                                    .arg(t->locked ? 1 : 0)
                                    .arg(t->scaleX).arg(t->scaleY)
                                    .arg(t->colour);
                    }
                    writeTextFile(rdir.filePath(QStringLiteral("%1.txt").arg(it.key())), dtxt);
                }
                writeTextFile(rdir.filePath(QStringLiteral("layers.txt")), layersTxt);
            } else {
                idx.append(QString());
            }
        }
        if (incremental) {
            for (const QString& del : ds.deletedResources.value(ResourceCategory::Rooms)) {
                if (project.rooms.findByName(del)) continue;
                QDir(dir.filePath(del)).removeRecursively();
            }
        }
        writeIndexYyd(dir.filePath(QStringLiteral("index.yyd")), idx);
        writeTreeYyd(dir.filePath(QStringLiteral("tree.yyd")), project.findCategoryTree(ResourceCategory::Rooms));
    }

    // --- datafiles/ ---
    if (writeDatafilesCat) {
        const QDir dir(rootDir.filePath(QStringLiteral("datafiles")));
        QStringList idx;
        for (const auto& inc : project.includedFiles) {
            reportSave(QStringLiteral("datafiles\\") + inc.name);
            idx.append(inc.name);
            QString txt;
            txt += QStringLiteral("store=%1\r\n").arg(inc.store ? 1 : 0);
            txt += QStringLiteral("free=%1\r\n").arg(inc.freeData ? 1 : 0);
            txt += QStringLiteral("overwrite=%1\r\n").arg(inc.overwrite ? 1 : 0);
            txt += QStringLiteral("remove=%1\r\n").arg(inc.removeEnd ? 1 : 0);
            txt += QStringLiteral("export=%1\r\n").arg(inc.exportAction);
            if (inc.exportAction == 3 || !inc.exportDir.isEmpty()) {
                txt += QStringLiteral("export_folder=%1\r\n").arg(inc.exportDir);
            }
            writeTextFile(dir.filePath(inc.name + QStringLiteral(".txt")), txt);
            if (!inc.data.isEmpty()) {
                writeBinaryFile(dir.filePath(QStringLiteral("include/") + inc.name), inc.data);
            }
        }
        if (incremental) {
            for (const QString& del : ds.deletedResources.value(ResourceCategory::IncludedFiles)) {
                bool stillActive = false;
                for (const auto& inc : project.includedFiles) {
                    if (inc.name == del || inc.filePath == del) { stillActive = true; break; }
                }
                if (stillActive) continue;
                QFile::remove(dir.filePath(del + QStringLiteral(".txt")));
                QFile::remove(dir.filePath(QStringLiteral("include/") + del));
            }
        }
        writeIndexYyd(dir.filePath(QStringLiteral("index.yyd")), idx);
    }

    if (options.onProgress) {
        options.onProgress(100, fi.fileName());
    }

    res.ok = true;
    return res;
}

} // namespace gmide
