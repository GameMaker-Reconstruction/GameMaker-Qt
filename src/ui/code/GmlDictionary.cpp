#include "ui/code/GmlDictionary.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTextStream>

namespace gmide {

namespace {

QString locateDataFile(const QString& fileName) {
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        appDir + QStringLiteral("/resources/data/") + fileName,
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
        // Strip trailing obsolete / readonly / constant markers
        bool isConst = false;
        while (!line.isEmpty()) {
            const QChar last = line.back();
            if (last == QLatin1Char('&') || last == QLatin1Char('*') || last == QLatin1Char('@') || last == QLatin1Char('$')) {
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
                dst.functions.insert(name);
                dst.signatures.insert(name, line);
            }
        } else {
            // Strip array brackets if present (e.g. view_xview[0..7])
            const int br = line.indexOf(QLatin1Char('['));
            const QString name = (br > 0) ? line.left(br).trimmed() : line;
            if (name.isEmpty() || m_gmlKeywords.contains(name)) {
                continue;
            }
            if (isConst) {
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
        addList(project->scripts.activeNames());
        addList(project->shaders.activeNames());
        addList(project->fonts.activeNames());
        addList(project->timelines.activeNames());
        addList(project->objects.activeNames());
        addList(project->rooms.activeNames());
        for (const auto& m : project->macros) {
            if (!m.name.isEmpty()) all.insert(m.name);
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
