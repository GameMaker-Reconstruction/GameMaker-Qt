#pragma once

#include <QByteArray>
#include <QHash>
#include <QMetaType>
#include <QPair>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

#include <cstdint>

namespace gmide {

enum class GmsDebugState {
    Disconnected = 0,
    Connecting,
    Running,
    Paused
};

enum class GmsStepMode : uint32_t {
    StepIn = 0,
    StepOver = 1,
    StepOut = 2
};

enum class GmsCodeKind : uint8_t {
    Unknown = 0,
    Script = 1,
    ObjectEvent = 2,
    RoomCreation = 4,
    InstanceCreation = 5,
    TimelineStep = 6
};

// Matches GMDebug Class28.Enum4 wire IDs
enum class GmsDsType : int32_t {
    None = -1,
    List = 0,
    Map = 1,
    Stack = 2,
    Queue = 3,
    Priority = 4,
    Grid = 5
};

enum class GmsVarViewAs : uint8_t {
    Auto = 0,
    Real,
    Instance,
    DsList,
    DsMap,
    DsStack,
    DsQueue,
    DsPriority,
    DsGrid
};

// Matches GMS 1.4 RValue wire representation (GMDebug Struct13)
struct GmsRValue {
    static constexpr uint32_t kTypeReal = 0;
    static constexpr uint32_t kTypeString = 1;
    static constexpr uint32_t kTypeArray = 2;
    static constexpr uint32_t kTypePtr = 3;
    static constexpr uint32_t kTypeUndefined = 5;
    static constexpr uint32_t kTypeObject = 6;
    static constexpr uint32_t kTypeInt32 = 7;
    static constexpr uint32_t kTypeInt64 = 10;
    static constexpr uint32_t kTypeBool = 13;

    static constexpr uint32_t kFlagDsMap = 0x80000000u;
    static constexpr uint32_t kFlagDsList = 0x40000000u;
    static constexpr uint32_t kTypeMask = 0x0FFFFFFFu;

    uint32_t rawType = kTypeReal;
    double realVal = 0.0;
    uint64_t u64Val = 0;
    int32_t i32Val = 0;
    QString strVal;

    uint32_t baseType() const { return rawType & kTypeMask; }
    bool isDsMapHint() const { return (rawType & kFlagDsMap) != 0; }
    bool isDsListHint() const { return (rawType & kFlagDsList) != 0; }

    bool asInt(int& out) const {
        switch (baseType()) {
        case kTypeReal:
        case kTypeBool:
            out = static_cast<int>(realVal);
            return true;
        case kTypeInt32:
            out = i32Val;
            return true;
        case kTypeInt64:
            out = static_cast<int>(static_cast<int64_t>(u64Val));
            return true;
        default:
            return false;
        }
    }

    GmsVarViewAs effectiveView(GmsVarViewAs requested) const {
        if (requested != GmsVarViewAs::Auto) {
            return requested;
        }
        if (baseType() == kTypeReal) {
            if (isDsMapHint()) return GmsVarViewAs::DsMap;
            if (isDsListHint()) return GmsVarViewAs::DsList;
        }
        return GmsVarViewAs::Real;
    }

    bool isExpandable(GmsVarViewAs viewAs = GmsVarViewAs::Auto) const {
        const uint32_t bt = baseType();
        if (bt == kTypeArray || bt == kTypeObject) {
            return u64Val != 0;
        }
        if (bt == kTypeReal || bt == kTypeInt32 || bt == kTypeInt64) {
            const GmsVarViewAs eff = effectiveView(viewAs);
            if (eff == GmsVarViewAs::Instance ||
                eff == GmsVarViewAs::DsList ||
                eff == GmsVarViewAs::DsMap ||
                eff == GmsVarViewAs::DsStack ||
                eff == GmsVarViewAs::DsQueue ||
                eff == GmsVarViewAs::DsPriority ||
                eff == GmsVarViewAs::DsGrid) {
                int v = 0;
                return asInt(v) && v >= 0;
            }
        }
        return false;
    }

