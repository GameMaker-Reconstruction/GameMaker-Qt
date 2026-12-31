#pragma once

#include "core/ProjectDialect.h"

#include <QByteArray>
#include <QColor>
#include <QHash>
#include <QImage>
#include <QMap>
#include <QPair>
#include <QPointF>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>
#include <optional>

namespace gmide {

enum class ResourceCategory {
    Sprites,
    Sounds,
    Backgrounds,
    Paths,
    Scripts,
    Shaders,
    Fonts,
    Timelines,
    Objects,
    Rooms,
    Triggers,
    IncludedFiles,
    Extensions,
    Macros,
    GameInfo,
    GlobalSettings
};

// ============================================================================
// Slot-preserving resource list (preserves integer slot IDs & tombstones for
// .gmk / .gm81 / .gm82 while supporting name-based lookup for .project.gmx)
// ============================================================================
template <typename T>
class SlotList {
public:
    int slotCount() const { return m_slots.size(); }

    bool hasSlot(int index) const {
        return index >= 0 && index < m_slots.size() && m_slots[index].has_value();
    }

    const T* atSlot(int index) const {
        if (!hasSlot(index)) {
            return nullptr;
        }
        return &(*m_slots[index]);
    }

    T* atSlot(int index) {
        if (!hasSlot(index)) {
            return nullptr;
        }
        return &(*m_slots[index]);
    }

    int appendEmptySlot() {
        m_slots.append(std::nullopt);
        return m_slots.size() - 1;
    }

    int append(T item) {
        const int idx = m_slots.size();
        const QString nm = item.name;
        m_slots.append(std::move(item));
        if (!nm.isEmpty()) {
            m_nameIndex.insert(nm, idx);
        }
        return idx;
    }

    void setSlot(int index, T item) {
        if (index < 0) {
            return;
        }
        if (index >= m_slots.size()) {
            m_slots.resize(index + 1);
        } else if (m_slots[index].has_value() && !m_slots[index]->name.isEmpty()) {
            if (m_nameIndex.value(m_slots[index]->name, -1) == index) {
                m_nameIndex.remove(m_slots[index]->name);
            }
        }
        const QString nm = item.name;
        m_slots[index] = std::move(item);
        if (!nm.isEmpty()) {
            m_nameIndex.insert(nm, index);
        }
    }

    void clearSlot(int index) {
        if (index >= 0 && index < m_slots.size()) {
            if (m_slots[index].has_value() && !m_slots[index]->name.isEmpty()) {
                if (m_nameIndex.value(m_slots[index]->name, -1) == index) {
                    m_nameIndex.remove(m_slots[index]->name);
                }
            }
            m_slots[index].reset();
        }
    }

    int indexOfName(const QString& name) const {
        if (name.isEmpty()) {
            return -1;
        }
        const auto it = m_nameIndex.constFind(name);
        if (it != m_nameIndex.constEnd()) {
            const int idx = it.value();
            if (idx >= 0 && idx < m_slots.size() && m_slots[idx].has_value() && m_slots[idx]->name == name) {
                return idx;
            }
        }
        return -1;
    }

    const T* findByName(const QString& name) const {
        const int idx = indexOfName(name);
        return (idx >= 0) ? &(*m_slots[idx]) : nullptr;
    }

    T* findByName(const QString& name) {
        const int idx = indexOfName(name);
        return (idx >= 0) ? &(*m_slots[idx]) : nullptr;
    }

    bool renameByName(const QString& oldName, const QString& newName) {
        const int idx = indexOfName(oldName);
        if (idx < 0) {
            return false;
        }
        m_nameIndex.remove(oldName);
        m_slots[idx]->name = newName;
        if (!newName.isEmpty()) {
            m_nameIndex.insert(newName, idx);
        }
        return true;
    }

    void rebuildNameIndex() {
        m_nameIndex.clear();
        m_nameIndex.reserve(m_slots.size());
        for (int i = 0; i < m_slots.size(); ++i) {
            if (m_slots[i].has_value() && !m_slots[i]->name.isEmpty()) {
                m_nameIndex.insert(m_slots[i]->name, i);
            }
        }
    }

    bool removeByName(const QString& name) {
        const int idx = indexOfName(name);
        if (idx < 0) {
            return false;
        }
        clearSlot(idx);
        return true;
    }

    int activeCount() const {
        int count = 0;
        for (const auto& s : m_slots) {
            if (s.has_value()) {
                ++count;
            }
        }
        return count;
    }

