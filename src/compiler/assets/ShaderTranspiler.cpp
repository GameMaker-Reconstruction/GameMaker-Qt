#include "compiler/assets/ShaderTranspiler.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include "glslang/Include/intermediate.h"
#include "glslang/MachineIndependent/localintermediate.h"
#include "glslang/Public/ResourceLimits.h"
#include "glslang/Public/ShaderLang.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iomanip>
#include <locale>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace gmide::compiler {

namespace {

// ---------------------------------------------------------------------------
// Exact GMS 1.4.1763 built-in shader preambles (embedded so gm-compiler is
// 100% self-contained and cross-platform with zero external file dependencies).
// ---------------------------------------------------------------------------
constexpr std::string_view kVShaderCommon = R"GLSL(#define	MATRIX_VIEW 					0
#define	MATRIX_PROJECTION 				1
#define	MATRIX_WORLD 					2
#define	MATRIX_WORLD_VIEW 				3
#define	MATRIX_WORLD_VIEW_PROJECTION 	4
#define	MATRICES_MAX					5

uniform mat4 gm_Matrices[MATRICES_MAX];

uniform bool gm_LightingEnabled;
uniform bool gm_VS_FogEnabled;
uniform float gm_FogStart;
uniform float gm_RcpFogRange;

#define MAX_VS_LIGHTS	8
#define MIRROR_WIN32_LIGHTING_EQUATION

uniform vec4   gm_AmbientColour;
uniform vec4   gm_Lights_Direction[MAX_VS_LIGHTS];
uniform vec4   gm_Lights_PosRange[MAX_VS_LIGHTS];
uniform vec4   gm_Lights_Colour[MAX_VS_LIGHTS];

float CalcFogFactor(vec4 pos)
{
	if (gm_VS_FogEnabled)
	{
		vec4 viewpos = gm_Matrices[MATRIX_WORLD_VIEW] * pos;
		float fogfactor = ((viewpos.z - gm_FogStart) * gm_RcpFogRange);
		return fogfactor;
	}
	else
	{
		return 0.0;
	}
}

vec4 DoDirLight(vec3 ws_normal, vec4 dir, vec4 diffusecol)
{
	float dotresult = dot(ws_normal, dir.xyz);
	dotresult = max(0.0, dotresult);

	return dotresult * diffusecol;
}

vec4 DoPointLight(vec3 ws_pos, vec3 ws_normal, vec4 posrange, vec4 diffusecol)
{
	vec3 diffvec = ws_pos - posrange.xyz;
	float veclen = length(diffvec);
	diffvec /= veclen;
#ifdef MIRROR_WIN32_LIGHTING_EQUATION
	float atten = 1.0 / (veclen / posrange.w);
	if (veclen > posrange.w)
	{
		atten = 0.0;
	}
#else
	float atten = clamp( (1.0 - (veclen / posrange.w)), 0.0, 1.0);
#endif
	float dotresult = dot(ws_normal, diffvec);
	dotresult = max(0.0, dotresult);

	return dotresult * atten * diffusecol;
}

vec4 DoLighting(vec4 vertexcolour, vec4 objectspacepos, vec3 objectspacenormal)
{
	if (gm_LightingEnabled)
	{
		vec4 objectspacenormal4 = vec4(objectspacenormal, 0.0);
		vec3 ws_normal;
		ws_normal = (gm_Matrices[MATRIX_WORLD_VIEW] * objectspacenormal4).xyz;
		ws_normal = -normalize(ws_normal);

		vec3 ws_pos;
		ws_pos = (gm_Matrices[MATRIX_WORLD] * objectspacepos).xyz;

		vec4 accumcol = vec4(0.0, 0.0, 0.0, 0.0);
		for(int i = 0; i < MAX_VS_LIGHTS; i++)
		{
			accumcol += DoDirLight(ws_normal, gm_Lights_Direction[i], gm_Lights_Colour[i]);
		}

		for(int i = 0; i < MAX_VS_LIGHTS; i++)
		{
			accumcol += DoPointLight(ws_pos, ws_normal, gm_Lights_PosRange[i], gm_Lights_Colour[i]);
		}

		accumcol *= vertexcolour;
		accumcol += gm_AmbientColour;
		accumcol = min(vec4(1.0, 1.0, 1.0, 1.0), accumcol);
		accumcol.a = vertexcolour.a;
		return accumcol;
	}
	else
	{
		return vertexcolour;
	}
}
)GLSL";

constexpr std::string_view kFShaderCommon = R"GLSL(uniform sampler2D gm_BaseTexture;

uniform bool gm_PS_FogEnabled;
uniform vec4 gm_FogColour;
uniform bool gm_AlphaTestEnabled;
uniform float gm_AlphaRefValue;

void DoAlphaTest(vec4 SrcColour)
{
	if (gm_AlphaTestEnabled)
	{
		if (SrcColour.a <= gm_AlphaRefValue)
		{
			discard;
		}
	}
}

void DoFog(inout vec4 SrcColour, float fogval)
{
	if (gm_PS_FogEnabled)
	{
		SrcColour = mix(SrcColour, gm_FogColour, clamp(fogval, 0.0, 1.0));
	}
}
)GLSL";

constexpr std::string_view kHlsl9VShaderCommon = R"HLSL(#define	MATRIX_VIEW 					0
#define	MATRIX_PROJECTION 				1
#define	MATRIX_WORLD 					2
#define	MATRIX_WORLD_VIEW 				3
#define	MATRIX_WORLD_VIEW_PROJECTION 	4
#define	MATRICES_MAX					5

float4x4 	gm_Matrices[MATRICES_MAX] : register(c0);

bool 	gm_LightingEnabled;
bool 	gm_VS_FogEnabled;
float 	gm_FogStart;
float 	gm_RcpFogRange;

#define	MAX_VS_LIGHTS					8
float4 gm_AmbientColour;
float3 gm_Lights_Direction[MAX_VS_LIGHTS];
float4 gm_Lights_PosRange[MAX_VS_LIGHTS];
float4 gm_Lights_Colour[MAX_VS_LIGHTS];
)HLSL";

constexpr std::string_view kHlsl9PShaderCommon = R"HLSL(sampler2D gm_BaseTexture : register(S0);

bool 	gm_PS_FogEnabled;
float4 	gm_FogColour;
bool 	gm_AlphaTestEnabled;
float4	gm_AlphaRefValue;
)HLSL";

constexpr uint32_t kShaderCacheMagic = 0x48534D47u; // "GMSH"
constexpr uint32_t kShaderCacheVersion = 2u;

// ---------------------------------------------------------------------------
// Thread-safe one-time glslang process initialization.
// ---------------------------------------------------------------------------
void ensureGlslangInitialized() {
    static std::once_flag once;
    std::call_once(once, []() {
        glslang::InitializeProcess();
    });
}

