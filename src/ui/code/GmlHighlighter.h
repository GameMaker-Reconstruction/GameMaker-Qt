#pragma once

#include "core/ProjectDialect.h"
#include "core/ProjectModel.h"
#include "skin/ColPalette.h"

#include <QHash>
#include <QSet>
#include <QStringList>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>

namespace gmide {

enum class CodeLanguage {
    Gml,
    ShaderGlsl,
    ShaderHlsl
};

// 17-color .col syntax highlighter for GML and GLSL/HLSL shaders.
// Honors ColPalette slots, AppSettings::boldKeywords, AppSettings::useColorCoding,
// dialect-specific fnames dictionaries, and live Project resource/script/macro/extension names.
class GmlHighlighter : public QSyntaxHighlighter {
    Q_OBJECT
public:
    // Shared block-state bitmask flags stored on QTextBlock::userState().
    // Low nibble (0x0F): syntactic enum state; upper bits: multi-line lexical containers.
    static constexpr int BlockStateCommentBit      = 0x10;
    static constexpr int BlockStateDoubleStringBit = 0x20;
    static constexpr int BlockStateSingleStringBit = 0x40;

    explicit GmlHighlighter(QTextDocument* doc);

    void setLanguage(CodeLanguage lang);
    void setDialect(ProjectDialect dialect);
    void setPalette(const ColPalette& palette, bool boldKeywords, bool enableColorCoding);
    void setProjectSymbols(const Project* project);
    void setDocumentEnums(const QHash<QString, QStringList>& enums);

protected:
    void highlightBlock(const QString& text) override;

private:
    void rebuildFormats();
    bool isKnownEnum(const QString& name) const;
    bool isKnownEnumMember(const QString& enumName, const QString& memberName) const;

    CodeLanguage m_language = CodeLanguage::Gml;
    ProjectDialect m_dialect = ProjectDialect::GMS14;
    ColPalette m_palette;
    bool m_boldKeywords = false;
    bool m_colorCoding = true;

    QSet<QString> m_projectResources;
    QSet<QString> m_projectScripts;
    QSet<QString> m_projectMacros;
    QSet<QString> m_extensionFunctions;
    QHash<QString, QSet<QString>> m_projectEnums;
    QHash<QString, QSet<QString>> m_documentEnums;

    QTextCharFormat m_fmtNormal;
    QTextCharFormat m_fmtKeyword;
    QTextCharFormat m_fmtValue;
    QTextCharFormat m_fmtComment;
    QTextCharFormat m_fmtConstant;
    QTextCharFormat m_fmtFunction;
    QTextCharFormat m_fmtScript;
    QTextCharFormat m_fmtVariable;
    QTextCharFormat m_fmtResource;
};

} // namespace gmide
