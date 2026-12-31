#include "ui/code/GmlDictionary.h"
#include "core/Gm8ExtensionManager.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTextStream>
#include <algorithm>

namespace gmide {

namespace {

QString locateDataFile(const QString& fileName) {
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        appDir + QStringLiteral("/resources/data/") + fileName,
        appDir + QStringLiteral("/../Resources/resources/data/") + fileName,
        appDir + QStringLiteral("/../resources/data/") + fileName,
        QDir::currentPath() + QStringLiteral("/resources/data/") + fileName,
    };
    for (const QString& p : candidates) {
        if (QFile::exists(p)) {
            return p;
        }
    }
    return candidates.first();
}

} // namespace

GmlDictionary& GmlDictionary::instance() {
    static GmlDictionary dict;
    return dict;
}

void GmlDictionary::ensureLoaded() {
    if (m_loaded) {
        return;
    }
    m_loaded = true;
    initStaticSets();
    loadFnames(locateDataFile(QStringLiteral("fnames_gm8.txt")), false);
    loadFnames(locateDataFile(QStringLiteral("fnames_gms.txt")), true);
    loadSnippets(locateDataFile(QStringLiteral("snippets.txt")));
}

void GmlDictionary::initStaticSets() {
    m_gmlKeywords = {
        QStringLiteral("if"), QStringLiteral("then"), QStringLiteral("else"),
        QStringLiteral("while"), QStringLiteral("do"), QStringLiteral("until"),
        QStringLiteral("for"), QStringLiteral("repeat"), QStringLiteral("with"),
        QStringLiteral("switch"), QStringLiteral("case"), QStringLiteral("default"),
        QStringLiteral("break"), QStringLiteral("continue"), QStringLiteral("exit"),
        QStringLiteral("return"), QStringLiteral("var"), QStringLiteral("globalvar"),
        QStringLiteral("begin"), QStringLiteral("end"), QStringLiteral("and"),
        QStringLiteral("or"), QStringLiteral("xor"), QStringLiteral("not"),
        QStringLiteral("div"), QStringLiteral("mod"), QStringLiteral("enum"),
    };

    m_glslKeywords = {
        QStringLiteral("attribute"), QStringLiteral("const"), QStringLiteral("uniform"),
        QStringLiteral("varying"), QStringLiteral("break"), QStringLiteral("continue"),
        QStringLiteral("do"), QStringLiteral("for"), QStringLiteral("while"),
        QStringLiteral("if"), QStringLiteral("else"), QStringLiteral("in"),
        QStringLiteral("out"), QStringLiteral("inout"), QStringLiteral("float"),
        QStringLiteral("int"), QStringLiteral("void"), QStringLiteral("bool"),
        QStringLiteral("true"), QStringLiteral("false"), QStringLiteral("lowp"),
        QStringLiteral("mediump"), QStringLiteral("highp"), QStringLiteral("precision"),
        QStringLiteral("invariant"), QStringLiteral("discard"), QStringLiteral("return"),
        QStringLiteral("mat2"), QStringLiteral("mat3"), QStringLiteral("mat4"),
        QStringLiteral("vec2"), QStringLiteral("vec3"), QStringLiteral("vec4"),
        QStringLiteral("ivec2"), QStringLiteral("ivec3"), QStringLiteral("ivec4"),
        QStringLiteral("bvec2"), QStringLiteral("bvec3"), QStringLiteral("bvec4"),
        QStringLiteral("sampler2D"), QStringLiteral("samplerCube"), QStringLiteral("struct"),
    };

    m_glslBuiltIns = {
        QStringLiteral("gl_Position"), QStringLiteral("gl_FragColor"), QStringLiteral("gl_PointSize"),
        QStringLiteral("gl_FragCoord"), QStringLiteral("gl_FrontFacing"), QStringLiteral("gl_PointCoord"),
        QStringLiteral("gm_BaseTexture"), QStringLiteral("gm_Matrices"), QStringLiteral("gm_AlphaTestEnabled"),
        QStringLiteral("gm_AlphaRefValue"), QStringLiteral("gm_FogStart"), QStringLiteral("gm_RcpFogRange"),
        QStringLiteral("gm_PS_FogEnabled"), QStringLiteral("gm_FogColour"),
        QStringLiteral("MATRIX_VIEW"), QStringLiteral("MATRIX_PROJECTION"), QStringLiteral("MATRIX_WORLD"),
        QStringLiteral("MATRIX_WORLD_VIEW"), QStringLiteral("MATRIX_WORLD_VIEW_PROJECTION"),
        QStringLiteral("texture2D"), QStringLiteral("textureCube"), QStringLiteral("mix"),
        QStringLiteral("clamp"), QStringLiteral("step"), QStringLiteral("smoothstep"),
        QStringLiteral("length"), QStringLiteral("distance"), QStringLiteral("dot"),
        QStringLiteral("cross"), QStringLiteral("normalize"), QStringLiteral("reflect"),
        QStringLiteral("refract"), QStringLiteral("sin"), QStringLiteral("cos"),
        QStringLiteral("tan"), QStringLiteral("pow"), QStringLiteral("exp"),
        QStringLiteral("log"), QStringLiteral("sqrt"), QStringLiteral("abs"),
        QStringLiteral("floor"), QStringLiteral("ceil"), QStringLiteral("fract"),
        QStringLiteral("mod"), QStringLiteral("min"), QStringLiteral("max"),
    };

    m_hlslKeywords = {
        QStringLiteral("struct"), QStringLiteral("float"), QStringLiteral("float2"),
        QStringLiteral("float3"), QStringLiteral("float4"), QStringLiteral("float4x4"),
        QStringLiteral("float3x3"), QStringLiteral("int"), QStringLiteral("uint"),
        QStringLiteral("bool"), QStringLiteral("void"), QStringLiteral("static"),
        QStringLiteral("const"), QStringLiteral("uniform"), QStringLiteral("in"),
        QStringLiteral("out"), QStringLiteral("inout"), QStringLiteral("return"),
        QStringLiteral("if"), QStringLiteral("else"), QStringLiteral("for"),
        QStringLiteral("while"), QStringLiteral("do"), QStringLiteral("break"),
        QStringLiteral("continue"), QStringLiteral("discard"), QStringLiteral("sampler2D"),
        QStringLiteral("Texture2D"), QStringLiteral("SamplerState"), QStringLiteral("cbuffer"),
        QStringLiteral("register"), QStringLiteral("true"), QStringLiteral("false"),
    };

    m_hlslBuiltIns = {
        QStringLiteral("tex2D"), QStringLiteral("mul"), QStringLiteral("lerp"),
        QStringLiteral("saturate"), QStringLiteral("clamp"), QStringLiteral("dot"),
        QStringLiteral("cross"), QStringLiteral("normalize"), QStringLiteral("length"),
        QStringLiteral("distance"), QStringLiteral("reflect"), QStringLiteral("sin"),
        QStringLiteral("cos"), QStringLiteral("pow"), QStringLiteral("sqrt"),
        QStringLiteral("abs"), QStringLiteral("floor"), QStringLiteral("ceil"),
        QStringLiteral("frac"), QStringLiteral("min"), QStringLiteral("max"),
        QStringLiteral("gm_BaseTexture"), QStringLiteral("gm_Matrices"),
        QStringLiteral("POSITION"), QStringLiteral("COLOR0"), QStringLiteral("TEXCOORD0"),
        QStringLiteral("SV_Position"), QStringLiteral("SV_Target"),
    };
}