// ---------------------------------------------------------------------------
// 64-bit FNV-1a helper for content-addressed shader disk cache.
// ---------------------------------------------------------------------------
uint64_t fnv1aUpdate(uint64_t h, const void* data, size_t len) {
    const auto* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < len; ++i) {
        h ^= p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

uint64_t computeShaderCacheHash(const std::string& rawVs, const std::string& rawFs) {
    uint64_t h = 14695981039346656037ULL;
    h = fnv1aUpdate(h, &kShaderCacheVersion, sizeof(kShaderCacheVersion));
    const uint64_t vsLen = rawVs.size();
    const uint64_t fsLen = rawFs.size();
    h = fnv1aUpdate(h, &vsLen, sizeof(vsLen));
    h = fnv1aUpdate(h, rawVs.data(), rawVs.size());
    h = fnv1aUpdate(h, &fsLen, sizeof(fsLen));
    h = fnv1aUpdate(h, rawFs.data(), rawFs.size());
    return h;
}

bool readShaderCache(const QString& cacheFile, std::string& outVs, std::string& outFs) {
    QFile f(cacheFile);
    if (!f.open(QIODevice::ReadOnly)) return false;
    const QByteArray bytes = f.readAll();
    if (bytes.size() < 16) return false;
    const auto* p = reinterpret_cast<const uint8_t*>(bytes.constData());
    uint32_t magic = 0, version = 0, vsLen = 0, fsLen = 0;
    std::memcpy(&magic, p + 0, 4);
    std::memcpy(&version, p + 4, 4);
    std::memcpy(&vsLen, p + 8, 4);
    std::memcpy(&fsLen, p + 12, 4);
    if (magic != kShaderCacheMagic || version != kShaderCacheVersion) return false;
    if (static_cast<size_t>(bytes.size()) != 16ULL + vsLen + fsLen) return false;
    outVs.assign(reinterpret_cast<const char*>(p + 16), vsLen);
    outFs.assign(reinterpret_cast<const char*>(p + 16 + vsLen), fsLen);
    return true;
}

void writeShaderCache(const QString& cacheFile, const std::string& vs, const std::string& fs) {
    QDir().mkpath(QFileInfo(cacheFile).absolutePath());
    const QString tmp = cacheFile + QStringLiteral(".tmp.%1").arg(
        reinterpret_cast<uintptr_t>(&vs), 0, 16);
    QFile f(tmp);
    if (!f.open(QIODevice::WriteOnly)) return;
    uint32_t header[4] = {
        kShaderCacheMagic,
        kShaderCacheVersion,
        static_cast<uint32_t>(vs.size()),
        static_cast<uint32_t>(fs.size())
    };
    f.write(reinterpret_cast<const char*>(header), sizeof(header));
    if (!vs.empty()) f.write(vs.data(), static_cast<qint64>(vs.size()));
    if (!fs.empty()) f.write(fs.data(), static_cast<qint64>(fs.size()));
    f.close();
    QFile::remove(cacheFile);
    if (!QFile::rename(tmp, cacheFile)) {
        QFile::remove(tmp);
    }
}

// ---------------------------------------------------------------------------
// Strip #region / #endregion directives outside comments (matching GMShader.cs)
// and hoist #extension directives above the GMS preamble while stripping any
// user #version directive (since we prepend #version 100).
// ---------------------------------------------------------------------------
struct PreparedGlslSource {
    std::string hoistedExtensions;
    std::string body;
};

std::string stripRegionDirectives(const std::string& src) {
    std::string out;
    out.reserve(src.size() + 16);
    bool inBlockComment = false;
    size_t i = 0;
    const size_t n = src.size();
    while (i < n) {
        size_t lineEnd = src.find('\n', i);
        if (lineEnd == std::string::npos) lineEnd = n;
        std::string line = src.substr(i, lineEnd - i);
        if (!line.empty() && line.back() == '\r') line.pop_back();

        for (size_t j = 0; j < line.size(); ++j) {
            if (inBlockComment) {
                size_t close = line.find("*/", j);
                if (close == std::string::npos) break;
                inBlockComment = false;
                j = close + 1;
                continue;
            }
            if (j + 1 < line.size() && line[j] == '/' && line[j + 1] == '/') {
                break;
            }
            if (j + 1 < line.size() && line[j] == '/' && line[j + 1] == '*') {
                inBlockComment = true;
                ++j;
                continue;
            }
            if ((line.compare(j, 7, "#region") == 0 &&
                 (j + 7 == line.size() || std::isspace(static_cast<unsigned char>(line[j + 7])))) ||
                (line.compare(j, 10, "#endregion") == 0 &&
                 (j + 10 == line.size() || std::isspace(static_cast<unsigned char>(line[j + 10]))))) {
                line.resize(j);
                break;
            }
        }
        out.append(line);
        out.push_back('\n');
        i = (lineEnd < n) ? (lineEnd + 1) : n;
    }
    return out;
}

PreparedGlslSource prepareGlslForGlslang(const std::string& rawSrc) {
    PreparedGlslSource res;
    const std::string cleaned = stripRegionDirectives(rawSrc);
    res.body.reserve(cleaned.size() + 16);

    bool inBlockComment = false;
    size_t i = 0;
    const size_t n = cleaned.size();
    while (i < n) {
        size_t lineEnd = cleaned.find('\n', i);
        if (lineEnd == std::string::npos) lineEnd = n;
        const std::string line = cleaned.substr(i, lineEnd - i);

        // Find first non-whitespace token on the line if not inside block comment.
        size_t first = 0;
        if (!inBlockComment) {
            while (first < line.size() && (line[first] == ' ' || line[first] == '\t')) ++first;
        }
        if (!inBlockComment && first < line.size() && line[first] == '#') {
            size_t kw = first + 1;
            while (kw < line.size() && (line[kw] == ' ' || line[kw] == '\t')) ++kw;
            if (line.compare(kw, 9, "extension") == 0 &&
                (kw + 9 == line.size() || std::isspace(static_cast<unsigned char>(line[kw + 9])))) {
                res.hoistedExtensions.append(line);
                res.hoistedExtensions.push_back('\n');
                res.body.push_back('\n'); // preserve line numbers
                i = (lineEnd < n) ? (lineEnd + 1) : n;
                continue;
            }
            if (line.compare(kw, 7, "version") == 0 &&
                (kw + 7 == line.size() || std::isspace(static_cast<unsigned char>(line[kw + 7])))) {
                res.body.push_back('\n');
                i = (lineEnd < n) ? (lineEnd + 1) : n;
                continue;
            }
        }

        // Update block-comment tracking across this line.
        for (size_t j = 0; j < line.size(); ++j) {
            if (inBlockComment) {
                if (j + 1 < line.size() && line[j] == '*' && line[j + 1] == '/') {
                    inBlockComment = false;
                    ++j;
                }
            } else {
                if (j + 1 < line.size() && line[j] == '/' && line[j + 1] == '/') break;
                if (j + 1 < line.size() && line[j] == '/' && line[j + 1] == '*') {
                    inBlockComment = true;
                    ++j;
                }
            }
        }

        res.body.append(line);
        res.body.push_back('\n');
        i = (lineEnd < n) ? (lineEnd + 1) : n;
    }
    return res;
}

// ---------------------------------------------------------------------------
// GLSL ES 1.00 -> GMS 1.4 HLSL9 AST Emitter
// ---------------------------------------------------------------------------
using namespace glslang;

std::string decorateName(const std::string& name) {
    if (name.empty()) return "_anon";
    return "_" + name;
}

std::string baseFunctionName(const TString& mangled) {
    const std::string s(mangled.c_str());
    const size_t paren = s.find('(');
    return (paren == std::string::npos) ? s : s.substr(0, paren);
}

std::string emitFloatLiteral(double v) {
    if (std::isnan(v)) return "0.0";
    if (std::isinf(v)) return v < 0 ? "-3.402823466e+38" : "3.402823466e+38";
    if (v == 0.0) return "0.0";
    std::ostringstream oss;
    oss.imbue(std::locale::classic());
    oss << std::setprecision(9) << v;
    std::string s = oss.str();
    if (s.find('.') == std::string::npos && s.find('e') == std::string::npos && s.find('E') == std::string::npos) {
        s += ".0";
    }
    return s;
}

std::string hlslScalarType(TBasicType bt) {
    switch (bt) {
    case EbtVoid:   return "void";
    case EbtFloat:
    case EbtDouble:
    case EbtFloat16: return "float";
    case EbtInt:
    case EbtInt16:
    case EbtInt8:
    case EbtInt64:  return "int";
    case EbtUint:
    case EbtUint16:
    case EbtUint8:
    case EbtUint64: return "int"; // SM3.0 HLSL9 lacks native uint; map to int
    case EbtBool:   return "bool";
    default:        return "float";
    }
}

std::string hlslSamplerType(const TSampler& smp) {
    switch (smp.dim) {
    case Esd1D:   return "sampler1D";
    case Esd2D:   return "sampler2D";
    case Esd3D:   return "sampler3D";
    case EsdCube: return "samplerCUBE";
    default:      return "sampler2D";
    }
}

std::string mangleTypeTag(const TType& t) {
    if (t.getBasicType() == EbtSampler) {
        return hlslSamplerType(t.getSampler());
    }
    if (t.isStruct()) {
        return "S_" + std::string(t.getTypeName().c_str());
    }
    std::string p;
    switch (t.getBasicType()) {
    case EbtFloat:
    case EbtDouble: p = "f"; break;
    case EbtInt:
    case EbtUint:   p = "i"; break;
    case EbtBool:   p = "b"; break;
    case EbtVoid:   p = "v"; break;
    default:        p = "f"; break;
    }
    if (t.isMatrix()) {
        p += "m" + std::to_string(t.getMatrixCols()) + "x" + std::to_string(t.getMatrixRows());
    } else if (t.isVector()) {
        p += std::to_string(t.getVectorSize());
    } else {
        p += "1";
    }
    return p;
}

std::string arraySuffix(const TType& t) {
    if (!t.isArray() || !t.getArraySizes()) return {};
    std::string out;
    const TArraySizes* as = t.getArraySizes();
    for (int d = 0; d < as->getNumDims(); ++d) {
        const int sz = as->getDimSize(d);
        out += "[" + std::to_string(sz > 0 ? sz : 1) + "]";
    }
    return out;
}

int countUniformRegisterSlots(const TType& t) {
    int count = 1;
    if (t.isArray() && t.getArraySizes()) {
        const int c = t.getArraySizes()->getCumulativeSize();
        if (c > 0) count = c;
    }
    if (t.getBasicType() == EbtSampler) {
        return count;
    }
    if (t.isStruct() && t.getStruct()) {
        int s = 0;
        for (const TTypeLoc& m : *t.getStruct()) {
            if (m.type) s += countUniformRegisterSlots(*m.type);
        }
        return count * (std::max)(1, s);
    }
    if (t.isMatrix()) {
        // Matrix stored transposed: matrixCols rows of float<matrixRows>, each occupies 1 c-register.
        return count * t.getMatrixCols();
    }
    return count;
}

// Compute GMS 1.4 VS_INPUT D3D9 semantic for a vertex shader attribute.
// Matches YoYo's patched ANGLE libGLESv2.dll semantic mapping 1:1.
struct AttrSemanticInfo {
    std::string name;
    const TType* type = nullptr;
    std::string semantic;
    bool fixedSemantic = false;
};

bool parseOptionalIndex(const std::string& s, size_t prefixLen, int& outIndex) {
    if (s.size() == prefixLen) {
        outIndex = 0;
        return true;
    }
    int val = 0;
    for (size_t i = prefixLen; i < s.size(); ++i) {
        if (s[i] < '0' || s[i] > '9') return false;
        val = val * 10 + (s[i] - '0');
        if (val > 16) return false;
    }
    outIndex = val;
    return true;
}

void assignGmsAttributeSemantics(std::vector<AttrSemanticInfo>& attrs) {
    std::set<int> usedTexCoords;
    for (auto& a : attrs) {
        int idx = 0;
        if (a.name == "in_Position") {
            a.semantic = "POSITION";
            a.fixedSemantic = true;
        } else if (a.name.rfind("in_Position", 0) == 0 && parseOptionalIndex(a.name, 11, idx)) {
            a.semantic = (idx == 0) ? "POSITION" : ("POSITION" + std::to_string(idx));
            a.fixedSemantic = true;
        } else if (a.name.rfind("in_Normal", 0) == 0 && parseOptionalIndex(a.name, 9, idx)) {
            a.semantic = "NORMAL" + std::to_string(idx);
            a.fixedSemantic = true;
        } else if (a.name.rfind("in_Colour", 0) == 0 && parseOptionalIndex(a.name, 9, idx)) {
            a.semantic = "COLOR" + std::to_string(idx);
            a.fixedSemantic = true;
        } else if (a.name.rfind("in_Color", 0) == 0 && parseOptionalIndex(a.name, 8, idx)) {
            a.semantic = "COLOR" + std::to_string(idx);
            a.fixedSemantic = true;
        } else if (a.name.rfind("in_TextureCoord", 0) == 0 && parseOptionalIndex(a.name, 15, idx)) {
            a.semantic = "TEXCOORD" + std::to_string(idx);
            a.fixedSemantic = true;
            usedTexCoords.insert(idx);
        }
    }
    int nextTex = 0;
    for (auto& a : attrs) {
        if (a.fixedSemantic) continue;
        while (usedTexCoords.count(nextTex)) ++nextTex;
        a.semantic = "TEXCOORD" + std::to_string(nextTex);
        usedTexCoords.insert(nextTex);
    }
}

struct VaryingInfo {
    std::string name;
    const TType* type = nullptr;
};

struct GlobalVarInfo {
    std::string name;
    long long id = 0;
    const TType* type = nullptr;
    TStorageQualifier storage = EvqGlobal;
    const TIntermSymbol* symbolNode = nullptr;
};

// Stage-level analysis: collects functions, reachability from main(), used IO/uniforms/builtins.
struct StageAnalysis {
    EShLanguage stage = EShLangVertex;
    std::vector<TIntermAggregate*> allFunctions;
    std::vector<TIntermNode*> globalInitStmts;
    std::unordered_map<std::string, TIntermAggregate*> funcByMangled;
    std::unordered_set<std::string> reachableMangled;

    std::map<std::string, const TType*> attributes; // VS EvqVaryingIn
    std::map<std::string, const TType*> varyings;   // VS EvqVaryingOut / FS EvqVaryingIn
    std::map<std::string, const TType*> uniforms;   // EvqUniform (non-sampler)
    std::map<std::string, const TType*> samplers;   // EvqUniform (sampler)
    std::map<long long, GlobalVarInfo> globals;     // EvqGlobal
    std::unordered_set<std::string> referencedVaryings;
    std::unordered_set<std::string> referencedUniforms;
    std::unordered_set<std::string> referencedSamplers;
    std::unordered_set<std::string> referencedAttributes;

    bool usesPosition = false;
    bool usesPointSize = false;
    bool usesFragColor = false;
    bool usesFragData = false;
    int maxFragDataIndex = -1;
    bool usesFragCoord = false;
    bool usesFrontFacing = false;
    bool usesPointCoord = false;
    bool usesFragDepth = false;
};

class CallAndRefCollector : public TIntermTraverser {
public:
    CallAndRefCollector(StageAnalysis& analysis, std::vector<std::string>& outCalls)
        : m_analysis(analysis), m_calls(outCalls) {}

    bool visitAggregate(TVisit, TIntermAggregate* node) override {
        if (node->getOp() == EOpFunctionCall) {
            m_calls.emplace_back(node->getName().c_str());
        }
        return true;
    }

    bool visitBinary(TVisit, TIntermBinary* node) override {
        if (node->getOp() == EOpIndexDirect) {
            if (const auto* sym = node->getLeft()->getAsSymbolNode()) {
                if (sym->getQualifier().builtIn == EbvFragData) {
                    m_analysis.usesFragData = true;
                    if (const auto* cu = node->getRight()->getAsConstantUnion()) {
                        const int idx = cu->getConstArray()[0].getIConst();
                        m_analysis.maxFragDataIndex = (std::max)(m_analysis.maxFragDataIndex, idx);
                    }
                }
            }
        }
        return true;
    }

    void visitSymbol(TIntermSymbol* sym) override {
        const TQualifier& q = sym->getQualifier();
        const std::string name(sym->getName().c_str());
        switch (q.builtIn) {
        case EbvPosition:   m_analysis.usesPosition = true; return;
        case EbvPointSize:  m_analysis.usesPointSize = true; return;
        case EbvFragColor:  m_analysis.usesFragColor = true; return;
        case EbvFragData:
            m_analysis.usesFragData = true;
            if (m_analysis.maxFragDataIndex < 0) m_analysis.maxFragDataIndex = 0;
            return;
        case EbvFragCoord:  m_analysis.usesFragCoord = true; return;
        case EbvFace:       m_analysis.usesFrontFacing = true; return;
        case EbvPointCoord: m_analysis.usesPointCoord = true; return;
        case EbvFragDepth:  m_analysis.usesFragDepth = true; return;
        default: break;
        }
        if (q.storage == EvqUniform) {
            if (sym->getType().getBasicType() == EbtSampler) {
                m_analysis.samplers[name] = &sym->getType();
                m_analysis.referencedSamplers.insert(name);
            } else {
                m_analysis.uniforms[name] = &sym->getType();
                m_analysis.referencedUniforms.insert(name);
            }
        } else if (q.storage == EvqVaryingIn) {
            if (m_analysis.stage == EShLangVertex) {
                m_analysis.attributes[name] = &sym->getType();
                m_analysis.referencedAttributes.insert(name);
            } else {
                m_analysis.varyings[name] = &sym->getType();
                m_analysis.referencedVaryings.insert(name);
            }
        } else if (q.storage == EvqVaryingOut) {
            if (m_analysis.stage == EShLangVertex) {
                m_analysis.varyings[name] = &sym->getType();
                m_analysis.referencedVaryings.insert(name);
            }
        } else if (q.storage == EvqGlobal) {
            auto& g = m_analysis.globals[sym->getId()];
            g.name = name;
            g.id = sym->getId();
            g.type = &sym->getType();
            g.storage = EvqGlobal;
            g.symbolNode = sym;
        }
    }

private:
    StageAnalysis& m_analysis;
    std::vector<std::string>& m_calls;
};

StageAnalysis analyzeStage(TIntermNode* root, EShLanguage stage) {
    StageAnalysis a;
    a.stage = stage;
    if (!root) return a;

    // Top-level root is either EOpSequence or a single EOpFunction.
    std::vector<TIntermNode*> topNodes;
    if (auto* agg = root->getAsAggregate(); agg && agg->getOp() == EOpSequence) {
        for (TIntermNode* child : agg->getSequence()) {
            topNodes.push_back(child);
        }
    } else {
        topNodes.push_back(root);
    }

    for (TIntermNode* node : topNodes) {
        if (!node) continue;
        if (auto* agg = node->getAsAggregate()) {
            if (agg->getOp() == EOpFunction) {
                a.allFunctions.push_back(agg);
                a.funcByMangled[agg->getName().c_str()] = agg;
                continue;
            }
            if (agg->getOp() == EOpLinkerObjects) {
                for (TIntermNode* item : agg->getSequence()) {
                    if (auto* sym = item->getAsSymbolNode()) {
                        const TQualifier& q = sym->getQualifier();
                        const std::string name(sym->getName().c_str());
                        if (q.builtIn != EbvNone) continue;
                        if (q.storage == EvqVaryingIn) {
                            if (stage == EShLangVertex) a.attributes[name] = &sym->getType();
                            else a.varyings[name] = &sym->getType();
                        } else if (q.storage == EvqVaryingOut) {
                            if (stage == EShLangVertex) a.varyings[name] = &sym->getType();
                        } else if (q.storage == EvqUniform) {
                            if (sym->getType().getBasicType() == EbtSampler) a.samplers[name] = &sym->getType();
                            else a.uniforms[name] = &sym->getType();
                        }
                    }
                }
                continue;
            }
        }
        // Any other top-level node is a global variable initializer expression/sequence.
        a.globalInitStmts.push_back(node);
    }

    // BFS reachability from main() and global variable initializers.
    std::vector<std::string> queue;
    for (TIntermNode* initNode : a.globalInitStmts) {
        std::vector<std::string> calls;
        CallAndRefCollector collector(a, calls);
        initNode->traverse(&collector);
        for (const std::string& callee : calls) {
            if (a.funcByMangled.count(callee) && a.reachableMangled.insert(callee).second) {
                queue.push_back(callee);
            }
        }
    }
    for (TIntermAggregate* fn : a.allFunctions) {
        if (baseFunctionName(fn->getName()) == "main") {
            const std::string mangled(fn->getName().c_str());
            if (a.reachableMangled.insert(mangled).second) {
                queue.push_back(mangled);
            }
        }
    }
    for (size_t qi = 0; qi < queue.size(); ++qi) {
        auto it = a.funcByMangled.find(queue[qi]);
        if (it == a.funcByMangled.end()) continue;
        std::vector<std::string> calls;
        CallAndRefCollector collector(a, calls);
        it->second->traverse(&collector);
        for (const std::string& callee : calls) {
            if (a.funcByMangled.count(callee) && a.reachableMangled.insert(callee).second) {
                queue.push_back(callee);
            }
        }
    }
    return a;
}

// Local temporary variable collector for a single function body (ensures every
// local variable has a clean HLSL declaration and unique disambiguated name).
struct LocalVarInfo {
    long long id = 0;
    std::string glslName;
    std::string hlslName;
    const TType* type = nullptr;
};

class LocalVarCollector : public TIntermTraverser {
public:
    LocalVarCollector(const std::unordered_set<long long>& paramIds,
                      std::vector<LocalVarInfo>& locals,
                      std::unordered_map<long long, std::string>& idToName,
                      std::unordered_map<std::string, int>& usedNames)
        : m_paramIds(paramIds)
        , m_locals(locals)
        , m_idToName(idToName)
        , m_usedNames(usedNames) {}

    void visitSymbol(TIntermSymbol* sym) override {
        const TQualifier& q = sym->getQualifier();
        if (q.builtIn != EbvNone) return;
        if (q.storage != EvqTemporary) return;
        const long long id = sym->getId();
        if (m_paramIds.count(id) || m_idToName.count(id)) return;

        const std::string raw(sym->getName().c_str());
        const std::string base = decorateName(raw);
        int& count = m_usedNames[base];
        std::string unique = (count == 0) ? base : (base + "_" + std::to_string(count));
        ++count;

        m_idToName[id] = unique;
        m_locals.push_back(LocalVarInfo{id, raw, unique, &sym->getType()});
    }

private:
    const std::unordered_set<long long>& m_paramIds;
    std::vector<LocalVarInfo>& m_locals;
    std::unordered_map<long long, std::string>& m_idToName;
    std::unordered_map<std::string, int>& m_usedNames;
};

// Main HLSL9 emitter for one shader stage (Vertex or Fragment).
class GmsHlsl9StageEmitter {
public:
    GmsHlsl9StageEmitter(EShLanguage stage,
                         const StageAnalysis& self,
                         const std::vector<VaryingInfo>& linkedVaryings,
                         bool linkFragCoord,
                         bool linkPointSize)
        : m_stage(stage)
        , m_self(self)
        , m_linkedVaryings(linkedVaryings)
        , m_linkFragCoord(linkFragCoord)
        , m_linkPointSize(linkPointSize) {}

    std::string generate() {
        // Emit all reachable function bodies first so we collect every referenced
        // struct definition and on-demand helper (constructors, mod, atan2, etc.).
        std::vector<TIntermAggregate*> orderedFns;
        TIntermAggregate* mainFn = nullptr;
        for (TIntermAggregate* fn : m_self.allFunctions) {
            const std::string mangled(fn->getName().c_str());
            if (!m_self.reachableMangled.count(mangled)) continue;
            if (baseFunctionName(fn->getName()) == "main") {
                mainFn = fn;
            } else {
                orderedFns.push_back(fn);
            }
        }
        if (mainFn) orderedFns.push_back(mainFn);

        // Pre-register struct types referenced by IO/uniforms/globals.
        for (const auto& [nm, t] : m_self.attributes) registerStructType(*t);
        for (const auto& [nm, t] : m_self.varyings) registerStructType(*t);
        for (const auto& [nm, t] : m_self.uniforms) {
            if (m_self.referencedUniforms.count(nm)) registerStructType(*t);
        }
        for (const auto& [id, g] : m_self.globals) registerStructType(*g.type);

        // Build function prototypes & definitions.
        std::ostringstream protoStream;
        std::ostringstream bodyStream;
        for (TIntermAggregate* fn : orderedFns) {
            const bool isMain = (fn == mainFn);
            if (!isMain) {
                emitFunctionSignature(protoStream, fn, false);
                protoStream << ";\n";
            }
            emitFunctionDefinition(bodyStream, fn, isMain);
            bodyStream << "\n";
        }

        // Assemble final HLSL9 source in canonical section order.
        std::ostringstream out;

        // 1. Struct definitions
        for (const std::string& def : m_structDefs) {
            out << def << "\n";
        }

        // 2. On-demand helper functions (constructors, mod, atan2, struct ==, etc.)
        for (const std::string& h : m_helperDefs) {
            out << h << "\n";
        }

        // 3. Stage static IO variables
        std::vector<AttrSemanticInfo> vsAttrs;
        if (m_stage == EShLangVertex) {
            out << "// Attributes\n";
            for (const auto& [nm, t] : m_self.attributes) {
                if (!m_self.referencedAttributes.count(nm)) continue;
                vsAttrs.push_back(AttrSemanticInfo{nm, t, {}, false});
                out << "static " << hlslTypeName(*t) << " " << decorateName(nm) << arraySuffix(*t)
                    << " = " << zeroInitForType(*t) << ";\n";
            }
            assignGmsAttributeSemantics(vsAttrs);
            out << "\nstatic float4 gl_Position = float4(0.0, 0.0, 0.0, 0.0);\n";
            if (m_linkPointSize || m_self.usesPointSize) {
                out << "static float gl_PointSize = 1.0;\n";
            }
            out << "\n// Varyings\n";
            for (const auto& [nm, t] : m_self.varyings) {
                if (!m_self.referencedVaryings.count(nm)) continue;
                out << "static " << hlslTypeName(*t) << " " << decorateName(nm) << arraySuffix(*t)
                    << " = " << zeroInitForType(*t) << ";\n";
            }
        } else {
            out << "// Varyings\n";
            for (const auto& [nm, t] : m_self.varyings) {
                if (!m_self.referencedVaryings.count(nm)) continue;
                out << "static " << hlslTypeName(*t) << " " << decorateName(nm) << arraySuffix(*t)
                    << " = " << zeroInitForType(*t) << ";\n";
            }
            const int colorSlots = m_self.usesFragData ? (std::max)(1, m_self.maxFragDataIndex + 1) : 1;
            out << "\nstatic float4 gl_Color[" << colorSlots << "] = {\n";
            for (int i = 0; i < colorSlots; ++i) {
                out << "    float4(0.0, 0.0, 0.0, 0.0)" << (i + 1 < colorSlots ? "," : "") << "\n";
            }
            out << "};\n";
            if (m_self.usesFragCoord) {
                out << "static float4 gl_FragCoord = float4(0.0, 0.0, 0.0, 0.0);\n";
            }
            if (m_self.usesFrontFacing) {
                out << "static bool gl_FrontFacing = false;\n";
            }
            if (m_self.usesPointCoord) {
                out << "static float2 gl_PointCoord = float2(0.0, 0.0);\n";
            }
            if (m_self.usesFragDepth) {
                out << "static float gl_Depth = 0.0;\n";
            }
        }

        // 4. Non-const user globals
        if (!m_self.globals.empty()) {
            out << "\n// Globals\n";
            for (const auto& [id, g] : m_self.globals) {
                out << "static " << hlslTypeName(*g.type) << " " << decorateName(g.name) << arraySuffix(*g.type);
                if (g.symbolNode && !g.symbolNode->getConstArray().empty()) {
                    size_t idx = 0;
                    out << " = " << emitConstValue(*g.type, g.symbolNode->getConstArray(), idx);
                } else if (!g.type->isArray()) {
                    out << " = " << zeroInitForType(*g.type);
                }
                out << ";\n";
            }
        }

        // 5. Uniforms & samplers with ANGLE-compatible register layout
        out << "\n";
        if (m_stage == EShLangVertex) {
            out << "uniform float4 dx_ViewAdjust : register(c1);\n";
            int cReg = 2;
            int sReg = 0;
            for (const auto& [nm, t] : m_self.uniforms) {
                if (!m_self.referencedUniforms.count(nm)) continue;
                out << "uniform " << hlslTypeName(*t) << " " << decorateName(nm) << arraySuffix(*t)
                    << " : register(c" << cReg << ");\n";
                cReg += countUniformRegisterSlots(*t);
            }
            for (const auto& [nm, t] : m_self.samplers) {
                if (!m_self.referencedSamplers.count(nm)) continue;
                out << "uniform " << hlslTypeName(*t) << " " << decorateName(nm) << arraySuffix(*t)
                    << " : register(s" << sReg << ");\n";
                sReg += countUniformRegisterSlots(*t);
            }
        } else {
            if (m_self.usesFragCoord) {
                out << "uniform float4 dx_ViewCoords : register(c1);\n";
            }
            if (m_self.usesFragCoord || m_self.usesFrontFacing) {
                out << "uniform float3 dx_DepthFront : register(c2);\n";
            }
            int cReg = 3;
            int sReg = 0;
            for (const auto& [nm, t] : m_self.uniforms) {
                if (!m_self.referencedUniforms.count(nm)) continue;
                out << "uniform " << hlslTypeName(*t) << " " << decorateName(nm) << arraySuffix(*t)
                    << " : register(c" << cReg << ");\n";
                cReg += countUniformRegisterSlots(*t);
            }
            for (const auto& [nm, t] : m_self.samplers) {
                if (!m_self.referencedSamplers.count(nm)) continue;
                out << "uniform " << hlslTypeName(*t) << " " << decorateName(nm) << arraySuffix(*t)
                    << " : register(s" << sReg << ");\n";
                sReg += countUniformRegisterSlots(*t);
            }
        }
        out << "\n";

        // 6. Forward prototypes & translated user functions + gl_main()
        out << protoStream.str();
        if (!protoStream.str().empty()) out << "\n";
        out << bodyStream.str();

        // 7. Entry point wrapper (VS_INPUT/VS_OUTPUT or PS_INPUT/PS_OUTPUT + main())
        if (m_stage == EShLangVertex) {
            emitVertexEntryPoint(out, vsAttrs);
        } else {
            emitFragmentEntryPoint(out);
        }

        return out.str();
    }

private:
    // --- Struct registration ---
    std::string registerStructType(const TType& t) {
        if (!t.isStruct() || !t.getStruct()) return {};
        const std::string raw(t.getTypeName().c_str());
        const std::string hlslName = decorateName(raw);
        if (m_registeredStructs.insert(hlslName).second) {
            // Register nested structs first so HLSL sees dependencies before use.
            for (const TTypeLoc& member : *t.getStruct()) {
                if (member.type && member.type->isStruct()) {
                    registerStructType(*member.type);
                }
            }
            std::ostringstream ss;
            ss << "struct " << hlslName << "\n{\n";
            for (const TTypeLoc& member : *t.getStruct()) {
                if (!member.type) continue;
                const std::string fname = decorateName(member.type->getFieldName().c_str());
                ss << "    " << hlslTypeName(*member.type) << " " << fname << arraySuffix(*member.type) << ";\n";
            }
            ss << "};\n";
            m_structDefs.push_back(ss.str());
        }
        return hlslName;
    }

    std::string hlslTypeName(const TType& t) {
        if (t.getBasicType() == EbtSampler) {
            return hlslSamplerType(t.getSampler());
        }
        if (t.isStruct()) {
            return registerStructType(t);
        }
        const std::string scalar = hlslScalarType(t.getBasicType());
        if (t.isMatrix()) {
            return scalar + std::to_string(t.getMatrixCols()) + "x" + std::to_string(t.getMatrixRows());
        }
        if (t.isVector()) {
            return scalar + std::to_string(t.getVectorSize());
        }
        return scalar;
    }

    std::string zeroInitForType(const TType& t) {
        if (t.isArray()) return "{0}";
        return "(" + hlslTypeName(t) + ")0";
    }

    // --- On-demand helper registration ---
    void addHelperOnce(const std::string& key, const std::string& code) {
        if (m_helperKeys.insert(key).second) {
            m_helperDefs.push_back(code);
        }
    }

    std::string ensureModHelper(const TType& t) {
        const std::string ty = hlslTypeName(t);
        const std::string fn = "gl_mod_" + mangleTypeTag(t);
        addHelperOnce(fn,
            ty + " " + fn + "(" + ty + " x, " + ty + " y) { return x - y * floor(x / y); }\n");
        return fn;
    }

    std::string ensureAtan2Helper(const TType& t) {
        const std::string ty = hlslTypeName(t);
        const std::string fn = "gl_atan2_" + mangleTypeTag(t);
        if (t.isScalar()) {
            addHelperOnce(fn,
                ty + " " + fn + "(" + ty + " y, " + ty + " x) { if (x == 0.0 && y == 0.0) x = 1.0; return atan2(y, x); }\n");
        } else {
            addHelperOnce(fn,
                ty + " " + fn + "(" + ty + " y, " + ty + " x) { return atan2(y, x); }\n");
        }
        return fn;
    }

    std::string ensureStructEqHelper(const TType& t, bool isNotEqual) {
        const std::string st = hlslTypeName(t);
        const std::string fn = (isNotEqual ? "gl_neq_" : "gl_eq_") + st;
        if (m_helperKeys.insert(fn).second && t.getStruct()) {
            std::ostringstream ss;
            ss << "bool " << fn << "(" << st << " a, " << st << " b) { return ";
            bool first = true;
            for (const TTypeLoc& m : *t.getStruct()) {
                if (!m.type) continue;
                if (!first) ss << (isNotEqual ? " || " : " && ");
                first = false;
                const std::string fld = decorateName(m.type->getFieldName().c_str());
                if (m.type->isStruct()) {
                    const std::string sub = ensureStructEqHelper(*m.type, isNotEqual);
                    ss << sub << "(a." << fld << ", b." << fld << ")";
                } else if (m.type->isVector() || m.type->isMatrix()) {
                    ss << (isNotEqual ? "any(a." : "all(a.") << fld
                       << (isNotEqual ? " != b." : " == b.") << fld << ")";
                } else {
                    ss << "(a." << fld << (isNotEqual ? " != b." : " == b.") << fld << ")";
                }
            }
            if (first) ss << (isNotEqual ? "false" : "true");
            ss << "; }\n";
            m_helperDefs.push_back(ss.str());
        }
        return fn;
    }

    // Generate an exact GLSL constructor helper for struct, vector, or matrix types.
    std::string ensureConstructorHelper(const TType& dst, const std::vector<const TType*>& argTypes) {
        std::string key = "gl_ctor_" + mangleTypeTag(dst);
        for (const TType* at : argTypes) {
            key += "_" + mangleTypeTag(*at);
        }
        if (!m_helperKeys.insert(key).second) {
            return key;
        }

        const std::string dstTy = hlslTypeName(dst);
        std::ostringstream ss;
        ss << dstTy << " " << key << "(";
        for (size_t i = 0; i < argTypes.size(); ++i) {
            if (i > 0) ss << ", ";
            ss << hlslTypeName(*argTypes[i]) << " x" << i << arraySuffix(*argTypes[i]);
        }
        ss << ")\n{\n";

        if (dst.isStruct() && dst.getStruct()) {
            ss << "    " << dstTy << " s = " << zeroInitForType(dst) << ";\n";
            const auto& members = *dst.getStruct();
            for (size_t i = 0; i < members.size() && i < argTypes.size(); ++i) {
                if (!members[i].type) continue;
                ss << "    s." << decorateName(members[i].type->getFieldName().c_str()) << " = x" << i << ";\n";
            }
            ss << "    return s;\n";
        } else if (dst.isVector()) {
            const int N = dst.getVectorSize();
            const std::string elemCast = "(" + hlslScalarType(dst.getBasicType()) + ")";
            if (argTypes.size() == 1 && argTypes[0]->isScalar()) {
                ss << "    return " << dstTy << "(";
                for (int i = 0; i < N; ++i) {
                    if (i > 0) ss << ", ";
                    ss << elemCast << "x0";
                }
                ss << ");\n";
            } else {
                std::vector<std::string> comps;
                comps.reserve(N + 4);
                static constexpr char kSwiz[4] = {'x', 'y', 'z', 'w'};
                for (size_t i = 0; i < argTypes.size() && static_cast<int>(comps.size()) < N; ++i) {
                    const TType& at = *argTypes[i];
                    const std::string arg = "x" + std::to_string(i);
                    if (at.isMatrix()) {
                        for (int c = 0; c < at.getMatrixCols() && static_cast<int>(comps.size()) < N; ++c) {
                            for (int r = 0; r < at.getMatrixRows() && static_cast<int>(comps.size()) < N; ++r) {
                                comps.push_back(arg + "[" + std::to_string(c) + "][" + std::to_string(r) + "]");
                            }
                        }
                    } else if (at.isVector()) {
                        for (int k = 0; k < at.getVectorSize() && static_cast<int>(comps.size()) < N; ++k) {
                            comps.push_back(arg + "." + kSwiz[k]);
                        }
                    } else {
                        comps.push_back(arg);
                    }
                }
                ss << "    return " << dstTy << "(";
                for (int i = 0; i < N; ++i) {
                    if (i > 0) ss << ", ";
                    if (i < static_cast<int>(comps.size())) {
                        ss << elemCast << "(" << comps[i] << ")";
                    } else {
                        ss << elemCast << "0";
                    }
                }
                ss << ");\n";
            }
        } else if (dst.isMatrix()) {
            const int C = dst.getMatrixCols();
            const int R = dst.getMatrixRows();
            const std::string elemCast = "(" + hlslScalarType(dst.getBasicType()) + ")";
            if (argTypes.size() == 1 && argTypes[0]->isScalar()) {
                // GLSL matN(s) constructs a diagonal matrix with s on the diagonal.
                ss << "    return " << dstTy << "(";
                for (int c = 0; c < C; ++c) {
                    for (int r = 0; r < R; ++r) {
                        if (c > 0 || r > 0) ss << ", ";
                        ss << ((c == r) ? (elemCast + "x0") : "0.0");
                    }
                }
                ss << ");\n";
            } else if (argTypes.size() == 1 && argTypes[0]->isMatrix()) {
                const int sC = argTypes[0]->getMatrixCols();
                const int sR = argTypes[0]->getMatrixRows();
                ss << "    return " << dstTy << "(";
                for (int c = 0; c < C; ++c) {
                    for (int r = 0; r < R; ++r) {
                        if (c > 0 || r > 0) ss << ", ";
                        if (c < sC && r < sR) {
                            ss << elemCast << "(x0[" << c << "][" << r << "])";
                        } else {
                            ss << ((c == r) ? "1.0" : "0.0");
                        }
                    }
                }
                ss << ");\n";
            } else {
                const int total = C * R;
                std::vector<std::string> comps;
                comps.reserve(total + 4);
                static constexpr char kSwiz[4] = {'x', 'y', 'z', 'w'};
                for (size_t i = 0; i < argTypes.size() && static_cast<int>(comps.size()) < total; ++i) {
                    const TType& at = *argTypes[i];
                    const std::string arg = "x" + std::to_string(i);
                    if (at.isMatrix()) {
                        for (int c = 0; c < at.getMatrixCols() && static_cast<int>(comps.size()) < total; ++c) {
                            for (int r = 0; r < at.getMatrixRows() && static_cast<int>(comps.size()) < total; ++r) {
                                comps.push_back(arg + "[" + std::to_string(c) + "][" + std::to_string(r) + "]");
                            }
                        }
                    } else if (at.isVector()) {
                        for (int k = 0; k < at.getVectorSize() && static_cast<int>(comps.size()) < total; ++k) {
                            comps.push_back(arg + "." + kSwiz[k]);
                        }
                    } else {
                        comps.push_back(arg);
                    }
                }
                ss << "    return " << dstTy << "(";
                for (int i = 0; i < total; ++i) {
                    if (i > 0) ss << ", ";
                    if (i < static_cast<int>(comps.size())) {
                        ss << elemCast << "(" << comps[i] << ")";
                    } else {
                        ss << "0.0";
                    }
                }
                ss << ");\n";
            }
        } else {
            // Scalar constructor fallback
            ss << "    return (" << dstTy << ")x0;\n";
        }

        ss << "}\n";
        m_helperDefs.push_back(ss.str());
        return key;
    }

    // --- Constant emission ---
    std::string emitScalarConst(const TConstUnion& cu, TBasicType targetType) {
        switch (cu.getType()) {
        case EbtBool:
            return cu.getBConst() ? "true" : "false";
        case EbtInt:
            if (targetType == EbtFloat || targetType == EbtDouble) {
                return emitFloatLiteral(static_cast<double>(cu.getIConst()));
            }
            return std::to_string(cu.getIConst());
        case EbtUint:
            if (targetType == EbtFloat || targetType == EbtDouble) {
                return emitFloatLiteral(static_cast<double>(cu.getUConst()));
            }
            return std::to_string(static_cast<int>(cu.getUConst()));
        case EbtDouble:
        case EbtFloat:
            if (targetType == EbtInt || targetType == EbtUint) {
                return std::to_string(static_cast<int>(cu.getDConst()));
            }
            return emitFloatLiteral(cu.getDConst());
        default:
            return "0";
        }
    }

    std::string emitConstValue(const TType& t, const TConstUnionArray& arr, size_t& cursor, bool ignoreArray = false) {
        if (!ignoreArray && t.isArray() && t.getArraySizes()) {
            const int len = t.getOuterArraySize();
            std::string s = "{";
            for (int i = 0; i < len; ++i) {
                if (i > 0) s += ", ";
                s += emitConstValue(t, arr, cursor, true);
            }
            s += "}";
            return s;
        }
        if (t.isStruct() && t.getStruct()) {
            std::vector<const TType*> ftypes;
            std::vector<std::string> fvals;
            for (const TTypeLoc& m : *t.getStruct()) {
                if (!m.type) continue;
                ftypes.push_back(m.type);
                fvals.push_back(emitConstValue(*m.type, arr, cursor));
            }
            const std::string ctor = ensureConstructorHelper(t, ftypes);
            std::string s = ctor + "(";
            for (size_t i = 0; i < fvals.size(); ++i) {
                if (i > 0) s += ", ";
                s += fvals[i];
            }
            s += ")";
            return s;
        }
        if (t.isMatrix()) {
            const int total = t.getMatrixCols() * t.getMatrixRows();
            std::string s = hlslTypeName(t) + "(";
            for (int i = 0; i < total; ++i) {
                if (i > 0) s += ", ";
                if (cursor < static_cast<size_t>(arr.size())) {
                    s += emitScalarConst(arr[cursor++], t.getBasicType());
                } else {
                    s += "0.0";
                }
            }
            s += ")";
            return s;
        }
        if (t.isVector()) {
            const int n = t.getVectorSize();
            std::string s = hlslTypeName(t) + "(";
            for (int i = 0; i < n; ++i) {
                if (i > 0) s += ", ";
                if (cursor < static_cast<size_t>(arr.size())) {
                    s += emitScalarConst(arr[cursor++], t.getBasicType());
                } else {
                    s += "0.0";
                }
            }
            s += ")";
            return s;
        }
        if (cursor < static_cast<size_t>(arr.size())) {
            return emitScalarConst(arr[cursor++], t.getBasicType());
        }
        return "0";
    }

    // --- Function emission ---
    void emitFunctionSignature(std::ostringstream& out, TIntermAggregate* fn, bool isMain) {
        const std::string retTy = hlslTypeName(fn->getType());
        const std::string fnName = isMain ? "gl_main" : decorateName(baseFunctionName(fn->getName()));
        out << retTy << " " << fnName << "(";
        const TIntermSequence& seq = fn->getSequence();
        if (!seq.empty()) {
            if (auto* params = seq[0]->getAsAggregate(); params && params->getOp() == EOpParameters) {
                const TIntermSequence& pseq = params->getSequence();
                for (size_t i = 0; i < pseq.size(); ++i) {
                    if (i > 0) out << ", ";
                    if (auto* psym = pseq[i]->getAsSymbolNode()) {
                        const TStorageQualifier sq = psym->getQualifier().storage;
                        if (sq == EvqOut) out << "out ";
                        else if (sq == EvqInOut) out << "inout ";
                        else out << "in ";
                        out << hlslTypeName(psym->getType()) << " ";
                        std::string pname(psym->getName().c_str());
                        if (pname.empty()) pname = "param_" + std::to_string(i);
                        out << decorateName(pname) << arraySuffix(psym->getType());
                    }
                }
            }
        }
        out << ")";
    }

    void emitFunctionDefinition(std::ostringstream& out, TIntermAggregate* fn, bool isMain) {
        m_localIdToName.clear();
        std::unordered_set<long long> paramIds;
        std::unordered_map<std::string, int> usedNames;

        const TIntermSequence& seq = fn->getSequence();
        if (!seq.empty()) {
            if (auto* params = seq[0]->getAsAggregate(); params && params->getOp() == EOpParameters) {
                for (size_t i = 0; i < params->getSequence().size(); ++i) {
                    if (auto* psym = params->getSequence()[i]->getAsSymbolNode()) {
                        std::string pname(psym->getName().c_str());
                        if (pname.empty()) pname = "param_" + std::to_string(i);
                        const std::string hname = decorateName(pname);
                        paramIds.insert(psym->getId());
                        m_localIdToName[psym->getId()] = hname;
                        usedNames[hname]++;
                    }
                }
            }
        }

        // Collect & hoist all EvqTemporary local variables in this function body so
        // every local has an explicit HLSL9 declaration and shadowed names never collide.
        std::vector<LocalVarInfo> locals;
        if (seq.size() >= 2 && seq[1]) {
            LocalVarCollector lvc(paramIds, locals, m_localIdToName, usedNames);
            seq[1]->traverse(&lvc);
        }

        emitFunctionSignature(out, fn, isMain);
        out << "\n{\n";
        for (const LocalVarInfo& lv : locals) {
            out << "    " << hlslTypeName(*lv.type) << " " << lv.hlslName << arraySuffix(*lv.type);
            if (!lv.type->isArray()) {
                out << " = " << zeroInitForType(*lv.type);
            }
            out << ";\n";
        }
        if (isMain) {
            for (TIntermNode* initNode : m_self.globalInitStmts) {
                emitStatement(out, initNode, 1);
            }
        }
        if (seq.size() >= 2 && seq[1]) {
            emitStatement(out, seq[1], 1);
        }
        out << "}\n";
    }

    // --- Statement emission ---
    static void indent(std::ostringstream& out, int depth) {
        for (int i = 0; i < depth; ++i) out << "    ";
    }

    void emitSequenceStatements(std::ostringstream& out, const TIntermSequence& seq, int depth) {
        for (size_t i = 0; i < seq.size(); ++i) {
            TIntermNode* stmt = seq[i];
            if (!stmt) continue;

            // Pattern: initAssign immediately followed by test-first TIntermLoop -> emit idiomatic `for (init; cond; term)`
            // so D3D9 SM3.0 loop unroller recognizes constant-bounded loops cleanly.
            if (i + 1 < seq.size() && seq[i + 1] && seq[i + 1]->getAsLoopNode()) {
                auto* loop = seq[i + 1]->getAsLoopNode();
                auto* initBin = stmt->getAsBinaryNode();
                if (loop->testFirst() && loop->getTerminal() && initBin && initBin->getOp() == EOpAssign) {
                    emitForLoopWithInit(out, initBin, loop, depth);
                    ++i;
                    continue;
                }
            }
            emitStatement(out, stmt, depth);
        }
    }

    void emitForLoopWithInit(std::ostringstream& out, TIntermBinary* initBin, TIntermLoop* loop, int depth) {
        indent(out, depth);
        out << "for (" << emitExpr(initBin, false) << "; ";
        if (loop->getTest()) {
            out << emitExpr(loop->getTestExpr(), false);
        }
        out << "; ";
        if (loop->getTerminal()) {
            out << emitExpr(loop->getTerminal(), false);
        }
        out << ")\n";
        indent(out, depth);
        out << "{\n";
        if (loop->getBody()) {
            emitStatement(out, loop->getBody(), depth + 1);
        }
        indent(out, depth);
        out << "}\n";
    }

    void emitStatement(std::ostringstream& out, TIntermNode* node, int depth) {
        if (!node) return;

        if (auto* agg = node->getAsAggregate()) {
            if (agg->getOp() == EOpSequence || agg->getOp() == EOpScope) {
                emitSequenceStatements(out, agg->getSequence(), depth);
                return;
            }
        }
        if (auto* vdecl = node->getAsVariableDecl()) {
            if (vdecl->getInitNode()) {
                emitStatement(out, vdecl->getInitNode(), depth);
            }
            return;
        }
        if (auto* sel = node->getAsSelectionNode()) {
            if (sel->getType().getBasicType() == EbtVoid) {
                indent(out, depth);
                out << "if (" << emitExpr(sel->getCondition(), false) << ")\n";
                indent(out, depth);
                out << "{\n";
                if (sel->getTrueBlock()) emitStatement(out, sel->getTrueBlock(), depth + 1);
                indent(out, depth);
                out << "}\n";
                if (sel->getFalseBlock()) {
                    indent(out, depth);
                    out << "else\n";
                    indent(out, depth);
                    out << "{\n";
                    emitStatement(out, sel->getFalseBlock(), depth + 1);
                    indent(out, depth);
                    out << "}\n";
                }
                return;
            }
        }
        if (auto* loop = node->getAsLoopNode()) {
            if (loop->testFirst()) {
                indent(out, depth);
                if (loop->getTerminal()) {
                    out << "for (; ";
                    if (loop->getTest()) out << emitExpr(loop->getTestExpr(), false);
                    out << "; " << emitExpr(loop->getTerminal(), false) << ")\n";
                } else {
                    out << "while (";
                    out << (loop->getTest() ? emitExpr(loop->getTestExpr(), false) : std::string("true"));
                    out << ")\n";
                }
                indent(out, depth);
                out << "{\n";
                if (loop->getBody()) emitStatement(out, loop->getBody(), depth + 1);
                indent(out, depth);
                out << "}\n";
            } else {
                indent(out, depth);
                out << "do\n";
                indent(out, depth);
                out << "{\n";
                if (loop->getBody()) emitStatement(out, loop->getBody(), depth + 1);
                indent(out, depth);
                out << "} while (" << (loop->getTest() ? emitExpr(loop->getTestExpr(), false) : std::string("false"))
                    << ");\n";
            }
            return;
        }
        if (auto* br = node->getAsBranchNode()) {
            indent(out, depth);
            switch (br->getFlowOp()) {
            case EOpKill:
            case EOpTerminateInvocation:
            case EOpDemote:
                out << "discard;\n";
                break;
            case EOpBreak:
                out << "break;\n";
                break;
            case EOpContinue:
                out << "continue;\n";
                break;
            case EOpReturn:
                if (br->getExpression()) {
                    out << "return " << emitExpr(br->getExpression(), false) << ";\n";
                } else {
                    out << "return;\n";
                }
                break;
            case EOpCase:
                out << "case " << emitExpr(br->getExpression(), false) << ":\n";
                break;
            case EOpDefault:
                out << "default:\n";
                break;
            default:
                break;
            }
            return;
        }
        if (auto* sw = node->getAsSwitchNode()) {
            indent(out, depth);
            out << "switch (" << emitExpr(sw->getCondition()->getAsTyped(), false) << ")\n";
            indent(out, depth);
            out << "{\n";
            if (sw->getBody()) {
                emitStatement(out, sw->getBody(), depth + 1);
            }
            indent(out, depth);
            out << "}\n";
            return;
        }
        if (auto* typed = node->getAsTyped()) {
            const std::string expr = emitExpr(typed, false);
            if (!expr.empty()) {
                indent(out, depth);
                out << expr << ";\n";
            }
        }
    }

    // --- Expression emission ---
    std::string emitSymbol(TIntermSymbol* sym) {
        const TQualifier& q = sym->getQualifier();
        switch (q.builtIn) {
        case EbvPosition:   return "gl_Position";
        case EbvPointSize:  return "gl_PointSize";
        case EbvFragColor:  return "gl_Color[0]";
        case EbvFragData:   return "gl_Color";
        case EbvFragCoord:  return "gl_FragCoord";
        case EbvFace:       return "gl_FrontFacing";
        case EbvPointCoord: return "gl_PointCoord";
        case EbvFragDepth:  return "gl_Depth";
        default: break;
        }
        // Compile-time const symbol with constant array: emit folded value directly.
        if (q.storage == EvqConst && !sym->getConstArray().empty()) {
            size_t cursor = 0;
            return emitConstValue(sym->getType(), sym->getConstArray(), cursor);
        }
        if (auto it = m_localIdToName.find(sym->getId()); it != m_localIdToName.end()) {
            return it->second;
        }
        return decorateName(sym->getName().c_str());
    }

    std::string emitConstructor(const TType& dstType, const std::vector<TIntermTyped*>& args) {
        // Scalar constructor
        if (dstType.isScalar()) {
            const std::string castTy = hlslTypeName(dstType);
            if (args.empty()) return "(" + castTy + ")0";
            const TType& a0 = args[0]->getType();
            const std::string e0 = emitExpr(args[0], true);
            if (a0.isMatrix()) return "((" + castTy + ")(" + e0 + "[0][0]))";
            if (a0.isVector()) return "((" + castTy + ")(" + e0 + ".x))";
            return "((" + castTy + ")(" + e0 + "))";
        }
        // Vector, Matrix, or Struct constructor -> exact on-demand helper
        std::vector<const TType*> argTypes;
        argTypes.reserve(args.size());
        for (TIntermTyped* a : args) argTypes.push_back(&a->getType());
        const std::string helper = ensureConstructorHelper(dstType, argTypes);
        std::string s = helper + "(";
        for (size_t i = 0; i < args.size(); ++i) {
            if (i > 0) s += ", ";
            s += emitExpr(args[i], false);
        }
        s += ")";
        return s;
    }

    std::string emitTextureCall(TIntermAggregate* agg) {
        const TIntermSequence& seq = agg->getSequence();
        if (seq.size() < 2) return "float4(0.0, 0.0, 0.0, 0.0)";
        auto* samplerNode = seq[0]->getAsTyped();
        auto* coordNode = seq[1]->getAsTyped();
        const std::string s = emitExpr(samplerNode, false);
        const std::string c = emitExpr(coordNode, false);
        const bool isCube = (samplerNode->getType().getBasicType() == EbtSampler &&
                             samplerNode->getType().getSampler().dim == EsdCube);
        const TOperator op = agg->getOp();

        if (isCube) {
            if (op == EOpTextureLod && seq.size() >= 3) {
                return "texCUBElod(" + s + ", float4(" + c + ", " + emitExpr(seq[2]->getAsTyped(), false) + "))";
            }
            if (op == EOpTexture && seq.size() >= 3) {
                return "texCUBEbias(" + s + ", float4(" + c + ", " + emitExpr(seq[2]->getAsTyped(), false) + "))";
            }
            if (m_stage == EShLangVertex) {
                return "texCUBElod(" + s + ", float4(" + c + ", 0.0))";
            }
            return "texCUBE(" + s + ", " + c + ")";
        }

        // 2D sampler
        if (op == EOpTextureLod && seq.size() >= 3) {
            return "tex2Dlod(" + s + ", float4(" + c + ", 0.0, " + emitExpr(seq[2]->getAsTyped(), false) + "))";
        }
        if (op == EOpTextureProj) {
            const int cSize = coordNode->getType().getVectorSize();
            const std::string proj4 = (cSize == 3)
                ? ("float4((" + c + ").xy, 0.0, (" + c + ").z)")
                : c;
            if (seq.size() >= 3) {
                const std::string bias = emitExpr(seq[2]->getAsTyped(), false);
                const std::string div = (cSize == 3)
                    ? ("((" + c + ").xy / (" + c + ").z)")
                    : ("((" + c + ").xy / (" + c + ").w)");
                return "tex2Dbias(" + s + ", float4(" + div + ", 0.0, " + bias + "))";
            }
            return "tex2Dproj(" + s + ", " + proj4 + ")";
        }
        if (op == EOpTextureProjLod && seq.size() >= 3) {
            const int cSize = coordNode->getType().getVectorSize();
            const std::string div = (cSize == 3)
                ? ("((" + c + ").xy / (" + c + ").z)")
                : ("((" + c + ").xy / (" + c + ").w)");
            return "tex2Dlod(" + s + ", float4(" + div + ", 0.0, " + emitExpr(seq[2]->getAsTyped(), false) + "))";
        }
        if (op == EOpTexture && seq.size() >= 3) {
            return "tex2Dbias(" + s + ", float4(" + c + ", 0.0, " + emitExpr(seq[2]->getAsTyped(), false) + "))";
        }
        if (m_stage == EShLangVertex) {
            return "tex2Dlod(" + s + ", float4(" + c + ", 0.0, 0.0))";
        }
        return "tex2D(" + s + ", " + c + ")";
    }

    std::string emitExpr(TIntermTyped* node, bool needParens) {
        if (!node) return {};

        if (auto* sym = node->getAsSymbolNode()) {
            return emitSymbol(sym);
        }
        if (auto* cu = node->getAsConstantUnion()) {
            size_t cursor = 0;
            return emitConstValue(cu->getType(), cu->getConstArray(), cursor);
        }
        if (auto* sel = node->getAsSelectionNode()) {
            const std::string r = "(" + emitExpr(sel->getCondition(), true) + " ? "
                + emitExpr(sel->getTrueBlock()->getAsTyped(), true) + " : "
                + emitExpr(sel->getFalseBlock()->getAsTyped(), true) + ")";
            return r;
        }
        if (auto* un = node->getAsUnaryNode()) {
            return emitUnary(un, needParens);
        }
        if (auto* bin = node->getAsBinaryNode()) {
            return emitBinary(bin, needParens);
        }
        if (auto* agg = node->getAsAggregate()) {
            return emitAggregate(agg, needParens);
        }
        return {};
    }

    std::string emitUnary(TIntermUnary* un, bool needParens) {
        const TOperator op = un->getOp();
        TIntermTyped* operand = un->getOperand();
        if (un->isConstructor()) {
            return emitConstructor(un->getType(), {operand});
        }
        if (IsOpNumericConv(op)) {
            return "((" + hlslTypeName(un->getType()) + ")(" + emitExpr(operand, false) + "))";
        }
        const auto wrap = [&](const std::string& s) {
            return needParens ? ("(" + s + ")") : s;
        };
        switch (op) {
        case EOpNegative:        return wrap("-" + emitExpr(operand, true));
        case EOpLogicalNot:      return wrap("!" + emitExpr(operand, true));
        case EOpVectorLogicalNot:return wrap("!" + emitExpr(operand, true));
        case EOpBitwiseNot:      return wrap("~" + emitExpr(operand, true));
        case EOpPreIncrement:    return wrap("++" + emitExpr(operand, false));
        case EOpPreDecrement:    return wrap("--" + emitExpr(operand, false));
        case EOpPostIncrement:   return wrap(emitExpr(operand, false) + "++");
        case EOpPostDecrement:   return wrap(emitExpr(operand, false) + "--");
        case EOpCopyObject:      return emitExpr(operand, needParens);

        case EOpRadians:         return "radians(" + emitExpr(operand, false) + ")";
        case EOpDegrees:         return "degrees(" + emitExpr(operand, false) + ")";
        case EOpSin:             return "sin(" + emitExpr(operand, false) + ")";
        case EOpCos:             return "cos(" + emitExpr(operand, false) + ")";
        case EOpTan:             return "tan(" + emitExpr(operand, false) + ")";
        case EOpAsin:            return "asin(" + emitExpr(operand, false) + ")";
        case EOpAcos:            return "acos(" + emitExpr(operand, false) + ")";
        case EOpAtan:            return "atan(" + emitExpr(operand, false) + ")";
        case EOpSinh:            return "sinh(" + emitExpr(operand, false) + ")";
        case EOpCosh:            return "cosh(" + emitExpr(operand, false) + ")";
        case EOpTanh:            return "tanh(" + emitExpr(operand, false) + ")";
        case EOpExp:             return "exp(" + emitExpr(operand, false) + ")";
        case EOpLog:             return "log(" + emitExpr(operand, false) + ")";
        case EOpExp2:            return "exp2(" + emitExpr(operand, false) + ")";
        case EOpLog2:            return "log2(" + emitExpr(operand, false) + ")";
        case EOpSqrt:            return "sqrt(" + emitExpr(operand, false) + ")";
        case EOpInverseSqrt:     return "rsqrt(" + emitExpr(operand, false) + ")";
        case EOpAbs:             return "abs(" + emitExpr(operand, false) + ")";
        case EOpSign:            return "sign(" + emitExpr(operand, false) + ")";
        case EOpFloor:           return "floor(" + emitExpr(operand, false) + ")";
        case EOpTrunc:           return "trunc(" + emitExpr(operand, false) + ")";
        case EOpRound:
        case EOpRoundEven:       return "round(" + emitExpr(operand, false) + ")";
        case EOpCeil:            return "ceil(" + emitExpr(operand, false) + ")";
        case EOpFract:           return "frac(" + emitExpr(operand, false) + ")";
        case EOpLength:          return "length(" + emitExpr(operand, false) + ")";
        case EOpNormalize:       return "normalize(" + emitExpr(operand, false) + ")";
        case EOpDPdx:
        case EOpDPdxFine:
        case EOpDPdxCoarse:      return "ddx(" + emitExpr(operand, false) + ")";
        case EOpDPdy:
        case EOpDPdyFine:
        case EOpDPdyCoarse:      return "ddy(" + emitExpr(operand, false) + ")";
        case EOpFwidth:
        case EOpFwidthFine:
        case EOpFwidthCoarse:    return "fwidth(" + emitExpr(operand, false) + ")";
        case EOpAny:             return "any(" + emitExpr(operand, false) + ")";
        case EOpAll:             return "all(" + emitExpr(operand, false) + ")";
        case EOpTranspose:       return "transpose(" + emitExpr(operand, false) + ")";
        case EOpDeterminant:     return "determinant(" + emitExpr(operand, false) + ")";
        case EOpSaturate:        return "saturate(" + emitExpr(operand, false) + ")";
        default:                 return emitExpr(operand, needParens);
        }
    }

    std::string emitBinary(TIntermBinary* bin, bool needParens) {
        const TOperator op = bin->getOp();
        TIntermTyped* left = bin->getLeft();
        TIntermTyped* right = bin->getRight();

        // Member / index / swizzle access (no outer parens so lvalues stay clean in D3DX9)
        if (op == EOpVectorSwizzle) {
            static constexpr char kSwiz[4] = {'x', 'y', 'z', 'w'};
            std::string swiz;
            if (auto* agg = right->getAsAggregate()) {
                for (TIntermNode* n : agg->getSequence()) {
                    if (auto* cu = n->getAsConstantUnion()) {
                        const int idx = cu->getConstArray()[0].getIConst();
                        if (idx >= 0 && idx < 4) swiz.push_back(kSwiz[idx]);
                    }
                }
            }
            const bool simpleBase = left->getAsSymbolNode() != nullptr ||
                (left->getAsBinaryNode() &&
                 (left->getAsBinaryNode()->getOp() == EOpIndexDirect ||
                  left->getAsBinaryNode()->getOp() == EOpIndexIndirect ||
                  left->getAsBinaryNode()->getOp() == EOpIndexDirectStruct ||
                  left->getAsBinaryNode()->getOp() == EOpVectorSwizzle));
            const std::string base = emitExpr(left, !simpleBase);
            return base + "." + swiz;
        }
        if (op == EOpIndexDirectStruct) {
            const TTypeList* members = left->getType().getStruct();
            const int fieldIdx = right->getAsConstantUnion()->getConstArray()[0].getIConst();
            const std::string fieldName = (members && fieldIdx >= 0 && fieldIdx < static_cast<int>(members->size()))
                ? decorateName((*members)[fieldIdx].type->getFieldName().c_str())
                : ("_field" + std::to_string(fieldIdx));
            const bool simpleBase = left->getAsSymbolNode() != nullptr ||
                (left->getAsBinaryNode() &&
                 (left->getAsBinaryNode()->getOp() == EOpIndexDirect ||
                  left->getAsBinaryNode()->getOp() == EOpIndexIndirect ||
                  left->getAsBinaryNode()->getOp() == EOpIndexDirectStruct));
            return emitExpr(left, !simpleBase) + "." + fieldName;
        }
        if (op == EOpIndexDirect || op == EOpIndexIndirect) {
            // Vector constant index -> .x/.y/.z/.w for full D3DX9 compatibility
            if (op == EOpIndexDirect && left->getType().isVector() && !left->getType().isArray()) {
                if (auto* cu = right->getAsConstantUnion()) {
                    static constexpr char kSwiz[4] = {'x', 'y', 'z', 'w'};
                    const int idx = cu->getConstArray()[0].getIConst();
                    if (idx >= 0 && idx < 4) {
                        const bool simpleBase = left->getAsSymbolNode() != nullptr;
                        return emitExpr(left, !simpleBase) + "." + kSwiz[idx];
                    }
                }
            }
            const bool simpleBase = left->getAsSymbolNode() != nullptr ||
                (left->getAsBinaryNode() &&
                 (left->getAsBinaryNode()->getOp() == EOpIndexDirect ||
                  left->getAsBinaryNode()->getOp() == EOpIndexIndirect ||
                  left->getAsBinaryNode()->getOp() == EOpIndexDirectStruct));
            return emitExpr(left, !simpleBase) + "[" + emitExpr(right, false) + "]";
        }

        const auto wrap = [&](const std::string& s) {
            return needParens ? ("(" + s + ")") : s;
        };

        // Matrix multiplications (ANGLE transposed-storage convention matching GMS Runner.exe)
        if (op == EOpMatrixTimesVector) {
            return "mul(transpose(" + emitExpr(left, false) + "), " + emitExpr(right, false) + ")";
        }
        if (op == EOpVectorTimesMatrix) {
            return "mul(" + emitExpr(left, false) + ", transpose(" + emitExpr(right, false) + "))";
        }
        if (op == EOpMatrixTimesMatrix) {
            return "transpose(mul(transpose(" + emitExpr(left, false) + "), transpose(" + emitExpr(right, false) + ")))";
        }
        if (op == EOpVectorTimesMatrixAssign) {
            const std::string l = emitExpr(left, false);
            return wrap(l + " = mul(" + l + ", transpose(" + emitExpr(right, false) + "))");
        }
        if (op == EOpMatrixTimesMatrixAssign) {
            const std::string l = emitExpr(left, false);
            return wrap(l + " = transpose(mul(transpose(" + l + "), transpose(" + emitExpr(right, false) + ")))");
        }

        // Modulo
        if (op == EOpMod) {
            if (bin->getType().isFloatingDomain()) {
                const std::string fn = ensureModHelper(bin->getType());
                return fn + "(" + emitExpr(left, false) + ", " + emitExpr(right, false) + ")";
            }
            return wrap(emitExpr(left, true) + " % " + emitExpr(right, true));
        }
        if (op == EOpModAssign) {
            const std::string l = emitExpr(left, false);
            if (bin->getType().isFloatingDomain()) {
                const std::string fn = ensureModHelper(bin->getType());
                return wrap(l + " = " + fn + "(" + l + ", " + emitExpr(right, false) + ")");
            }
            return wrap(l + " %= " + emitExpr(right, true));
        }

        // Equality / inequality: GLSL == / != on vectors, matrices, structs return SCALAR bool!
        if (op == EOpEqual || op == EOpNotEqual) {
            const bool neq = (op == EOpNotEqual);
            if (left->getType().isStruct()) {
                const std::string fn = ensureStructEqHelper(left->getType(), neq);
                return fn + "(" + emitExpr(left, false) + ", " + emitExpr(right, false) + ")";
            }
            if (left->getType().isVector() || left->getType().isMatrix()) {
                return std::string(neq ? "any(" : "all(") + emitExpr(left, true)
                    + (neq ? " != " : " == ") + emitExpr(right, true) + ")";
            }
            return wrap(emitExpr(left, true) + (neq ? " != " : " == ") + emitExpr(right, true));
        }

        // Logical XOR (not native in HLSL)
        if (op == EOpLogicalXor) {
            return wrap("((bool)(" + emitExpr(left, false) + ") != (bool)(" + emitExpr(right, false) + "))");
        }

        // Assignments (keep LHS unwrapped)
        auto emitAssign = [&](const char* tok) {
            return wrap(emitExpr(left, false) + std::string(" ") + tok + " " + emitExpr(right, false));
        };
        switch (op) {
        case EOpAssign:                  return emitAssign("=");
        case EOpAddAssign:               return emitAssign("+=");
        case EOpSubAssign:               return emitAssign("-=");
        case EOpMulAssign:
        case EOpVectorTimesScalarAssign:
        case EOpMatrixTimesScalarAssign: return emitAssign("*=");
        case EOpDivAssign:               return emitAssign("/=");
        case EOpAndAssign:               return emitAssign("&=");
        case EOpInclusiveOrAssign:       return emitAssign("|=");
        case EOpExclusiveOrAssign:       return emitAssign("^=");
        case EOpLeftShiftAssign:         return emitAssign("<<=");
        case EOpRightShiftAssign:        return emitAssign(">>=");
        default: break;
        }

        // Standard binary infix operators
        const char* symOp = nullptr;
        switch (op) {
        case EOpAdd:                symOp = "+"; break;
        case EOpSub:                symOp = "-"; break;
        case EOpMul:
        case EOpVectorTimesScalar:
        case EOpMatrixTimesScalar:  symOp = "*"; break;
        case EOpDiv:                symOp = "/"; break;
        case EOpLessThan:           symOp = "<"; break;
        case EOpGreaterThan:        symOp = ">"; break;
        case EOpLessThanEqual:      symOp = "<="; break;
        case EOpGreaterThanEqual:   symOp = ">="; break;
        case EOpVectorEqual:        symOp = "=="; break;
        case EOpVectorNotEqual:     symOp = "!="; break;
        case EOpLogicalAnd:         symOp = "&&"; break;
        case EOpLogicalOr:          symOp = "||"; break;
        case EOpAnd:                symOp = "&"; break;
        case EOpInclusiveOr:        symOp = "|"; break;
        case EOpExclusiveOr:        symOp = "^"; break;
        case EOpLeftShift:          symOp = "<<"; break;
        case EOpRightShift:         symOp = ">>"; break;
        case EOpComma:              symOp = ","; break;
        default:                    symOp = "+"; break;
        }
        return wrap(emitExpr(left, true) + " " + symOp + " " + emitExpr(right, true));
    }

    std::string emitAggregate(TIntermAggregate* agg, bool needParens) {
        const TOperator op = agg->getOp();
        const TIntermSequence& seq = agg->getSequence();

        if (agg->isConstructor()) {
            std::vector<TIntermTyped*> args;
            args.reserve(seq.size());
            for (TIntermNode* n : seq) args.push_back(n->getAsTyped());
            return emitConstructor(agg->getType(), args);
        }

        if (agg->isSampling()) {
            return emitTextureCall(agg);
        }

        if (op == EOpFunctionCall) {
            const std::string fnName = decorateName(baseFunctionName(agg->getName()));
            std::string s = fnName + "(";
            for (size_t i = 0; i < seq.size(); ++i) {
                if (i > 0) s += ", ";
                s += emitExpr(seq[i]->getAsTyped(), false);
            }
            s += ")";
            return s;
        }

        if (op == EOpComma) {
            std::string s = "(";
            for (size_t i = 0; i < seq.size(); ++i) {
                if (i > 0) s += ", ";
                s += emitExpr(seq[i]->getAsTyped(), false);
            }
            s += ")";
            return s;
        }

        auto arg = [&](size_t idx, bool parens = false) -> std::string {
            if (idx >= seq.size() || !seq[idx]) return "0.0";
            return emitExpr(seq[idx]->getAsTyped(), parens);
        };
        auto callN = [&](const char* name) -> std::string {
            std::string s = std::string(name) + "(";
            for (size_t i = 0; i < seq.size(); ++i) {
                if (i > 0) s += ", ";
                s += arg(i, false);
            }
            s += ")";
            return s;
        };

        switch (op) {
        case EOpMod: {
            const std::string fn = ensureModHelper(agg->getType());
            return fn + "(" + arg(0) + ", " + arg(1) + ")";
        }
        case EOpAtan: {
            if (seq.size() == 2) {
                const std::string fn = ensureAtan2Helper(agg->getType());
                return fn + "(" + arg(0) + ", " + arg(1) + ")";
            }
            return callN("atan");
        }
        case EOpPow:         return callN("pow");
        case EOpMin:         return callN("min");
        case EOpMax:         return callN("max");
        case EOpClamp:       return callN("clamp");
        case EOpMix:         return callN("lerp");
        case EOpStep:        return callN("step");
        case EOpSmoothStep:  return callN("smoothstep");
        case EOpDistance:    return callN("distance");
        case EOpDot:         return callN("dot");
        case EOpCross:       return callN("cross");
        case EOpFaceForward: return callN("faceforward");
        case EOpReflect:     return callN("reflect");
        case EOpRefract:     return callN("refract");
        case EOpMul:         return "(" + arg(0, true) + " * " + arg(1, true) + ")"; // matrixCompMult
        case EOpLessThan:        return "(" + arg(0, true) + " < " + arg(1, true) + ")";
        case EOpLessThanEqual:   return "(" + arg(0, true) + " <= " + arg(1, true) + ")";
        case EOpGreaterThan:     return "(" + arg(0, true) + " > " + arg(1, true) + ")";
        case EOpGreaterThanEqual:return "(" + arg(0, true) + " >= " + arg(1, true) + ")";
        case EOpVectorEqual:     return "(" + arg(0, true) + " == " + arg(1, true) + ")";
        case EOpVectorNotEqual:  return "(" + arg(0, true) + " != " + arg(1, true) + ")";
        default:
            (void)needParens;
            return callN(baseFunctionName(agg->getName()).c_str());
        }
    }

    // --- Vertex / Fragment Entry Points ---
    void emitVertexEntryPoint(std::ostringstream& out, const std::vector<AttrSemanticInfo>& vsAttrs) {
        out << "struct VS_INPUT\n{\n";
        if (vsAttrs.empty()) {
            out << "    float3 _dummyPos : POSITION;\n";
        } else {
            for (const auto& a : vsAttrs) {
                out << "    " << hlslTypeName(*a.type) << " " << decorateName(a.name) << arraySuffix(*a.type)
                    << " : " << a.semantic << ";\n";
            }
        }
        out << "};\n\n";

        out << "struct VS_OUTPUT\n{\n";
        out << "    float4 gl_Position : POSITION;\n";
        int tcIdx = 0;
        for (const auto& v : m_linkedVaryings) {
            if (v.type->isArray() && v.type->getArraySizes()) {
                const int n = v.type->getOuterArraySize();
                for (int k = 0; k < n; ++k) {
                    out << "    " << hlslTypeName(*v.type) << " v" << tcIdx << " : TEXCOORD" << tcIdx << ";\n";
                    ++tcIdx;
                }
            } else {
                out << "    " << hlslTypeName(*v.type) << " v" << tcIdx << " : TEXCOORD" << tcIdx << ";\n";
                ++tcIdx;
            }
        }
        if (m_linkFragCoord) {
            out << "    float4 gl_FragCoord : TEXCOORD" << tcIdx << ";\n";
            ++tcIdx;
        }
        if (m_linkPointSize || m_self.usesPointSize) {
            out << "    float gl_PointSize : PSIZE;\n";
        }
        out << "};\n\n";

        out << "VS_OUTPUT main(VS_INPUT input)\n{\n";
        for (const auto& a : vsAttrs) {
            out << "    " << decorateName(a.name) << " = input." << decorateName(a.name) << ";\n";
        }
        out << "\n    gl_main();\n\n";
        out << "    VS_OUTPUT output;\n";
        out << "    output.gl_Position.x = gl_Position.x;\n";
        out << "    output.gl_Position.y = gl_Position.y;\n";
        out << "    output.gl_Position.z = gl_Position.z;\n";
        out << "    output.gl_Position.w = gl_Position.w;\n";
        if (m_linkPointSize || m_self.usesPointSize) {
            out << "    output.gl_PointSize = gl_PointSize;\n";
        }
        if (m_linkFragCoord) {
            out << "    output.gl_FragCoord = gl_Position;\n";
        }
        tcIdx = 0;
        for (const auto& v : m_linkedVaryings) {
            const bool vsHas = (m_self.varyings.count(v.name) && m_self.referencedVaryings.count(v.name));
            if (v.type->isArray() && v.type->getArraySizes()) {
                const int n = v.type->getOuterArraySize();
                const std::string elemZero = "(" + hlslTypeName(*v.type) + ")0";
                for (int k = 0; k < n; ++k) {
                    if (vsHas) {
                        out << "    output.v" << tcIdx << " = " << decorateName(v.name) << "[" << k << "];\n";
                    } else {
                        out << "    output.v" << tcIdx << " = " << elemZero << ";\n";
                    }
                    ++tcIdx;
                }
            } else {
                if (vsHas) {
                    out << "    output.v" << tcIdx << " = " << decorateName(v.name) << ";\n";
                } else {
                    out << "    output.v" << tcIdx << " = " << zeroInitForType(*v.type) << ";\n";
                }
                ++tcIdx;
            }
        }
        out << "\n    return output;\n}\n";
    }

    void emitFragmentEntryPoint(std::ostringstream& out) {
        out << "struct PS_INPUT\n{\n";
        int tcIdx = 0;
        for (const auto& v : m_linkedVaryings) {
            if (v.type->isArray() && v.type->getArraySizes()) {
                const int n = v.type->getOuterArraySize();
                for (int k = 0; k < n; ++k) {
                    out << "    " << hlslTypeName(*v.type) << " v" << tcIdx << " : TEXCOORD" << tcIdx << ";\n";
                    ++tcIdx;
                }
            } else {
                out << "    " << hlslTypeName(*v.type) << " v" << tcIdx << " : TEXCOORD" << tcIdx << ";\n";
                ++tcIdx;
            }
        }
        if (m_linkFragCoord) {
            out << "    float4 gl_FragCoord : TEXCOORD" << tcIdx << ";\n";
            ++tcIdx;
        }
        if (m_self.usesPointCoord) {
            out << "    float2 gl_PointCoord : TEXCOORD" << tcIdx << ";\n";
            ++tcIdx;
        }
        if (tcIdx == 0) {
            out << "    float4 _dummyTc : TEXCOORD0;\n";
        }
        out << "};\n\n";

        const int colorSlots = m_self.usesFragData ? (std::max)(1, m_self.maxFragDataIndex + 1) : 1;
        out << "struct PS_OUTPUT\n{\n";
        for (int i = 0; i < colorSlots; ++i) {
            out << "    float4 gl_Color" << i << " : COLOR" << i << ";\n";
        }
        if (m_self.usesFragDepth) {
            out << "    float gl_Depth : DEPTH;\n";
        }
        out << "};\n\n";

        if (m_self.usesFrontFacing) {
            out << "PS_OUTPUT main(PS_INPUT input, float vFace : VFACE)\n{\n";
            out << "    gl_FrontFacing = (vFace * dx_DepthFront.z >= 0.0);\n";
        } else {
            out << "PS_OUTPUT main(PS_INPUT input)\n{\n";
        }
        if (m_self.usesFragCoord) {
            out << "    float rhw = 1.0 / input.gl_FragCoord.w;\n";
            out << "    gl_FragCoord.x = (input.gl_FragCoord.x * rhw) * dx_ViewCoords.x + dx_ViewCoords.z;\n";
            out << "    gl_FragCoord.y = (input.gl_FragCoord.y * rhw) * dx_ViewCoords.y + dx_ViewCoords.w;\n";
            out << "    gl_FragCoord.z = (input.gl_FragCoord.z * rhw) * dx_DepthFront.x + dx_DepthFront.y;\n";
            out << "    gl_FragCoord.w = rhw;\n";
        }
        if (m_self.usesPointCoord) {
            out << "    gl_PointCoord = input.gl_PointCoord;\n";
        }
        tcIdx = 0;
        for (const auto& v : m_linkedVaryings) {
            const bool fsHas = (m_self.varyings.count(v.name) && m_self.referencedVaryings.count(v.name));
            if (v.type->isArray() && v.type->getArraySizes()) {
                const int n = v.type->getOuterArraySize();
                for (int k = 0; k < n; ++k) {
                    if (fsHas) {
                        out << "    " << decorateName(v.name) << "[" << k << "] = input.v" << tcIdx << ";\n";
                    }
                    ++tcIdx;
                }
            } else {
                if (fsHas) {
                    out << "    " << decorateName(v.name) << " = input.v" << tcIdx << ";\n";
                }
                ++tcIdx;
            }
        }
        out << "\n    gl_main();\n\n";
        out << "    PS_OUTPUT output;\n";
        for (int i = 0; i < colorSlots; ++i) {
            out << "    output.gl_Color" << i << " = gl_Color[" << i << "];\n";
        }
        if (m_self.usesFragDepth) {
            out << "    output.gl_Depth = gl_Depth;\n";
        }
        out << "\n    return output;\n}\n";
    }

    EShLanguage m_stage;
    const StageAnalysis& m_self;
    const std::vector<VaryingInfo>& m_linkedVaryings;
    bool m_linkFragCoord = false;
    bool m_linkPointSize = false;

    std::unordered_map<long long, std::string> m_localIdToName;
    std::unordered_set<std::string> m_registeredStructs;
    std::vector<std::string> m_structDefs;
    std::unordered_set<std::string> m_helperKeys;
    std::vector<std::string> m_helperDefs;
};

} // namespace

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------
int ShaderTranspiler::shaderTypeEnum(const QString& typeName) {
    const QString up = typeName.trimmed().toUpper();
    if (up == QStringLiteral("GLSLES")) return 1;
    if (up == QStringLiteral("GLSL"))   return 2;
    if (up == QStringLiteral("HLSL9"))  return 3;
    if (up == QStringLiteral("HLSL11")) return 4;
    if (up == QStringLiteral("PSSL"))   return 5;
    if (up == QStringLiteral("CG"))     return 6;
    if (up == QStringLiteral("CG_PS3")) return 7;
    return 1;
}

