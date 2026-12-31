#pragma once

#include "core/ProjectDialect.h"
#include "core/ProjectModel.h"

#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

namespace gmide {

struct GmlSnippet {
    QString title;
    QString rawTemplate; // Uses '#' for newline and '|PLACEHOLDER|' for selected span
};

struct GmlSyntaxError {
    int line = 1; // 1-indexed
    int column = 1;
    QString message;

    bool operator==(const GmlSyntaxError&) const = default;
};

enum class CompletionKind {
    Function,
    Script,
    Variable,
    Constant,
    Macro,
    Enum,
    Keyword,
    Resource
};

struct GmlCompletionItem {
    QString name;      // Identifier inserted on accept
    QString kindLabel; // Left column category ("function", "script", "variable", "constant", "macro", "keyword", "sprite", ...)
    QString params;    // Signature parameter suffix e.g. "(left,top,width,height,inside)" or "()"
    CompletionKind kind = CompletionKind::Function;
};

// Loads and indexes GM 8.x (fnames_gm8.txt) and GMS 1.4 (fnames_gms.txt) GML
// symbol dictionaries, GLSL/HLSL shader dictionaries, and F2 snippets.txt.
class GmlDictionary {
public:
    static GmlDictionary& instance();

    void ensureLoaded();

    const QSet<QString>& gmlKeywords() const;
    const QSet<QString>& functions(ProjectDialect dialect) const;
    const QSet<QString>& builtInVariables(ProjectDialect dialect) const;
    const QSet<QString>& constants(ProjectDialect dialect) const;
    const QSet<QString>& obsoleteSymbols(ProjectDialect dialect) const;

    // Returns full signature e.g. "draw_sprite_ext(sprite,subimg,x,y,xscale,yscale,rot,colour,alpha)"
    QString functionSignature(ProjectDialect dialect, const QString& funcName) const;

    // Shader keywords & built-ins
    const QSet<QString>& shaderKeywords(const QString& shaderType) const;
    const QSet<QString>& shaderBuiltIns(const QString& shaderType) const;

    const QVector<GmlSnippet>& snippets() const;

    // Build combined completion candidate list (built-ins + project resources/scripts/macros/extensions)
    QStringList completionWords(ProjectDialect dialect, const Project* project = nullptr) const;
    QStringList shaderCompletionWords(const QString& shaderType) const;
    QVector<GmlCompletionItem> completionItems(ProjectDialect dialect, const Project* project = nullptr) const;
    QVector<GmlCompletionItem> shaderCompletionItems(const QString& shaderType) const;

    // Extract `enum Name { Member1, Member2, ... }` declarations from GML source or entire Project
    static void extractEnumsFromCode(const QString& code, QHash<QString, QStringList>& outEnums);
    static QHash<QString, QStringList> collectProjectEnums(const Project* project);

    // Lightweight structural GML syntax checker (brackets, strings, block comments)
    static QVector<GmlSyntaxError> checkSyntax(const QString& code);

private:
    GmlDictionary() = default;
    void loadFnames(const QString& path, bool isGms);
    void loadSnippets(const QString& path);
    void initStaticSets();

    struct DialectData {
        QSet<QString> functions;
        QHash<QString, QString> signatures;
        QSet<QString> variables;
        QSet<QString> constants;
        QSet<QString> obsolete;
    };

    bool m_loaded = false;
    QSet<QString> m_gmlKeywords;
    DialectData m_gm8;
    DialectData m_gms;

    QSet<QString> m_glslKeywords;
    QSet<QString> m_glslBuiltIns;
    QSet<QString> m_hlslKeywords;
    QSet<QString> m_hlslBuiltIns;

    QVector<GmlSnippet> m_snippets;
};

} // namespace gmide