void GmlDictionary::loadFnames(const QString& path, bool isGms) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return;
    }
    DialectData& dst = isGms ? m_gms : m_gm8;
    QTextStream ts(&f);
    while (!ts.atEnd()) {
        QString line = ts.readLine().trimmed();
        if (line.isEmpty() || line.startsWith(QStringLiteral("//"))) {
            continue;
        }
        // Strip trailing obsolete (&), readonly (*), instance/misc (@/$), and constant (#) markers
        bool isConst = false;
        bool isObsolete = false;
        while (!line.isEmpty()) {
            const QChar last = line.back();
            if (last == QLatin1Char('&')) {
                isObsolete = true;
                line.chop(1);
                line = line.trimmed();
            } else if (last == QLatin1Char('*') || last == QLatin1Char('@') || last == QLatin1Char('$')) {
                line.chop(1);
                line = line.trimmed();
            } else if (last == QLatin1Char('#')) {
                isConst = true;
                line.chop(1);
                line = line.trimmed();
            } else {
                break;
            }
        }
        if (line.isEmpty()) {
            continue;
        }

        const int paren = line.indexOf(QLatin1Char('('));
        if (paren > 0) {
            const QString name = line.left(paren).trimmed();
            if (!name.isEmpty()) {
                if (isObsolete) {
                    dst.obsolete.insert(name);
                } else {
                    dst.functions.insert(name);
                    dst.signatures.insert(name, line);
                }
            }
        } else {
            // Strip array brackets if present (e.g. view_xview[0..7])
            const int br = line.indexOf(QLatin1Char('['));
            const QString name = (br > 0) ? line.left(br).trimmed() : line;
            if (name.isEmpty() || m_gmlKeywords.contains(name)) {
                continue;
            }
            if (isObsolete) {
                dst.obsolete.insert(name);
            } else if (isConst) {
                dst.constants.insert(name);
            } else {
                dst.variables.insert(name);
            }
        }
    }
}