QStringList ShaderTranspiler::extractVsAttributes(const QString& vertexCode) {
    // Comment-aware scan matching GMShader.cs::GetAttributeList()
    QStringList attrs;
    const std::string src = vertexCode.toStdString();
    const size_t n = src.size();
    bool inBlockComment = false;

    auto isIdentChar = [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
    };

    size_t i = 0;
    while (i < n) {
        if (inBlockComment) {
            size_t close = src.find("*/", i);
            if (close == std::string::npos) break;
            inBlockComment = false;
            i = close + 2;
            continue;
        }
        if (i + 1 < n && src[i] == '/' && src[i + 1] == '/') {
            size_t nl = src.find('\n', i);
            i = (nl == std::string::npos) ? n : (nl + 1);
            continue;
        }
        if (i + 1 < n && src[i] == '/' && src[i + 1] == '*') {
            inBlockComment = true;
            i += 2;
            continue;
        }

        // Match keyword "attribute" at token boundary
        const bool atStart = (i == 0 || !isIdentChar(src[i - 1]));
        if (atStart && i + 9 < n && src.compare(i, 9, "attribute") == 0 &&
            std::isspace(static_cast<unsigned char>(src[i + 9]))) {
            // Find terminating ';' skipping comments
            size_t j = i + 9;
            size_t semi = std::string::npos;
            while (j < n) {
                if (j + 1 < n && src[j] == '/' && src[j + 1] == '/') {
                    size_t nl = src.find('\n', j);
                    j = (nl == std::string::npos) ? n : (nl + 1);
                    continue;
                }
                if (j + 1 < n && src[j] == '/' && src[j + 1] == '*') {
                    size_t close = src.find("*/", j + 2);
                    j = (close == std::string::npos) ? n : (close + 2);
                    continue;
                }
                if (src[j] == ';') {
                    semi = j;
                    break;
                }
                ++j;
            }
            if (semi != std::string::npos) {
                // Walk backward from ';' to grab the attribute identifier (before any '[size]')
                size_t end = semi;
                while (end > i && std::isspace(static_cast<unsigned char>(src[end - 1]))) --end;
                if (end > i && src[end - 1] == ']') {
                    size_t lb = src.rfind('[', end - 1);
                    if (lb != std::string::npos && lb > i) {
                        end = lb;
                        while (end > i && std::isspace(static_cast<unsigned char>(src[end - 1]))) --end;
                    }
                }
                size_t start = end;
                while (start > i && isIdentChar(src[start - 1])) --start;
                if (start < end) {
                    attrs.push_back(QString::fromStdString(src.substr(start, end - start)));
                }
                i = semi + 1;
                continue;
            }
        }
        ++i;
    }
    return attrs;
}