    QStringList activeNames() const {
        QStringList out;
        for (const auto& s : m_slots) {
            if (s.has_value()) {
                out.append(s->name);
            }
        }
        return out;
    }

    void clear() {
        m_slots.clear();
        m_nameIndex.clear();
    }

private:
    QVector<std::optional<T>> m_slots;
    QHash<QString, int> m_nameIndex;
};

// ============================================================================
// Resource Tree Node (hierarchical folders + resource leaves)
// ============================================================================
struct ResourceTreeNode {
    QString name;         // Group display name or resource name
    bool isGroup = false; // True = folder/category root, False = resource leaf
    bool expanded = false;
    QVector<ResourceTreeNode> children;

    bool containsResource(const QString& resName) const;
    bool renameResource(const QString& oldName, const QString& newName);
    bool removeResource(const QString& resName);
    void collectResourceNames(QStringList& out) const;
};

// ============================================================================
// Drag-and-Drop Actions (shared by Objects and Timelines across all 4 formats)
// ============================================================================
struct ActionArgument {
    // 0=expression, 1=string, 2=both, 3=bool, 4=menu, 5=sprite, 6=sound,
    // 7=background, 8=path, 9=script, 10=object, 11=room, 12=font, 13=color,
    // 14=timeline, 15=fontString
    int kind = 0;
    QString value; // For resource kinds (5..12,14): resource name or "<undefined>"/""
};

struct ActionData {
    int libId = 1;
    int id = 603;
    int kind = 7;          // 0=normal,1=begin,2=end,3=else,4=exit,5=repeat,6=var,7=code
    bool useRelative = false;
    bool isQuestion = false;
    bool useApplyTo = true;
    int execType = 2;      // 0=none, 1=function, 2=code
    QString functionName;
    QString codeString;
    QString whoName = QStringLiteral("self"); // "self", "other", or object name
    bool relative = false;
    bool isNot = false;
    QVector<ActionArgument> arguments;
};

// ============================================================================
// Individual Resource Types (Superset IR across GM 8.0 / 8.1 / 8.2 / GMS 1.4)
// ============================================================================
struct SpriteResource {
    QString name;
    int originX = 0;
    int originY = 0;
    int colKind = 1;         // 0=precise, 1=rectangle, 2=disk, 3=diamond
    int alphaTolerance = 0;
    bool separateMasks = false;
    int bboxMode = 0;        // 0=automatic, 1=full image, 2=manual
    int bboxLeft = 0;
    int bboxRight = 0;
    int bboxBottom = 0;
    int bboxTop = 0;
    QVector<QImage> frames;  // Format_ARGB32 images

    // GMS 1.4 texture & vector/spine fields
    int type = 0;            // 0=bitmap, 1=SWF, 2=Spine
    bool hTile = false;
    bool vTile = false;
    bool for3D = false;
    QVector<int> textureGroups = {0};

    double lastChanged = 45000.0;

    int width() const { return frames.isEmpty() ? 0 : frames.first().width(); }
    int height() const { return frames.isEmpty() ? 0 : frames.first().height(); }
};

struct SoundResource {
    QString name;
    int kind = 0;            // 0=normal, 1=background music, 2=3D sound, 3=multimedia
    QString extension = QStringLiteral(".wav");
    QString origName;
    QByteArray data;
    int effects = 0;         // Bitmask: chorus/echo/flanger/gargle/reverb
    double volume = 1.0;
    double pan = 0.0;
    bool preload = true;

    // GMS 1.4 audio engine fields
    QVector<int> bitRates = {192};
    QVector<int> sampleRates = {44100};
    QVector<int> channelTypes = {0}; // 0=mono, 1=stereo, 2=3D
    QVector<int> bitDepths = {16};
    bool compressed = false;
    bool streamed = false;
    bool uncompressOnLoad = false;
    int audioGroup = 0;

    double lastChanged = 45000.0;
};

struct BackgroundResource {
    QString name;
    bool isTileset = false;
    int tileWidth = 16;
    int tileHeight = 16;
    int tileHOffset = 0;
    int tileVOffset = 0;
    int tileHSep = 0;
    int tileVSep = 0;
    QImage image;

    // GMS 1.4 texture fields
    bool hTile = true;
    bool vTile = true;
    bool for3D = false;
    QVector<int> textureGroups = {0};