void GmlDictionary::loadSnippets(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return;
    }
    m_snippets.clear();
    QTextStream ts(&f);
    while (!ts.atEnd()) {
        const QString line = ts.readLine();
        const int colon = line.indexOf(QLatin1Char(':'));
        if (colon > 0) {
            GmlSnippet sn;
            sn.title = line.left(colon).trimmed();
            sn.rawTemplate = line.mid(colon + 1);
            m_snippets.append(std::move(sn));
        }
    }
}

const QSet<QString>& GmlDictionary::gmlKeywords() const {
    return m_gmlKeywords;
}

const QSet<QString>& GmlDictionary::functions(ProjectDialect dialect) const {
    return (dialect == ProjectDialect::GMS14) ? m_gms.functions : m_gm8.functions;
}

const QSet<QString>& GmlDictionary::builtInVariables(ProjectDialect dialect) const {
    return (dialect == ProjectDialect::GMS14) ? m_gms.variables : m_gm8.variables;
}

const QSet<QString>& GmlDictionary::constants(ProjectDialect dialect) const {
    return (dialect == ProjectDialect::GMS14) ? m_gms.constants : m_gm8.constants;
}

const QSet<QString>& GmlDictionary::obsoleteSymbols(ProjectDialect dialect) const {
    return (dialect == ProjectDialect::GMS14) ? m_gms.obsolete : m_gm8.obsolete;
}

QString GmlDictionary::functionSignature(ProjectDialect dialect, const QString& funcName) const {
    const DialectData& ds = (dialect == ProjectDialect::GMS14) ? m_gms : m_gm8;
    return ds.signatures.value(funcName);
}

const QSet<QString>& GmlDictionary::shaderKeywords(const QString& shaderType) const {
    return shaderType.startsWith(QStringLiteral("HLSL"), Qt::CaseInsensitive)
               ? m_hlslKeywords
               : m_glslKeywords;
}

const QSet<QString>& GmlDictionary::shaderBuiltIns(const QString& shaderType) const {
    return shaderType.startsWith(QStringLiteral("HLSL"), Qt::CaseInsensitive)
               ? m_hlslBuiltIns
               : m_glslBuiltIns;
}

const QVector<GmlSnippet>& GmlDictionary::snippets() const {
    return m_snippets;
}

