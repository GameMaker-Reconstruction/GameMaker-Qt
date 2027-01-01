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
    m_projectEnums.clear();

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
        const auto projEnums = GmlDictionary::collectProjectEnums(project);
        for (auto it = projEnums.constBegin(); it != projEnums.constEnd(); ++it) {
            m_projectEnums.insert(it.key(), QSet<QString>(it.value().begin(), it.value().end()));
        }
    }
    rehighlight();
}

void GmlHighlighter::setDocumentEnums(const QHash<QString, QStringList>& enums) {
    QHash<QString, QSet<QString>> next;
    for (auto it = enums.constBegin(); it != enums.constEnd(); ++it) {
        next.insert(it.key(), QSet<QString>(it.value().begin(), it.value().end()));
    }
    if (next == m_documentEnums) {
        return;
    }
    m_documentEnums = std::move(next);
    rehighlight();
}

bool GmlHighlighter::isKnownEnum(const QString& name) const {
    return m_documentEnums.contains(name) || m_projectEnums.contains(name);
}

bool GmlHighlighter::isKnownEnumMember(const QString& enumName, const QString& memberName) const {
    if (auto it = m_documentEnums.constFind(enumName); it != m_documentEnums.constEnd()) {
        if (it.value().contains(memberName)) return true;
    }
    if (auto it = m_projectEnums.constFind(enumName); it != m_projectEnums.constEnd()) {
        if (it.value().contains(memberName)) return true;
    }
    return false;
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

    // Block state encoding:
    //   Low nibble (0..5): syntactic enum state (Normal, EnumExpectName, EnumExpectBrace, EnumMember, EnumInit)
    //   Bit 4 (0x10): inside multi-line /* ... */ block comment (preserves underlying enum state on close)
    //   Bit 5 (0x20): inside multi-line "..." GML string literal
    //   Bit 6 (0x40): inside multi-line '...' GML string literal
    constexpr int kStateNormal = 0;
    constexpr int kStateEnumExpectName = 2;
    constexpr int kStateEnumExpectBrace = 3;
    constexpr int kStateEnumMember = 4;
    constexpr int kStateEnumInit = 5;

    const int prevRaw = previousBlockState();
    bool inBlockComment = (prevRaw == 1) || ((prevRaw > 0) && ((prevRaw & BlockStateCommentBit) != 0));
    bool inDoubleString = !isShader && (prevRaw > 0) && ((prevRaw & BlockStateDoubleStringBit) != 0);
    bool inSingleString = !isShader && (prevRaw > 0) && ((prevRaw & BlockStateSingleStringBit) != 0);
    int enumState = (prevRaw > 1) ? (prevRaw & 0x0F) : kStateNormal;
    if (isShader) {
        enumState = kStateNormal;
    }

    if (inBlockComment) {
        const int endIdx = text.indexOf(QStringLiteral("*/"));
        if (endIdx < 0) {
            setFormat(0, len, m_fmtComment);
            setCurrentBlockState(isShader ? 1 : (BlockStateCommentBit | enumState));
            return;
        }
        setFormat(0, endIdx + 2, m_fmtComment);
        i = endIdx + 2;
        inBlockComment = false;
    } else if (inDoubleString || inSingleString) {
        const QChar quote = inDoubleString ? QLatin1Char('"') : QLatin1Char('\'');
        const int endIdx = text.indexOf(quote);
        if (endIdx < 0) {
            setFormat(0, len, m_fmtValue);
            setCurrentBlockState((inDoubleString ? BlockStateDoubleStringBit : BlockStateSingleStringBit) | enumState);
            return;
        }
        setFormat(0, endIdx + 1, m_fmtValue);
        i = endIdx + 1;
        inDoubleString = false;
        inSingleString = false;
    }

    QString lastIdent;
    bool afterDot = false;
    int enumParenDepth = 0;

    while (i < len) {
        const QChar c = text[i];
        const QChar next = (i + 1 < len) ? text[i + 1] : QChar();

        if (c.isSpace()) {
            ++i;
            continue;
        }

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
                setCurrentBlockState(isShader ? 1 : (BlockStateCommentBit | enumState));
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
            lastIdent.clear();
            afterDot = false;
            i = j;
            continue;
        }
        // String literal ("..." or '...'; multi-line raw strings in GML)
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
            if (j >= len && !isShader) {
                setFormat(i, len - i, m_fmtValue);
                const int strBit = (quote == QLatin1Char('"'))
                                       ? BlockStateDoubleStringBit
                                       : BlockStateSingleStringBit;
                setCurrentBlockState(strBit | enumState);
                return;
            }
            if (j < len) ++j;
            setFormat(i, j - i, m_fmtValue);
            lastIdent.clear();
            afterDot = false;
            i = j;
            continue;
        }
        // In GML, `{` and `}` are keyword synonyms for `begin` / `end` (highlighted with Keywords color)
        if (!isShader && (c == QLatin1Char('{') || c == QLatin1Char('}'))) {
            setFormat(i, 1, m_fmtKeyword);
            if (c == QLatin1Char('{')) {
                if (enumState == kStateEnumExpectBrace || enumState == kStateEnumExpectName) {
                    enumState = kStateEnumMember;
                    enumParenDepth = 0;
                }
            } else {
                if (enumState != kStateNormal) {
                    enumState = kStateNormal;
                    enumParenDepth = 0;
                }
            }
            lastIdent.clear();
            afterDot = false;
            ++i;
            continue;
        }
        // GML hex literal ($RRGGBB)
        if (!isShader && c == QLatin1Char('$') && i + 1 < len && isHexDigit(next)) {
            int j = i + 1;
            while (j < len && isHexDigit(text[j])) ++j;
            setFormat(i, j - i, m_fmtValue);
            lastIdent.clear();
            afterDot = false;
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
            lastIdent.clear();
            afterDot = false;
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
            } else if (afterDot && isKnownEnum(lastIdent)) {
                // Member access on a known enum: `Foo.BBB` -> coral-red constant color (incomplete/invalid stays normal)
                if (isKnownEnumMember(lastIdent, word)) {
                    setFormat(i, j - i, m_fmtConstant);
                }
                lastIdent.clear();
                afterDot = false;
            } else if (enumState == kStateEnumExpectName) {
                setFormat(i, j - i, m_fmtConstant);
                enumState = kStateEnumExpectBrace;
                lastIdent = word;
                afterDot = false;
            } else if (enumState == kStateEnumMember) {
                setFormat(i, j - i, m_fmtConstant);
                enumState = kStateEnumInit;
                enumParenDepth = 0;
                lastIdent = word;
                afterDot = false;
            } else {
                if (word == QStringLiteral("enum") && m_dialect == ProjectDialect::GMS14) {
                    setFormat(i, j - i, m_fmtKeyword);
                    enumState = kStateEnumExpectName;
                } else if (dict.gmlKeywords().contains(word)) {
                    setFormat(i, j - i, m_fmtKeyword);
                } else if (m_projectScripts.contains(word)) {
                    setFormat(i, j - i, m_fmtScript);
                } else if (m_extensionFunctions.contains(word) || dict.functions(m_dialect).contains(word)) {
                    setFormat(i, j - i, m_fmtFunction);
                } else if (m_projectResources.contains(word)) {
                    setFormat(i, j - i, m_fmtResource);
                } else if (isKnownEnum(word) || m_projectMacros.contains(word) || dict.constants(m_dialect).contains(word)) {
                    setFormat(i, j - i, m_fmtConstant);
                } else if (dict.builtInVariables(m_dialect).contains(word)) {
                    setFormat(i, j - i, m_fmtVariable);
                }
                lastIdent = word;
                afterDot = false;
            }
            i = j;
            continue;
        }

        // Member access dot
        if (!isShader && c == QLatin1Char('.')) {
            afterDot = !lastIdent.isEmpty();
            ++i;
            continue;
        }

        // Track commas & parentheses inside enum initializer expressions
        if (!isShader && enumState == kStateEnumInit) {
            if (c == QLatin1Char('(') || c == QLatin1Char('[')) {
                ++enumParenDepth;
            } else if (c == QLatin1Char(')') || c == QLatin1Char(']')) {
                if (enumParenDepth > 0) --enumParenDepth;
            } else if (c == QLatin1Char(',') && enumParenDepth == 0) {
                enumState = kStateEnumMember;
            }
        } else if (!isShader && enumState == kStateEnumExpectBrace && c == QLatin1Char(';')) {
            enumState = kStateNormal;
        }

        lastIdent.clear();
        afterDot = false;
        ++i;
    }

    setCurrentBlockState(isShader ? 0 : enumState);
}

} // namespace gmide
