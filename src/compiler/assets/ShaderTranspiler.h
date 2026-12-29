#pragma once

#include <QString>
#include <QStringList>

#include <string>

namespace gmide::compiler {

// Compiled shader output ready for GMS 1.4 SHDR chunk serialization.
struct CompiledShader {
    QString name;
    int shaderType = 1; // 1=GLSLES, 2=GLSL, 3=HLSL9, 4=HLSL11, 5=PSSL, 6=CG, 7=CG_PS3

    QString glslesVertex;
    QString glslesFragment;
    QString glslVertex;
    QString glslFragment;
    QString hlsl9Vertex;
    QString hlsl9Fragment;

    QStringList vsAttributes;

    bool cacheHit = false;
    bool transpiled = false;
    QString error;
};

// Thread-safe in-process GLSL ES 1.00 -> GMS 1.4 HLSL9 shader transpiler backed by
// Khronos glslang's frontend AST plus a custom GMS-exact HLSL9 emitter and disk cache.
class ShaderTranspiler {
public:
    // Compile a single shader resource for GMS 1.4 Windows (HLSL9 + GLSLES/GLSL slots).
    // Safe to call concurrently from multiple worker threads.
    static CompiledShader compileGms14(const QString& name,
                                       const QString& typeName,
                                       const QString& rawVertexCode,
                                       const QString& rawFragmentCode,
                                       const QString& cacheDir);

    // Direct GLSL ES 1.00 -> HLSL9 source transpilation (no preambles prepended to output).
    static bool transpileGlslEsToHlsl9(const std::string& shaderName,
                                       const std::string& rawVertex,
                                       const std::string& rawFragment,
                                       std::string& outHlsl9Vertex,
                                       std::string& outHlsl9Fragment,
                                       std::string& outError);

    // Map GMS shader type string ("GLSLES", "GLSL", "HLSL9", "HLSL11", ...) to 1-based eShaderType.
    static int shaderTypeEnum(const QString& typeName);

    // Comment-aware extraction of vertex shader 'attribute' names matching GMShader.cs.
    static QStringList extractVsAttributes(const QString& vertexCode);
};

} // namespace gmide::compiler