QStringList GmlDictionary::completionWords(ProjectDialect dialect, const Project* project) const {
    QSet<QString> all = m_gmlKeywords;
    const DialectData& ds = (dialect == ProjectDialect::GMS14) ? m_gms : m_gm8;
    all.unite(ds.functions);
    all.unite(ds.variables);
    all.unite(ds.constants);

    if (project) {
        auto addList = [&](const QStringList& names) {
            for (const QString& n : names) {
                if (!n.isEmpty()) all.insert(n);
            }
        };
        addList(project->sprites.activeNames());
        addList(project->sounds.activeNames());
        addList(project->backgrounds.activeNames());
        addList(project->paths.activeNames());
        for (int i = 0; i < project->scripts.slotCount(); ++i) {
            if (const auto* sc = project->scripts.atSlot(i)) {
                if (!sc->name.isEmpty()) all.insert(sc->name);
                if (sc->code.contains(QStringLiteral("#define"))) {
                    for (const auto& sec : splitScriptDefineTabs(sc->name, sc->code)) {
                        if (!sec.name.isEmpty()) all.insert(sec.name);
                    }
                }
            }
        }
        addList(project->shaders.activeNames());
        addList(project->fonts.activeNames());
        addList(project->timelines.activeNames());
        addList(project->objects.activeNames());
        addList(project->rooms.activeNames());
        for (const auto& m : project->macros) {
            if (!m.name.isEmpty()) all.insert(m.name);
        }
        if (dialect == ProjectDialect::GMS14) {
            const auto enums = collectProjectEnums(project);
            for (auto it = enums.constBegin(); it != enums.constEnd(); ++it) {
                if (!it.key().isEmpty()) all.insert(it.key());
            }
        }
        for (const auto& ext : project->gmsExtensions) {
            for (const auto& ef : ext.files) {
                for (const auto& fn : ef.functions) {
                    if (!fn.name.isEmpty()) all.insert(fn.name);
                }
                for (const auto& c : ef.constants) {
                    if (!c.name.isEmpty()) all.insert(c.name);
                }
            }
        }
        if (!project->gm8ExtensionPackages.isEmpty()) {
            const Gm8ExtensionSymbols syms =
                Gm8ExtensionManager::collectActiveSymbols(project->gm8ExtensionPackages, project->filePath);
            for (const auto& fn : syms.functions) {
                if (!fn.name.isEmpty()) all.insert(fn.name);
            }
            for (const QString& c : syms.constants) {
                if (!c.isEmpty()) all.insert(c);
            }
        }
    }

    QStringList list(all.begin(), all.end());
    list.sort(Qt::CaseInsensitive);
    return list;
}

QStringList GmlDictionary::shaderCompletionWords(const QString& shaderType) const {
    QSet<QString> all = shaderKeywords(shaderType);
    all.unite(shaderBuiltIns(shaderType));
    QStringList list(all.begin(), all.end());
    list.sort(Qt::CaseInsensitive);
    return list;
}

static QString extractScriptDocParams(const QString& scriptName, const QString& code) {
    const QString firstLine = code.section(QLatin1Char('\n'), 0, 0).trimmed();
    if (!firstLine.startsWith(QStringLiteral("///"))) {
        return QStringLiteral("()");
    }
    const QString doc = firstLine.mid(3).trimmed();
    const int pOpen = doc.indexOf(QLatin1Char('('));
    const int pClose = (pOpen >= 0) ? doc.indexOf(QLatin1Char(')'), pOpen) : -1;
    if (pOpen >= 0 && pClose > pOpen) {
        const QString head = doc.left(pOpen).trimmed();
        if (head.isEmpty() || head.compare(scriptName, Qt::CaseInsensitive) == 0) {
            return doc.mid(pOpen, pClose - pOpen + 1);
        }
    }
    return QStringLiteral("()");
}