bool ShaderTranspiler::transpileGlslEsToHlsl9(const std::string& shaderName,
                                              const std::string& rawVertex,
                                              const std::string& rawFragment,
                                              std::string& outHlsl9Vertex,
                                              std::string& outHlsl9Fragment,
                                              std::string& outError) {
    ensureGlslangInitialized();

    const PreparedGlslSource prepVs = prepareGlslForGlslang(rawVertex);
    const PreparedGlslSource prepFs = prepareGlslForGlslang(rawFragment);

    std::string fullVs;
    fullVs.reserve(kVShaderCommon.size() + prepVs.body.size() + 128);
    fullVs += "#version 100\n";
    fullVs += prepVs.hoistedExtensions;
    fullVs += "#define LOWPREC lowp\n";
    fullVs += "#define _YY_HLSL9_ 1\n";
    fullVs += kVShaderCommon;
    fullVs += "\n#line 1\n";
    fullVs += prepVs.body;

    std::string fullFs;
    fullFs.reserve(kFShaderCommon.size() + prepFs.body.size() + 128);
    fullFs += "#version 100\n";
    fullFs += prepFs.hoistedExtensions;
    fullFs += "precision mediump float;\n";
    fullFs += "#define LOWPREC lowp\n";
    fullFs += "#define _YY_HLSL9_ 1\n";
    fullFs += kFShaderCommon;
    fullFs += "\n#line 1\n";
    fullFs += prepFs.body;

    const TBuiltInResource* res = GetDefaultResources();
    const EShMessages messages = EShMsgDefault;

    TShader vsShader(EShLangVertex);
    const char* vsPtr = fullVs.c_str();
    vsShader.setStrings(&vsPtr, 1);
    vsShader.setEnvInput(EShSourceGlsl, EShLangVertex, EShClientNone, 100);
    vsShader.setEnvClient(EShClientNone, static_cast<EShTargetClientVersion>(0));
    vsShader.setEnvTarget(EShTargetNone, static_cast<EShTargetLanguageVersion>(0));

    if (!vsShader.parse(res, 100, EEsProfile, false, false, messages)) {
        outError = "Shader '" + shaderName + "' vertex parse error:\n" + vsShader.getInfoLog();
        return false;
    }

    TShader fsShader(EShLangFragment);
    const char* fsPtr = fullFs.c_str();
    fsShader.setStrings(&fsPtr, 1);
    fsShader.setEnvInput(EShSourceGlsl, EShLangFragment, EShClientNone, 100);
    fsShader.setEnvClient(EShClientNone, static_cast<EShTargetClientVersion>(0));
    fsShader.setEnvTarget(EShTargetNone, static_cast<EShTargetLanguageVersion>(0));

    if (!fsShader.parse(res, 100, EEsProfile, false, false, messages)) {
        outError = "Shader '" + shaderName + "' fragment parse error:\n" + fsShader.getInfoLog();
        return false;
    }

    TIntermediate* vsInterm = vsShader.getIntermediate();
    TIntermediate* fsInterm = fsShader.getIntermediate();
    if (!vsInterm || !vsInterm->getTreeRoot() || !fsInterm || !fsInterm->getTreeRoot()) {
        outError = "Shader '" + shaderName + "' produced empty AST.";
        return false;
    }

    const StageAnalysis vsAnalysis = analyzeStage(vsInterm->getTreeRoot(), EShLangVertex);
    const StageAnalysis fsAnalysis = analyzeStage(fsInterm->getTreeRoot(), EShLangFragment);

    // Link active varyings: any varying referenced by FS (deterministic alphabetical order matching ANGLE).
    std::vector<VaryingInfo> linkedVaryings;
    for (const auto& [nm, t] : fsAnalysis.varyings) {
        if (!fsAnalysis.referencedVaryings.count(nm)) continue;
        // Prefer VS type if present (they must match in GLSL ES), else FS type.
        auto vsIt = vsAnalysis.varyings.find(nm);
        linkedVaryings.push_back(VaryingInfo{nm, vsIt != vsAnalysis.varyings.end() ? vsIt->second : t});
    }

    const bool linkFragCoord = fsAnalysis.usesFragCoord;
    const bool linkPointSize = vsAnalysis.usesPointSize;

    GmsHlsl9StageEmitter vsEmitter(EShLangVertex, vsAnalysis, linkedVaryings, linkFragCoord, linkPointSize);
    GmsHlsl9StageEmitter fsEmitter(EShLangFragment, fsAnalysis, linkedVaryings, linkFragCoord, linkPointSize);

    outHlsl9Vertex = vsEmitter.generate();
    outHlsl9Fragment = fsEmitter.generate();
    return true;
}