    QString formatValue(GmsVarViewAs viewAs = GmsVarViewAs::Auto,
                        const QHash<uint32_t, QString>* instObjNames = nullptr) const {
        const uint32_t bt = baseType();
        switch (bt) {
        case kTypeString:
            return QStringLiteral("\"%1\"").arg(strVal);
        case kTypeUndefined:
            return QStringLiteral("<undefined>");
        case kTypeArray:
            return QStringLiteral("[array] (0x%1)").arg(u64Val, 0, 16);
        case kTypePtr:
            return QStringLiteral("0x%1").arg(u64Val, 8, 16, QLatin1Char('0'));
        case kTypeObject:
            return QStringLiteral("[object] (0x%1)").arg(u64Val, 0, 16);
        case kTypeBool:
            return (realVal != 0.0) ? QStringLiteral("true") : QStringLiteral("false");
        case kTypeInt32:
        case kTypeInt64:
        case kTypeReal: {
            const GmsVarViewAs eff = effectiveView(viewAs);
            int intVal = 0;
            const bool hasInt = asInt(intVal);
            if (hasInt && eff == GmsVarViewAs::Instance) {
                if (instObjNames && intVal >= 0 && instObjNames->contains(static_cast<uint32_t>(intVal))) {
                    return QStringLiteral("instance %1 (%2)")
                        .arg(intVal)
                        .arg(instObjNames->value(static_cast<uint32_t>(intVal)));
                }
                return QStringLiteral("instance %1").arg(intVal);
            }
            if (hasInt && eff == GmsVarViewAs::DsList) return QStringLiteral("ds_list %1").arg(intVal);
            if (hasInt && eff == GmsVarViewAs::DsMap) return QStringLiteral("ds_map %1").arg(intVal);
            if (hasInt && eff == GmsVarViewAs::DsStack) return QStringLiteral("ds_stack %1").arg(intVal);
            if (hasInt && eff == GmsVarViewAs::DsQueue) return QStringLiteral("ds_queue %1").arg(intVal);
            if (hasInt && eff == GmsVarViewAs::DsPriority) return QStringLiteral("ds_priority %1").arg(intVal);
            if (hasInt && eff == GmsVarViewAs::DsGrid) return QStringLiteral("ds_grid %1").arg(intVal);
            if (bt == kTypeInt32) return QString::number(i32Val);
            if (bt == kTypeInt64) return QString::number(static_cast<qint64>(u64Val));
            return QString::number(realVal, 'g', 15);
        }
        default:
            return QStringLiteral("<type %1>").arg(bt);
        }
    }
};

struct GmsDebugVar {
    QString name;
    GmsRValue value;
    bool readOnly = false;
};

struct GmsDebugMapEntry {
    uint32_t vmAddress = 0;
    int scriptCharOffset = 0;
};

struct GmsDebugLine {
    QString text;
    int charOffset = 0;
    uint32_t vmAddress = UINT32_MAX;
    uint32_t vmMinAddress = UINT32_MAX;
};

struct GmsDebugScript {
    int index = -1;
    GmsCodeKind kind = GmsCodeKind::Unknown;
    QString name;
    QString displayName;
    uint64_t baseAddress = 0;
    QString sourceText;
    QByteArray vmBytecode;
    QVector<GmsDebugMapEntry> vmMap;
    QVector<GmsDebugLine> lines;

    // Exact 1:1 port of GMDebug Class73::method_2 (VM bytecode offset -> 0-based line number)
    int lineForVmOffset(uint32_t pcOffset) const {
        if (lines.isEmpty()) return 0;
        const GmsDebugMapEntry* matched = nullptr;
        for (int i = 0; i < vmMap.size(); ++i) {
            if (vmMap[i].vmAddress == pcOffset) {
                matched = &vmMap[i];
                break;
            }
            if (vmMap[i].vmAddress > pcOffset) {
                matched = (i > 0) ? &vmMap[i - 1] : &vmMap[0];
                break;
            }
        }
        if (matched) {
            int lineNum = -1;
            for (const auto& line : lines) {
                if (line.charOffset <= matched->scriptCharOffset) {
                    ++lineNum;
                } else {
                    break;
                }
            }
            return qMax(0, lineNum);
        }
        // Past last mapped statement -> point at final executable line or closing line
        int fallback = lines.size() - 1;
        for (int i = lines.size() - 1; i >= 0; --i) {
            if (lines[i].vmAddress != UINT32_MAX) {
                fallback = qMin(i + 1, lines.size() - 1);
                break;
            }
        }
        return qMax(0, fallback);
    }

    uint32_t vmAddressForLine(int line0Based) const {
        if (line0Based < 0 || line0Based >= lines.size()) return UINT32_MAX;
        return lines[line0Based].vmAddress;
    }
};

struct GmsDebugObjectEvent {
    int eventType = 0;
    int subEvent = 0;
    int scriptIndex = -1;
    uint64_t baseAddress = 0;
    QString scriptName;
    QString displayName;
};

struct GmsDebugObject {
    int id = -1;
    uint32_t flags = 0;
    int spriteIndex = -1;
    int maskIndex = -1;
    int depth = 0;
    int parent = -1;
    QString name;
    QVector<GmsDebugObjectEvent> events;
};

struct GmsDebugRoomCC {
    QString roomName;
    QVector<int> scriptIndices;
};

struct GmsDebugTimeline {
    QString name;
    QVector<int> scriptIndices;
};

struct GmsDebugLayout {
    int platformId = 0;
    QVector<GmsDebugScript> scripts;
    QVector<GmsDebugObject> objects;
    QVector<GmsDebugRoomCC> roomCreationCodes;
    QVector<GmsDebugTimeline> timelines;
    QHash<uint64_t, int> baseAddrToScriptIndex;
    QHash<int, QString> varNames;
    QHash<QString, QHash<int, QString>> funcLocals;
    QHash<QString, QStringList> yydebugLocals;