QVector<GmlCompletionItem> GmlDictionary::completionItems(ProjectDialect dialect, const Project* project) const {
    QHash<QString, GmlCompletionItem> byName;
    auto put = [&](const QString& name, const QString& kindLabel, const QString& params, CompletionKind kind) {
        if (name.isEmpty()) return;
        if (!byName.contains(name)) {
            byName.insert(name, {name, kindLabel, params, kind});
        }
    };

    const DialectData& ds = (dialect == ProjectDialect::GMS14) ? m_gms : m_gm8;
    for (const QString& fn : ds.functions) {
        const QString sig = ds.signatures.value(fn);
        const int p = sig.indexOf(QLatin1Char('('));
        const QString params = (p >= 0) ? sig.mid(p).trimmed() : QStringLiteral("()");
        put(fn, QStringLiteral("function"), params, CompletionKind::Function);
    }
    for (const QString& v : ds.variables) {
        put(v, QStringLiteral("variable"), QString(), CompletionKind::Variable);
    }
    for (const QString& c : ds.constants) {
        put(c, QStringLiteral("constant"), QString(), CompletionKind::Constant);
    }
    for (const QString& kw : m_gmlKeywords) {
        put(kw, QStringLiteral("keyword"), QString(), CompletionKind::Keyword);
    }

    if (project) {
        for (int i = 0; i < project->scripts.slotCount(); ++i) {
            if (const auto* sc = project->scripts.atSlot(i)) {
                if (project->dialect == ProjectDialect::GMS14 && sc->code.contains(QStringLiteral("#define"))) {
                    for (const auto& sec : splitScriptDefineTabs(sc->name, sc->code)) {
                        put(sec.name, QStringLiteral("script"),
                            extractScriptDocParams(sec.name, sec.code), CompletionKind::Script);
                    }
                } else {
                    put(sc->name, QStringLiteral("script"),
                        extractScriptDocParams(sc->name, sc->code), CompletionKind::Script);
                }
            }
        }
        for (const auto& ext : project->gmsExtensions) {
            for (const auto& ef : ext.files) {
                for (const auto& fn : ef.functions) {
                    const int p = fn.help.indexOf(QLatin1Char('('));
                    const QString params = (p >= 0) ? fn.help.mid(p).trimmed() : QStringLiteral("()");
                    put(fn.name, QStringLiteral("function"), params, CompletionKind::Function);
                }
                for (const auto& c : ef.constants) {
                    put(c.name, QStringLiteral("macro"), QString(), CompletionKind::Macro);
                }
            }
        }
        if (!project->gm8ExtensionPackages.isEmpty()) {
            const Gm8ExtensionSymbols syms =
                Gm8ExtensionManager::collectActiveSymbols(project->gm8ExtensionPackages, project->filePath);
            for (const auto& fn : syms.functions) {
                const int p = fn.helpLine.indexOf(QLatin1Char('('));
                const QString params = (p >= 0) ? fn.helpLine.mid(p).trimmed() : QStringLiteral("()");
                put(fn.name, QStringLiteral("function"), params, CompletionKind::Function);
            }
            for (const QString& c : syms.constants) {
                put(c, QStringLiteral("constant"), QString(), CompletionKind::Constant);
            }
        }
        for (const auto& m : project->macros) {
            put(m.name, QStringLiteral("macro"), QString(), CompletionKind::Macro);
        }
        if (dialect == ProjectDialect::GMS14) {
            const auto enums = collectProjectEnums(project);
            for (auto it = enums.constBegin(); it != enums.constEnd(); ++it) {
                put(it.key(), QStringLiteral("enum"), QString(), CompletionKind::Enum);
            }
        }
        auto addRes = [&](const QStringList& names, const QString& label) {
            for (const QString& n : names) {
                put(n, label, QString(), CompletionKind::Resource);
            }
        };
        addRes(project->sprites.activeNames(), QStringLiteral("sprite"));
        addRes(project->sounds.activeNames(), QStringLiteral("sound"));
        addRes(project->backgrounds.activeNames(), QStringLiteral("background"));
        addRes(project->paths.activeNames(), QStringLiteral("path"));
        addRes(project->shaders.activeNames(), QStringLiteral("shader"));
        addRes(project->fonts.activeNames(), QStringLiteral("font"));
        addRes(project->timelines.activeNames(), QStringLiteral("timeline"));
        addRes(project->objects.activeNames(), QStringLiteral("object"));
        addRes(project->rooms.activeNames(), QStringLiteral("room"));
    }

    QVector<GmlCompletionItem> out;
    out.reserve(byName.size());
    for (auto it = byName.begin(); it != byName.end(); ++it) {
        out.append(std::move(it.value()));
    }
    std::sort(out.begin(), out.end(), [](const GmlCompletionItem& a, const GmlCompletionItem& b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    return out;
}

QVector<GmlCompletionItem> GmlDictionary::shaderCompletionItems(const QString& shaderType) const {
    const auto& kws = shaderKeywords(shaderType);
    const auto& bis = shaderBuiltIns(shaderType);
    QVector<GmlCompletionItem> out;
    out.reserve(kws.size() + bis.size());
    for (const QString& k : kws) {
        out.append({k, QStringLiteral("keyword"), QString(), CompletionKind::Keyword});
    }
    for (const QString& b : bis) {
        if (!kws.contains(b)) {
            out.append({b, QStringLiteral("builtin"), QString(), CompletionKind::Function});
        }
    }
    std::sort(out.begin(), out.end(), [](const GmlCompletionItem& a, const GmlCompletionItem& b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    return out;
}

void GmlDictionary::extractEnumsFromCode(const QString& code, QHash<QString, QStringList>& outEnums) {
    if (!code.contains(QStringLiteral("enum"))) {
        return;
    }
    const int n = code.size();
    auto isStart = [](QChar c) { return c.isLetter() || c == QLatin1Char('_'); };
    auto isPart = [](QChar c) { return c.isLetterOrNumber() || c == QLatin1Char('_'); };

    auto skipWsAndComments = [&](int& idx) {
        while (idx < n) {
            const QChar c = code[idx];
            if (c.isSpace()) {
                ++idx;
            } else if (c == QLatin1Char('/') && idx + 1 < n && code[idx + 1] == QLatin1Char('/')) {
                idx += 2;
                while (idx < n && code[idx] != QLatin1Char('\n')) ++idx;
            } else if (c == QLatin1Char('/') && idx + 1 < n && code[idx + 1] == QLatin1Char('*')) {
                idx += 2;
                while (idx + 1 < n && !(code[idx] == QLatin1Char('*') && code[idx + 1] == QLatin1Char('/'))) ++idx;
                if (idx + 1 < n) idx += 2;
                else idx = n;
            } else {
                break;
            }
        }
    };

    auto skipString = [&](int& idx) {
        const QChar q = code[idx++];
        while (idx < n && code[idx] != q) {
            if (code[idx] == QLatin1Char('\n')) break;
            ++idx;
        }
        if (idx < n && code[idx] == q) ++idx;
    };

    int i = 0;
    while (i < n) {
        skipWsAndComments(i);
        if (i >= n) break;
        const QChar c = code[i];
        if (c == QLatin1Char('"') || c == QLatin1Char('\'')) {
            skipString(i);
            continue;
        }
        if (isStart(c)) {
            const int start = i;
            ++i;
            while (i < n && isPart(code[i])) ++i;
            if (i - start == 4 && code.mid(start, 4) == QStringLiteral("enum")) {
                skipWsAndComments(i);
                if (i >= n || !isStart(code[i])) continue;
                const int nameStart = i;
                ++i;
                while (i < n && isPart(code[i])) ++i;
                const QString enumName = code.mid(nameStart, i - nameStart);
                skipWsAndComments(i);
                if (i >= n || code[i] != QLatin1Char('{')) continue;
                ++i; // consume '{'

                QStringList& members = outEnums[enumName];
                while (i < n) {
                    skipWsAndComments(i);
                    if (i >= n || code[i] == QLatin1Char('}')) {
                        if (i < n) ++i;
                        break;
                    }
                    if (!isStart(code[i])) {
                        ++i;
                        continue;
                    }
                    const int mStart = i;
                    ++i;
                    while (i < n && isPart(code[i])) ++i;
                    const QString memberName = code.mid(mStart, i - mStart);
                    if (!members.contains(memberName)) {
                        members.append(memberName);
                    }
                    // Skip optional initializer `= <expr>` up to ',' or '}' at depth 0
                    int pDepth = 0;
                    int bDepth = 0;
                    while (i < n) {
                        skipWsAndComments(i);
                        if (i >= n) break;
                        const QChar ch = code[i];
                        if (ch == QLatin1Char('"') || ch == QLatin1Char('\'')) {
                            skipString(i);
                            continue;
                        }
                        if (ch == QLatin1Char('(')) { ++pDepth; ++i; continue; }
                        if (ch == QLatin1Char(')')) { if (pDepth > 0) --pDepth; ++i; continue; }
                        if (ch == QLatin1Char('[')) { ++bDepth; ++i; continue; }
                        if (ch == QLatin1Char(']')) { if (bDepth > 0) --bDepth; ++i; continue; }
                        if (pDepth == 0 && bDepth == 0) {
                            if (ch == QLatin1Char(',')) { ++i; break; }
                            if (ch == QLatin1Char('}')) { break; }
                        }
                        ++i;
                    }
                }
            }
            continue;
        }
        ++i;
    }
}

QHash<QString, QStringList> GmlDictionary::collectProjectEnums(const Project* project) {
    QHash<QString, QStringList> out;
    if (!project) return out;

    for (int i = 0; i < project->scripts.slotCount(); ++i) {
        if (const auto* sc = project->scripts.atSlot(i)) {
            extractEnumsFromCode(sc->code, out);
        }
    }
    for (int i = 0; i < project->objects.slotCount(); ++i) {
        if (const auto* obj = project->objects.atSlot(i)) {
            for (const auto& ev : obj->events) {
                for (const auto& act : ev.actions) {
                    if ((act.kind == 7 || (act.libId == 1 && act.id == 603)) && !act.arguments.isEmpty()) {
                        extractEnumsFromCode(act.arguments.first().value, out);
                    }
                }
            }
        }
    }
    for (int i = 0; i < project->timelines.slotCount(); ++i) {
        if (const auto* tl = project->timelines.atSlot(i)) {
            for (const auto& mom : tl->moments) {
                for (const auto& act : mom.actions) {
                    if ((act.kind == 7 || (act.libId == 1 && act.id == 603)) && !act.arguments.isEmpty()) {
                        extractEnumsFromCode(act.arguments.first().value, out);
                    }
                }
            }
        }
    }
    for (int i = 0; i < project->rooms.slotCount(); ++i) {
        if (const auto* rm = project->rooms.atSlot(i)) {
            extractEnumsFromCode(rm->creationCode, out);
            for (const auto& inst : rm->instances) {
                extractEnumsFromCode(inst.creationCode, out);
            }
        }
    }
    return out;
}

QVector<GmlSyntaxError> GmlDictionary::checkSyntax(const QString& code) {
    QVector<GmlSyntaxError> errors;
    struct OpenTok { QChar ch; int line; int col; };
    QVector<OpenTok> stack;

    int line = 1;
    int col = 1;
    bool inBlockComment = false;
    int blockCommentLine = 1;
    bool inLineComment = false;
    QChar stringQuote = QChar();
    int stringStartLine = 1;

    for (int i = 0; i < code.size(); ++i) {
        const QChar c = code[i];
        const QChar next = (i + 1 < code.size()) ? code[i + 1] : QChar();

        if (c == QLatin1Char('\n')) {
            if (!stringQuote.isNull()) {
                errors.append({stringStartLine, 1, QStringLiteral("Unterminated string literal.")});
                stringQuote = QChar();
            }
            inLineComment = false;
            ++line;
            col = 1;
            continue;
        }

        if (inLineComment) {
            ++col;
            continue;
        }
        if (inBlockComment) {
            if (c == QLatin1Char('*') && next == QLatin1Char('/')) {
                inBlockComment = false;
                ++i;
                col += 2;
                continue;
            }
            ++col;
            continue;
        }
        if (!stringQuote.isNull()) {
            if (c == stringQuote) {
                stringQuote = QChar();
            }
            ++col;
            continue;
        }

        if (c == QLatin1Char('/') && next == QLatin1Char('/')) {
            inLineComment = true;
            ++i;
            col += 2;
            continue;
        }
        if (c == QLatin1Char('/') && next == QLatin1Char('*')) {
            inBlockComment = true;
            blockCommentLine = line;
            ++i;
            col += 2;
            continue;
        }
        if (c == QLatin1Char('"') || c == QLatin1Char('\'')) {
            stringQuote = c;
            stringStartLine = line;
            ++col;
            continue;
        }
        if (c == QLatin1Char('(') || c == QLatin1Char('{') || c == QLatin1Char('[')) {
            stack.append({c, line, col});
        } else if (c == QLatin1Char(')') || c == QLatin1Char('}') || c == QLatin1Char(']')) {
            const QChar expected = (c == QLatin1Char(')')) ? QLatin1Char('(')
                                 : (c == QLatin1Char('}')) ? QLatin1Char('{')
                                                           : QLatin1Char('[');
            if (stack.isEmpty() || stack.last().ch != expected) {
                errors.append({line, col, QStringLiteral("Unexpected closing '%1'.").arg(c)});
            } else {
                stack.removeLast();
            }
        }
        ++col;
    }

    if (inBlockComment) {
        errors.append({blockCommentLine, 1, QStringLiteral("Unterminated block comment '/*'.")});
    }
    if (!stringQuote.isNull()) {
        errors.append({stringStartLine, 1, QStringLiteral("Unterminated string literal.")});
    }
    for (const auto& tok : stack) {
        errors.append({tok.line, tok.col, QStringLiteral("Unclosed '%1'.").arg(tok.ch)});
    }
    return errors;
}

} // namespace gmide