    double lastChanged = 45000.0;
};

struct PathPoint {
    double x = 0.0;
    double y = 0.0;
    double speed = 100.0;
};

struct PathResource {
    QString name;
    int kind = 0;            // 0=straight lines, 1=smooth curves
    bool closed = true;
    int precision = 4;
    QString backRoomName;    // Empty if none
    int backRoomIndex = -1;  // Preserved when referencing room index in GMX/GMK
    int hSnap = 16;
    int vSnap = 16;
    QVector<PathPoint> points;
    double lastChanged = 45000.0;
};

struct ScriptTabSection {
    QString name;
    QString code;
};

// Delphi TSynEdit / TStringList stores a single trailing line break as the terminator of the
// final line rather than an additional empty line, while Qt QPlainTextEdit treats every '\n'
// as starting a new block. Use these helpers when loading/saving code buffers in editors.
QString stripSingleTrailingNewline(const QString& text, bool* strippedOut = nullptr);
QString restoreSingleTrailingNewline(const QString& text, bool preferTrailingNewline = true);

// Splits a GMS 1.4 `.gml` script (with optional `#define <name>` sections) into ordered tabs.
QVector<ScriptTabSection> splitScriptDefineTabs(const QString& primaryName, const QString& rawCode);

// Composes ordered script tabs back into a single `.gml` string (plain for 1 tab, `#define` blocks for 2+).
QString composeScriptDefineTabs(const QVector<ScriptTabSection>& tabs, bool preferTrailingNewline = true);

struct ScriptResource {
    QString name;
    QString code;
    double lastChanged = 45000.0;
};

struct ShaderResource {
    QString name;
    QString type = QStringLiteral("GLSLES"); // GLSLES, GLSL, HLSL9, HLSL11
    QString vertexCode;
    QString fragmentCode;
};

struct FontRange {
    int start = 32;
    int end = 127;
};

struct FontGlyph {
    int character = 32;
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
    int shift = 0;
    int offset = 0;
};

struct FontResource {
    QString name;
    QString fontName = QStringLiteral("Arial");
    int size = 12;
    bool bold = false;
    bool italic = false;
    bool renderHq = true;
    int charset = 1;
    int aa = 3;
    bool includeTtf = false;
    QString ttfName;
    QVector<int> texGroups = {0};
    QVector<FontRange> ranges = {{32, 127}};

    // GMS 1.4 baked font texture atlas + glyph coordinates
    QVector<FontGlyph> glyphs;
    QImage atlasImage;
    bool atlasDirty = false; // Re-bake via FontAtlasBaker on save if true or empty

    double lastChanged = 45000.0;
};

struct TimelineMoment {
    int step = 0;
    QVector<ActionData> actions;
};

struct TimelineResource {
    QString name;
    QVector<TimelineMoment> moments;
    double lastChanged = 45000.0;
};

struct ObjectEvent {
    // 0=Create, 1=Destroy, 2=Alarm, 3=Step, 4=Collision, 5=Keyboard, 6=Mouse,
    // 7=Other, 8=Draw, 9=KeyPress, 10=KeyRelease, 11=Trigger(GM8)/Async(GMS14 -> type 7/enumb 60+)
    int eventType = 0;
    int eventNumb = 0;
    QString eventObjName; // Used when eventType == 4 (Collision)
    QString triggerName;  // Used when eventType == 11 (GM 8.x Trigger)
    QVector<ActionData> actions;
};

struct ObjectResource {
    QString name;
    QString spriteName;
    bool solid = false;
    bool visible = true;
    int depth = 0;
    bool persistent = false;
    QString parentName;
    QString maskName;
    QVector<ObjectEvent> events;

    // GMS 1.4 Box2D physics
    bool physicsObject = false;
    bool physicsSensor = false;
    int physicsShape = 0; // 0=circle, 1=box, 2=convex polygon
    double physicsDensity = 0.5;
    double physicsRestitution = 0.1;
    int physicsGroup = 0;
    double physicsLinearDamping = 0.1;
    double physicsAngularDamping = 0.1;
    double physicsFriction = 0.2;
    bool physicsAwake = true;
    bool physicsKinematic = false;
    QVector<QPointF> physicsShapePoints;