    int findScriptByBaseAddr(uint64_t baseAddr) const {
        return baseAddrToScriptIndex.value(baseAddr, -1);
    }

    QString objectNameForId(int objId) const {
        if (objId >= 0 && objId < objects.size() && objects[objId].id == objId) {
            return objects[objId].name;
        }
        for (const auto& obj : objects) {
            if (obj.id == objId) return obj.name;
        }
        return {};
    }
};

struct GmsDebugInstance {
    uint32_t id = 0;
    uint32_t objectIndex = 0;
    QString objectName;
    bool valid = false;
    QVector<GmsDebugVar> builtInVars;
    QVector<GmsDebugVar> customVars;
};

struct GmsDebugCallFrame {
    int scriptIndex = -1;
    QString displayName;
    GmsCodeKind kind = GmsCodeKind::Unknown;
    uint32_t pcOffset = 0;
    int line0Based = 0;
    uint32_t selfId = UINT32_MAX;
    uint32_t otherId = UINT32_MAX;
    QVector<GmsRValue> args;
    QVector<GmsDebugVar> locals;

    QString formattedLabel() const {
        QString s = displayName.isEmpty() ? QStringLiteral("<unknown>") : displayName;
        if (kind == GmsCodeKind::Script) {
            s += QLatin1Char('(');
            for (int i = 0; i < args.size(); ++i) {
                if (i > 0) s += QStringLiteral(", ");
                s += args[i].formatValue();
            }
            s += QLatin1Char(')');
        }
        s += QStringLiteral(" : Line %1").arg(line0Based + 1);
        return s;
    }
};

struct GmsDebugRenderState {
    QString name;
    QString value;
};

struct GmsDebugArrayData {
    uint64_t arrayPtr = 0;
    int totalRows = 0;
    int startRow = 0;
    QVector<QPair<int, QVector<GmsRValue>>> rows; // (rowIdx, values)
};

struct GmsDebugDsData {
    GmsDsType dsType = GmsDsType::None;
    int dsId = -1;
    bool valid = false;
    uint32_t totalSize = 0;
    uint32_t gridHeight = 0;
    int startIndex = 0;
    QVector<GmsRValue> items;
    QVector<QPair<GmsRValue, GmsRValue>> mapEntries;
    QVector<double> priorities;
    QVector<QPair<int, QVector<GmsRValue>>> gridCols;
};

struct GmsProfilerNode {
    uint32_t id = 0;
    QString name;
    bool isEngine = false;
    uint32_t calls = 0;
    uint64_t timeUs = 0;
    QVector<GmsProfilerNode> children;
};

struct GmsProfilerSnapshot {
    uint32_t frameCount = 0;
    float frameTimeTotalMs = 0.0f;
    float stepTimeTotalMs = 0.0f;
    QVector<GmsProfilerNode> roots;
};

struct GmsDebugSnapshot {
    bool isPaused = false;
    uint32_t memUsedBytes = 0;
    uint64_t memFreeBytes = 0;
    int currentScriptIndex = -1;
    uint32_t currentPcOffset = 0;
    int currentLine0Based = -1;
    uint32_t selfInstanceId = UINT32_MAX;
    uint32_t otherInstanceId = UINT32_MAX;
    QVector<GmsDebugVar> locals;
    QVector<GmsDebugVar> globals;
    bool hasSelfInstance = false;
    GmsDebugInstance selfInstance;
    QVector<GmsDebugCallFrame> callStack;
    QVector<QPair<uint32_t, uint32_t>> allInstances; // (instanceId, objectIndex)
    QVector<GmsDebugRenderState> renderStates;
    QString debugOutput;
    QString runtimeError;
    uint32_t dsCounts[6] = {0, 0, 0, 0, 0, 0};
};

// Format GMS 1.4 object event type/subEvent (1:1 port of GMDebug Class79::smethod_1)
QString formatGmsDebugEventName(int eventType, int subEvent, const GmsDebugLayout* layout = nullptr);

} // namespace gmide

Q_DECLARE_METATYPE(gmide::GmsDebugState)
Q_DECLARE_METATYPE(gmide::GmsStepMode)
Q_DECLARE_METATYPE(gmide::GmsDsType)
Q_DECLARE_METATYPE(gmide::GmsRValue)
Q_DECLARE_METATYPE(gmide::GmsDebugLayout)
Q_DECLARE_METATYPE(gmide::GmsDebugSnapshot)
Q_DECLARE_METATYPE(gmide::GmsDebugInstance)
Q_DECLARE_METATYPE(gmide::GmsDebugArrayData)
Q_DECLARE_METATYPE(gmide::GmsDebugDsData)
Q_DECLARE_METATYPE(gmide::GmsProfilerSnapshot)