CompiledShader ShaderTranspiler::compileGms14(const QString& name,
                                              const QString& typeName,
                                              const QString& rawVertexCode,
                                              const QString& rawFragmentCode,
                                              const QString& cacheDir) {
    CompiledShader result;
    result.name = name;
    result.shaderType = shaderTypeEnum(typeName);
    result.vsAttributes = extractVsAttributes(rawVertexCode);

    const std::string rawVs = stripRegionDirectives(rawVertexCode.toStdString());
    const std::string rawFs = stripRegionDirectives(rawFragmentCode.toStdString());

    const auto makeGlslEsVs = [&]() {
        std::string s = "#define LOWPREC lowp\n";
        s += kVShaderCommon;
        s += "#define _YY_GLSLES_ 1\n";
        s += rawVs;
        return QString::fromStdString(s);
    };
    const auto makeGlslEsFs = [&]() {
        std::string s = "precision mediump float;\n#define LOWPREC lowp\n";
        s += kFShaderCommon;
        s += "#define _YY_GLSLES_ 1\n";
        s += rawFs;
        return QString::fromStdString(s);
    };
    const auto makeGlslVs = [&]() {
        std::string s = "#version 120\n#define LOWPREC \n";
        s += kVShaderCommon;
        s += "#define _YY_GLSL_ 1\n";
        s += rawVs;
        return QString::fromStdString(s);
    };
    const auto makeGlslFs = [&]() {
        std::string s = "#version 120\n#define LOWPREC \n";
        s += kFShaderCommon;
        s += "#define _YY_GLSL_ 1\n";
        s += rawFs;
        return QString::fromStdString(s);
    };

    if (result.shaderType == 1) {
        // GLSL ES 1.00: populate GLSLES + desktop GLSL + transpiled HLSL9
        result.glslesVertex = makeGlslEsVs();
        result.glslesFragment = makeGlslEsFs();
        result.glslVertex = makeGlslVs();
        result.glslFragment = makeGlslFs();

        std::string vout;
        std::string fout;
        QString cacheFile;
        if (!cacheDir.isEmpty()) {
            const uint64_t hash = computeShaderCacheHash(rawVs, rawFs);
            cacheFile = QDir(cacheDir).filePath(
                QStringLiteral("Shader/shd_%1.bin").arg(hash, 16, 16, QLatin1Char('0')));
            if (readShaderCache(cacheFile, vout, fout)) {
                result.cacheHit = true;
            }
        }

        if (!result.cacheHit) {
            std::string err;
            if (!transpileGlslEsToHlsl9(name.toStdString(), rawVs, rawFs, vout, fout, err)) {
                result.error = QString::fromStdString(err);
                return result;
            }
            result.transpiled = true;
            if (!cacheFile.isEmpty()) {
                writeShaderCache(cacheFile, vout, fout);
            }
        }

        result.hlsl9Vertex = QString::fromStdString(std::string(kHlsl9VShaderCommon) + "\n" + vout);
        result.hlsl9Fragment = QString::fromStdString(std::string(kHlsl9PShaderCommon) + "\n" + fout);
    } else if (result.shaderType == 2) {
        // Desktop GLSL only (no HLSL9)
        result.glslVertex = makeGlslVs();
        result.glslFragment = makeGlslFs();
    } else if (result.shaderType == 3) {
        // Native HLSL9: prepend GMS HLSL9 preambles verbatim
        result.hlsl9Vertex = QString::fromStdString(std::string(kHlsl9VShaderCommon) + "\n" + rawVs);
        result.hlsl9Fragment = QString::fromStdString(std::string(kHlsl9PShaderCommon) + "\n" + rawFs);
    }

    return result;
}

} // namespace gmide::compiler