    double lastChanged = 45000.0;
};

struct RoomBackground {
    bool visible = false;
    bool foreground = false;
    QString bgName;
    int x = 0;
    int y = 0;
    bool tileH = true;
    bool tileV = true;
    int hSpeed = 0;
    int vSpeed = 0;
    bool stretch = false;
};

struct RoomView {
    bool visible = false;
    int xView = 0;
    int yView = 0;
    int wView = 640;
    int hView = 480;
    int xPort = 0;
    int yPort = 0;
    int wPort = 640;
    int hPort = 480;
    int hBorder = 32;
    int vBorder = 32;
    int hSpeed = -1;
    int vSpeed = -1;
    QString followObjName;
};

struct RoomInstance {
    QString objName;
    int x = 0;
    int y = 0;
    quint32 id = 100001;
    QString name;          // GMS: "inst_XXXXXXXX"; GM82: "XXXXXXXX"
    bool locked = false;
    QString creationCode;
    double scaleX = 1.0;
    double scaleY = 1.0;
    quint32 colour = 0xFFFFFFFFu;
    double rotation = 0.0;
};

struct RoomTile {
    QString bgName;
    int x = 0;
    int y = 0;
    int w = 16;
    int h = 16;
    int xo = 0;
    int yo = 0;
    quint32 id = 10000001;
    QString name;          // GMS: "tile_XXXXXXXX"
    int depth = 1000000;
    bool locked = false;
    quint32 colour = 0xFFFFFFFFu;
    double scaleX = 1.0;
    double scaleY = 1.0;
};

struct RoomMakerSettings {
    bool isSet = false;
    int editorWidth = 640;
    int editorHeight = 480;
    bool showGrid = true;
    bool showObjects = true;
    bool showTiles = true;
    bool showBackgrounds = true;
    bool showForegrounds = true;
    bool showViews = false;
    bool deleteUnderlyingObjects = false;
    bool deleteUnderlyingTiles = true;
    int currentTab = 0;
    int scrollX = 0;
    int scrollY = 0;
};

struct RoomResource {
    QString name;
    QString caption;
    int width = 640;
    int height = 480;
    int hSnap = 16;
    int vSnap = 16;
    bool isometric = false;
    int speed = 30;
    bool persistent = false;
    quint32 bgColor = 0xC0C0C0u; // Delphi BGR COLORREF
    bool showBgColor = true;
    QString creationCode;
    bool enableViews = false;
    bool clearViewBackground = true;
    bool clearDisplayBuffer = true;
    RoomMakerSettings makerSettings;
    RoomBackground backgrounds[8];
    RoomView views[8];
    QVector<RoomInstance> instances;
    QVector<RoomTile> tiles;

    // GMS 1.4 physics world
    bool physicsWorld = false;
    int physicsTop = 0;
    int physicsLeft = 0;
    int physicsRight = 1024;
    int physicsBottom = 768;
    double physicsGravityX = 0.0;
    double physicsGravityY = 10.0;
    double physicsPixToMeters = 0.1;

