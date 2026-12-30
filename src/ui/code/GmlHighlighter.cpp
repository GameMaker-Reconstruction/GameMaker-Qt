#include "ui/code/GmlHighlighter.h"
#include "core/Gm8ExtensionManager.h"
#include "ui/code/GmlDictionary.h"

namespace gmide {

namespace {

bool isIdentStart(QChar c) {
    return c.isLetter() || c == QLatin1Char('_');
}

bool isIdentPart(QChar c) {
    return c.isLetterOrNumber() || c == QLatin1Char('_');
}

bool isHexDigit(QChar c) {
    return c.isDigit() || (c >= QLatin1Char('a') && c <= QLatin1Char('f')) ||
           (c >= QLatin1Char('A') && c <= QLatin1Char('F'));
}

} // namespace

GmlHighlighter::GmlHighlighter(QTextDocument* doc) : QSyntaxHighlighter(doc) {
    GmlDictionary::instance().ensureLoaded();
    rebuildFormats();
}

void GmlHighlighter::setLanguage(CodeLanguage lang) {
    if (m_language == lang) return;
    m_language = lang;
    rehighlight();
}

void GmlHighlighter::setDialect(ProjectDialect dialect) {
    if (m_dialect == dialect) return;
    m_dialect = dialect;
    rehighlight();
}

void GmlHighlighter::setPalette(const ColPalette& palette, bool boldKeywords, bool enableColorCoding) {
    m_palette = palette;
    m_boldKeywords = boldKeywords;
    m_colorCoding = enableColorCoding;
    rebuildFormats();
    rehighlight();
}

void GmlHighlighter::setProjectSymbols(const Project* project) {
    m_projectResources.clear();
    m_projectScripts.clear();
    m_projectMacros.clear();
    m_extensionFunctions.clear();

    if (project) {
        auto addRes = [&](const QStringList& names) {
            for (const QString& n : names) m_projectResources.insert(n);
        };
        addRes(project->sprites.activeNames());
        addRes(project->sounds.activeNames());
        addRes(project->backgrounds.activeNames());
        addRes(project->paths.activeNames());
        addRes(project->shaders.activeNames());
        addRes(project->fonts.activeNames());
        addRes(project->timelines.activeNames());
        addRes(project->objects.activeNames());
        addRes(project->rooms.activeNames());

        for (int i = 0; i < project->scripts.slotCount(); ++i) {
            if (const auto* sc = project->scripts.atSlot(i)) {
                m_projectScripts.insert(sc->name);
                if (sc->code.contains(QStringLiteral("#define"))) {
                    for (const auto& sec : splitScriptDefineTabs(sc->name, sc->code)) {
                        if (!sec.name.isEmpty()) m_projectScripts.insert(sec.name);
                    }
                }
            }
        }
        for (const auto& m : project->macros) {
            m_projectMacros.insert(m.name);
        }
        for (const auto& t : project->triggers.activeNames()) {
            if (const auto* tr = project->triggers.findByName(t); tr && !tr->constantName.isEmpty()) {
                m_projectMacros.insert(tr->constantName);
            }
        }
        for (const auto& ext : project->gmsExtensions) {
            for (const auto& ef : ext.files) {
                for (const auto& fn : ef.functions) m_extensionFunctions.insert(fn.name);
                for (const auto& c : ef.constants) m_projectMacros.insert(c.name);
            }
        }
        if (!project->gm8ExtensionPackages.isEmpty()) {
            const Gm8ExtensionSymbols syms =
                Gm8ExtensionManager::collectActiveSymbols(project->gm8ExtensionPackages, project->filePath);
            for (const auto& fn : syms.functions) m_extensionFunctions.insert(fn.name);
            for (const QString& c : syms.constants) m_projectMacros.insert(c);
        }
    }
    rehighlight();
}

void GmlHighlighter::rebuildFormats() {
    m_fmtNormal.setForeground(m_palette.colors[ColPalette::NormalText]);
    m_fmtKeyword.setForeground(m_palette.colors[ColPalette::Keywords]);
    m_fmtKeyword.setFontWeight(m_boldKeywords ? QFont::Bold : QFont::Normal);
    m_fmtValue.setForeground(m_palette.colors[ColPalette::Values]);
    m_fmtComment.setForeground(m_palette.colors[ColPalette::Comments]);
    m_fmtComment.setFontItalic(true);
    m_fmtConstant.setForeground(m_palette.colors[ColPalette::Constants]);
    m_fmtVariable.setForeground(m_palette.colors[ColPalette::BuiltInVars]);
    m_fmtFunction.setForeground(m_palette.colors[ColPalette::Functions]);
    m_fmtScript.setForeground(m_palette.colors[ColPalette::ScriptNames]);
    m_fmtResource.setForeground(m_palette.colors[ColPalette::ResourceNames]);
}

void GmlHighlighter::highlightBlock(const QString& text) {
    if (!m_colorCoding) {
        setFormat(0, text.size(), m_fmtNormal);
        return;
    }

    const auto& dict = GmlDictionary::instance();
    const bool isShader = (m_language != CodeLanguage::Gml);
    const QString shType = (m_language == CodeLanguage::ShaderHlsl)
                               ? QStringLiteral("HLSL")
                               : QStringLiteral("GLSL");

    const int len = text.size();
    int i = 0;
    bool inBlockComment = (previousBlockState() == 1);

    if (inBlockComment) {
        const int endIdx = text.indexOf(QStringLiteral("*/"));
        if (endIdx < 0) {
            setFormat(0, len, m_fmtComment);
            setCurrentBlockState(1);
            return;
        }
        setFormat(0, endIdx + 2, m_fmtComment);
        i = endIdx + 2;
        inBlockComment = false;
    }

    while (i < len) {
        const QChar c = text[i];
        const QChar next = (i + 1 < len) ? text[i + 1] : QChar();

        // Single-line comment
        if (c == QLatin1Char('/') && next == QLatin1Char('/')) {
            setFormat(i, len - i, m_fmtComment);
            break;
        }
        // Multi-line comment
        if (c == QLatin1Char('/') && next == QLatin1Char('*')) {
            const int endIdx = text.indexOf(QStringLiteral("*/"), i + 2);
            if (endIdx < 0) {
                setFormat(i, len - i, m_fmtComment);
                setCurrentBlockState(1);
                return;
            }
            setFormat(i, (endIdx + 2) - i, m_fmtComment);
            i = endIdx + 2;
            continue;
        }
        // Preprocessor directive in shaders or #define in GML
        if (c == QLatin1Char('#') && (isShader || text.mid(i).startsWith(QStringLiteral("#define")))) {
            int j = i + 1;
            while (j < len && isIdentPart(text[j])) ++j;
            setFormat(i, j - i, m_fmtKeyword);
            i = j;
            continue;
        }
        // String literal ("..." or '...')
        if (c == QLatin1Char('"') || (!isShader && c == QLatin1Char('\''))) {
            const QChar quote = c;
            int j = i + 1;
            while (j < len && text[j] != quote) {
                if (isShader && text[j] == QLatin1Char('\\') && j + 1 < len) {
                    j += 2;
                    continue;
                }
                ++j;
            }
            if (j < len) ++j;
            setFormat(i, j - i, m_fmtValue);
            i = j;
            continue;
        }
        // In GML, `{` and `}` are keyword synonyms for `begin` / `end` (highlighted with Keywords color)
        if (!isShader && (c == QLatin1Char('{') || c == QLatin1Char('}'))) {
            setFormat(i, 1, m_fmtKeyword);
            ++i;
            continue;
        }
        // GML hex literal ($RRGGBB)
        if (!isShader && c == QLatin1Char('$') && i + 1 < len && isHexDigit(next)) {
            int j = i + 1;
            while (j < len && isHexDigit(text[j])) ++j;
            setFormat(i, j - i, m_fmtValue);
            i = j;
            continue;
        }
        // Numeric literal
        if (c.isDigit() || (c == QLatin1Char('.') && next.isDigit())) {
            int j = i;
            if (c == QLatin1Char('0') && (next == QLatin1Char('x') || next == QLatin1Char('X'))) {
                j += 2;
                while (j < len && isHexDigit(text[j])) ++j;
            } else {
                while (j < len && (text[j].isDigit() || text[j] == QLatin1Char('.'))) ++j;
                if (isShader && j < len && (text[j] == QLatin1Char('f') || text[j] == QLatin1Char('F'))) ++j;
            }
            setFormat(i, j - i, m_fmtValue);
            i = j;
            continue;
        }
        // Identifier
        if (isIdentStart(c)) {
            int j = i + 1;
            while (j < len && isIdentPart(text[j])) ++j;
            const QString word = text.mid(i, j - i);

            if (isShader) {
                if (dict.shaderKeywords(shType).contains(word)) {
                    setFormat(i, j - i, m_fmtKeyword);
                } else if (dict.shaderBuiltIns(shType).contains(word)) {
                    setFormat(i, j - i, m_fmtFunction);
                }
            } else {
                if (dict.gmlKeywords().contains(word)) {
                    setFormat(i, j - i, m_fmtKeyword);
                } else if (m_projectScripts.contains(word)) {
                    setFormat(i, j - i, m_fmtScript);
                } else if (m_extensionFunctions.contains(word) || dict.functions(m_dialect).contains(word)) {
                    setFormat(i, j - i, m_fmtFunction);
                } else if (m_projectResources.contains(word)) {
                    setFormat(i, j - i, m_fmtResource);
                } else if (m_projectMacros.contains(word) || dict.constants(m_dialect).contains(word)) {
                    setFormat(i, j - i, m_fmtConstant);
                } else if (dict.builtInVariables(m_dialect).contains(word)) {
                    setFormat(i, j - i, m_fmtVariable);
                }
            }
            i = j;
            continue;
        }

        ++i;
    }

    setCurrentBlockState(0);
}

} // namespace gmide