    double lastChanged = 45000.0;
};

struct TriggerResource {
    QString name;
    QString condition;
    int momentKind = 0; // 0=Step, 1=Begin Step, 2=End Step
    QString constantName;
};

struct IncludedFileResource {
    QString name;
    QString origName;
    QString filePath;
    bool isOriginal = true;
    quint32 size = 0;
    bool store = true;
    QByteArray data;
    int exportAction = 2; // 0=no export, 1=temp, 2=working dir, 3=custom dir
    QString exportDir;
    bool overwrite = false;
    bool freeData = true;
    bool removeEnd = true;
    bool exists = true;
    QMap<QString, qint64> configCopyToMask; // GMS per-config CopyToMask
    double lastChanged = 45000.0;
};

struct ExtensionFunction {
    QString name;
    QString externalName;
    int kind = 12; // 1=dll, 2=gml, 11=cdecl, 12=stdcall, etc.
    QString help;
    int returnType = 2; // 1=string, 2=real
    int argCount = 0;
    QVector<int> argTypes;
};

struct ExtensionConstant {
    QString name;
    QString value;
    bool hidden = false;
};

struct ExtensionProxyFile {
    QString name;
    qint64 targetMask = 0;
};

struct ExtensionFile {
    QString filename;
    QString origName;
    QString initFunction;
    QString finalFunction;
    int kind = 1; // 1=DLL, 2=GML, 3=ActionLib, 4=Generic, 5=JS
    bool uncompress = false;
    QMap<QString, qint64> configCopyToMask;
    QVector<ExtensionProxyFile> proxyFiles;
    QVector<ExtensionFunction> functions;
    QVector<ExtensionConstant> constants;
};

struct ExtensionResource {
    QString name;
    QString version = QStringLiteral("1.0.0");
    QString packageId;
    QString productId;
    QString date;
    QString license;
    QString description;
    QString helpFile;
    QString installDir;
    QString className;
    QString androidClassName;
    QString sourceDir;
    QString androidSourceDir;
    QString macSourceDir;
    QString macLinkerFlags;
    QString macCompilerFlags;
    QString androidInject;
    QString androidManifestInject;
    QString iosPlistInject;
    QString androidActivityInject;
    QString gradleInject;
    QStringList iosSystemFrameworks;
    QStringList iosThirdPartyFrameworks;
    QMap<QString, qint64> configCopyToMask;
    QStringList androidPermissions;
    QStringList includedResources;
    QVector<ExtensionFile> files;
    // Source directory on disk containing binary DLLs/GML/etc. for lossless copying on Save As
    QString payloadSourceDir;
    // Raw XML fallback for unknown future tags if needed
    QString rawXml;
};

struct MacroEntry {
    QString name;
    QString value;
};

struct GameInfoResource {
    QString rtfText;
    quint32 bgColor = 0xE1FFFFu; // Light yellow default (Delphi BGR)
    bool newWindow = false;
    QString caption = QStringLiteral("Game Information");
    int left = -1;
    int top = -1;
    int width = 600;
    int height = 400;
    bool border = true;
    bool resizable = true;
    bool onTop = false;
    bool freezeGame = true;
    double lastChanged = 45000.0;
};

// Exact GM 8.0 / 8.1 / 8.2 Global Game Settings
struct Gm8GameSettings {
    bool fullscreen = false;
    bool interpolatePixels = false;
    bool dontDrawBorder = false;
    bool displayCursor = true;
    int scaling = -1;
    bool allowResize = false;
    bool alwaysOnTop = false;
    quint32 clearColor = 0;
    bool setResolution = false;
    int colorDepth = 0;
    int resolution = 0;
    int frequency = 0;
    bool dontShowButtons = false;
    bool vsync = false;
    bool disableScreensaver = true;
    bool f4FullscreenToggle = true;
    bool f1HelpMenu = true;
    bool escCloseGame = true;
    bool f5SaveF6Load = true;
    bool f9Screenshot = true;
    bool treatCloseAsEsc = true;
    int priority = 0;
    bool freezeOnLoseFocus = false;
    int loadingBarMode = 1; // 0=none, 1=default, 2=custom
    QByteArray loadingBarBackPng;
    QByteArray loadingBarFrontPng;
    bool customLoadImage = false;
    QByteArray loadImageBytes;
    bool loadTransparent = false;
    int loadAlpha = 255;
    bool scaleProgressBar = true;
    QByteArray iconBytes; // .ico data
    bool showErrorMessages = true;
    bool logErrors = false;
    bool alwaysAbort = false;
    bool zeroUninitializedVars = false;
    bool errorOnUninitializedArgs = false;
    bool swapCreationEvents = false; // GM 8.2 setting

    QString author;
    QString version = QStringLiteral("100");
    double lastChanged = 45000.0;
    QString information;
    quint32 versionMajor = 1;
    quint32 versionMinor = 0;
    quint32 versionRelease = 0;
    quint32 versionBuild = 0;
    QString company;
    QString product;
    QString copyright;
    QString description;
    double buildTimestamp = 45000.0;
};

// GMS 1.4 Configuration (Configs/<Name>.config.gmx + Configs/<Name>/ assets)
struct GmsConfig {
    QString name = QStringLiteral("Default");
    // Ordered key-value list preserving all 675 <Options> tags verbatim
    QVector<QPair<QString, QString>> options;
    // Per-config macro overrides (if present in <Config>.config.gmx)
    QVector<MacroEntry> configMacros;
    // Source directory on disk (Configs/<Name>) for copying platform icons/splash/license on Save As
    QString assetSourceDir;

    QString optionValue(const QString& key, const QString& fallback = QString()) const;
    void setOptionValue(const QString& key, const QString& value);
};

// ============================================================================
// Per-resource dirty tracking for fast incremental saves (.project.gmx / .gm82)
// ============================================================================
struct ProjectDirtyState {
    // True when the project has never been saved to its current target path/format
    // or requires a full rewrite of all files.
    bool fullSaveRequired = true;

    bool projectIndexDirty = false;  // Root .project.gmx / .gm82 manifest
    bool settingsDirty = false;      // GM8 settings/, constants, extensions, game_information
    bool gameInfoDirty = false;      // help.rtf / game_information.rtf
    bool configsDirty = false;       // All GMS Configs/*.config.gmx
    bool includedFilesDirty = false; // All datafiles/ payloads
    bool triggersDirty = false;      // All GM8 triggers/

    QMap<ResourceCategory, QSet<QString>> dirtyResources;
    QMap<ResourceCategory, QSet<QString>> deletedResources;
    QSet<ResourceCategory> dirtyTrees; // Categories whose tree.yyd / index.yyd changed
    QSet<QString> dirtyConfigs;
    QSet<QString> deletedConfigs;

    void clearAllClean();
    void markFullSave();
    void markResourceDirty(ResourceCategory cat, const QString& name);
    void markResourceDeleted(ResourceCategory cat, const QString& name);
    void markResourceRenamed(ResourceCategory cat, const QString& oldName, const QString& newName);
    void markCategoryTreeDirty(ResourceCategory cat);
    bool isResourceDirty(ResourceCategory cat, const QString& name) const;
    bool hasCategoryChanges(ResourceCategory cat) const;
    bool hasAnyChanges() const;
};

// ============================================================================
// Unified Project Container
// ============================================================================
struct Project {
    ProjectDialect dialect = ProjectDialect::GMS14;
    QString filePath;    // Full path to .gmk / .gm81 / .gm82 / .project.gmx
    QString projectName = QStringLiteral("Untitled");

    quint32 gameId = 100000;
    QByteArray guid;     // 16 bytes for GM8.0/8.1
    quint32 lastInstanceId = 100000;
    quint32 lastTileId = 10000000;

    SlotList<SpriteResource> sprites;
    SlotList<SoundResource> sounds;
    SlotList<BackgroundResource> backgrounds;
    SlotList<PathResource> paths;
    SlotList<ScriptResource> scripts;
    SlotList<ShaderResource> shaders;
    SlotList<FontResource> fonts;
    SlotList<TimelineResource> timelines;
    SlotList<ObjectResource> objects;
    SlotList<RoomResource> rooms;
    SlotList<TriggerResource> triggers;

    QVector<MacroEntry> macros; // GM8 Constants / GMS Default Macros
    double triggersTimestamp = 45000.0;
    double constantsTimestamp = 45000.0;

    QVector<IncludedFileResource> includedFiles;
    QStringList gm8ExtensionPackages;
    QVector<ExtensionResource> gmsExtensions;

    GameInfoResource gameInfo;
    Gm8GameSettings gm8Settings;
    QVector<GmsConfig> gmsConfigs;
    QString activeConfigName = QStringLiteral("Default");

    QStringList libCreationCodes;
    QVector<int> roomOrder; // Room slot indices (GM8)

    // Tree structure per ResourceCategory (Sprites..Macros)
    QMap<ResourceCategory, ResourceTreeNode> trees;

    // GMS TutorialState preserved verbatim
    bool isTutorial = false;
    QString tutorialName;
    int tutorialPage = 0;

    bool dirty = false;
    ProjectDirtyState dirtyState;

    static Project createEmpty(ProjectDialect dialect);

    QString defaultFileName() const;
    bool resourceNameExists(const QString& name) const;
    QString generateUniqueName(ResourceCategory cat, const QString& basePrefix = QString()) const;
    ResourceTreeNode& ensureCategoryTree(ResourceCategory cat);
    const ResourceTreeNode* findCategoryTree(ResourceCategory cat) const;

    // Create a new empty resource of the given category, insert into slot list & return its name
    QString createResource(ResourceCategory cat, const QString& preferredName = QString());
    QString duplicateResource(ResourceCategory cat, const QString& sourceName);
    bool renameResource(ResourceCategory cat, const QString& oldName, const QString& newName);
    bool deleteResource(ResourceCategory cat, const QString& name);

    // Ensure every active resource appears in its category tree and rebuild roomOrder if empty
    void synchronizeTreesAndOrders();

    // Compatibility diagnostics when saving to a different dialect
    QStringList collectConversionWarnings(ProjectDialect targetDialect) const;
};

QString defaultPrefixForCategory(ResourceCategory cat);

} // namespace gmide
