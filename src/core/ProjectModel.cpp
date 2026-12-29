#include "core/ProjectModel.h"

#include <QRandomGenerator>
#include <QUuid>

namespace gmide {

// ============================================================================
// ResourceTreeNode helpers
// ============================================================================
bool ResourceTreeNode::containsResource(const QString& resName) const {
    if (!isGroup && name == resName) {
        return true;
    }
    for (const ResourceTreeNode& ch : children) {
        if (ch.containsResource(resName)) {
            return true;
        }
    }
    return false;
}

bool ResourceTreeNode::renameResource(const QString& oldName, const QString& newName) {
    if (!isGroup && name == oldName) {
        name = newName;
        return true;
    }
    bool changed = false;
    for (ResourceTreeNode& ch : children) {
        if (ch.renameResource(oldName, newName)) {
            changed = true;
        }
    }
    return changed;
}

bool ResourceTreeNode::removeResource(const QString& resName) {
    for (int i = 0; i < children.size(); ++i) {
        if (!children[i].isGroup && children[i].name == resName) {
            children.removeAt(i);
            return true;
        }
        if (children[i].isGroup && children[i].removeResource(resName)) {
            return true;
        }
    }
    return false;
}

void ResourceTreeNode::collectResourceNames(QStringList& out) const {
    if (!isGroup) {
        if (!name.isEmpty()) {
            out.append(name);
        }
        return;
    }
    for (const ResourceTreeNode& ch : children) {
        ch.collectResourceNames(out);
    }
}

// ============================================================================
// GmsConfig helpers
// ============================================================================
QString GmsConfig::optionValue(const QString& key, const QString& fallback) const {
    for (const auto& kv : options) {
        if (kv.first == key) {
            return kv.second;
        }
    }
    return fallback;
}

void GmsConfig::setOptionValue(const QString& key, const QString& value) {
    for (auto& kv : options) {
        if (kv.first == key) {
            kv.second = value;
            return;
        }
    }
    options.append({key, value});
}

// ============================================================================
// Project helpers
// ============================================================================
QString defaultPrefixForCategory(ResourceCategory cat) {
    switch (cat) {
    case ResourceCategory::Sprites:       return QStringLiteral("sprite");
    case ResourceCategory::Sounds:        return QStringLiteral("sound");
    case ResourceCategory::Backgrounds:   return QStringLiteral("background");
    case ResourceCategory::Paths:         return QStringLiteral("path");
    case ResourceCategory::Scripts:       return QStringLiteral("script");
    case ResourceCategory::Shaders:       return QStringLiteral("shader");
    case ResourceCategory::Fonts:         return QStringLiteral("font");
    case ResourceCategory::Timelines:     return QStringLiteral("timeline");
    case ResourceCategory::Objects:       return QStringLiteral("object");
    case ResourceCategory::Rooms:         return QStringLiteral("room");
    case ResourceCategory::Triggers:      return QStringLiteral("trigger");
    case ResourceCategory::IncludedFiles: return QStringLiteral("datafile");
    case ResourceCategory::Extensions:    return QStringLiteral("extension");
    case ResourceCategory::Macros:        return QStringLiteral("MACRO");
    default:                              return QStringLiteral("resource");
    }
}

Project Project::createEmpty(ProjectDialect dialect) {
    Project p;
    p.dialect = dialect;
    p.projectName = QStringLiteral("Untitled");
    p.gameId = QRandomGenerator::global()->bounded(100000u, 99999999u);
    p.guid = QUuid::createUuid().toRfc4122();

    GmsConfig defCfg;
    defCfg.name = QStringLiteral("Default");
    defCfg.options = {
        {QStringLiteral("option_fullscreen"), QStringLiteral("false")},
        {QStringLiteral("option_interpolate"), QStringLiteral("false")},
        {QStringLiteral("option_noborder"), QStringLiteral("false")},
        {QStringLiteral("option_showcursor"), QStringLiteral("true")},
        {QStringLiteral("option_sizeable"), QStringLiteral("false")},
        {QStringLiteral("option_stayontop"), QStringLiteral("false")},
        {QStringLiteral("option_shortcircuit"), QStringLiteral("true")},
        {QStringLiteral("option_displayerrors"), QStringLiteral("true")},
        {QStringLiteral("option_abortonerror"), QStringLiteral("false")},
        {QStringLiteral("option_author"), QString()},
        {QStringLiteral("option_version_build"), QStringLiteral("0")},
        {QStringLiteral("option_version_company"), QString()},
        {QStringLiteral("option_version_copyright"), QString()},
        {QStringLiteral("option_version_description"), QString()},
        {QStringLiteral("option_version_major"), QStringLiteral("1")},
        {QStringLiteral("option_version_minor"), QStringLiteral("0")},
        {QStringLiteral("option_version_product"), QString()},
        {QStringLiteral("option_version_release"), QStringLiteral("0")},
        {QStringLiteral("option_windows_game_icon"), QStringLiteral("Configs\\Default\\windows\\runner_icon.ico")},
    };
    p.gmsConfigs.append(std::move(defCfg));
    p.activeConfigName = QStringLiteral("Default");

    p.gameInfo.rtfText = QStringLiteral("{\\rtf1\\ansi\\deff0{\\fonttbl{\\f0\\fnil Arial;}}\r\n"
                                        "\\viewkind4\\uc1\\pard\\f0\\fs20\\par\r\n}");
    p.synchronizeTreesAndOrders();
    p.dirty = false;
    return p;
}

QString Project::defaultFileName() const {
    switch (dialect) {
    case ProjectDialect::GM80:  return projectName + QStringLiteral(".gmk");
    case ProjectDialect::GM81:  return projectName + QStringLiteral(".gm81");
    case ProjectDialect::GM82:  return projectName + QStringLiteral(".gm82");
    case ProjectDialect::GMS14: return projectName + QStringLiteral(".project.gmx");
    }
    return projectName + QStringLiteral(".project.gmx");
}

bool Project::resourceNameExists(const QString& name) const {
    if (sprites.findByName(name) || sounds.findByName(name) || backgrounds.findByName(name) ||
        paths.findByName(name) || scripts.findByName(name) || shaders.findByName(name) ||
        fonts.findByName(name) || timelines.findByName(name) || objects.findByName(name) ||
        rooms.findByName(name) || triggers.findByName(name)) {
        return true;
    }
    for (const auto& f : includedFiles) {
        if (f.name == name) {
            return true;
        }
    }
    for (const auto& e : gmsExtensions) {
        if (e.name == name) {
            return true;
        }
    }
    for (const auto& m : macros) {
        if (m.name == name) {
            return true;
        }
    }
    return false;
}

QString Project::generateUniqueName(ResourceCategory cat, const QString& basePrefix) const {
    const QString prefix = basePrefix.isEmpty() ? defaultPrefixForCategory(cat) : basePrefix;
    for (int i = 0; i < 100000; ++i) {
        const QString candidate = QStringLiteral("%1%2").arg(prefix).arg(i);
        if (!resourceNameExists(candidate)) {
            return candidate;
        }
    }
    return prefix + QStringLiteral("_new");
}

ResourceTreeNode& Project::ensureCategoryTree(ResourceCategory cat) {
    auto it = trees.find(cat);
    if (it == trees.end()) {
        ResourceTreeNode root;
        root.isGroup = true;
        root.name = defaultPrefixForCategory(cat);
        it = trees.insert(cat, std::move(root));
    }
    return it.value();
}

const ResourceTreeNode* Project::findCategoryTree(ResourceCategory cat) const {
    const auto it = trees.constFind(cat);
    return (it == trees.constEnd()) ? nullptr : &it.value();
}

QString Project::createResource(ResourceCategory cat, const QString& preferredName) {
    const QString name = (!preferredName.isEmpty() && !resourceNameExists(preferredName))
                             ? preferredName
                             : generateUniqueName(cat);
    switch (cat) {
    case ResourceCategory::Sprites: {
        SpriteResource r;
        r.name = name;
        sprites.append(std::move(r));
        break;
    }
    case ResourceCategory::Sounds: {
        SoundResource r;
        r.name = name;
        sounds.append(std::move(r));
        break;
    }
    case ResourceCategory::Backgrounds: {
        BackgroundResource r;
        r.name = name;
        backgrounds.append(std::move(r));
        break;
    }
    case ResourceCategory::Paths: {
        PathResource r;
        r.name = name;
        paths.append(std::move(r));
        break;
    }
    case ResourceCategory::Scripts: {
        ScriptResource r;
        r.name = name;
        scripts.append(std::move(r));
        break;
    }
    case ResourceCategory::Shaders: {
        ShaderResource r;
        r.name = name;
        r.vertexCode = QStringLiteral(
            "//\n// Simple passthrough vertex shader\n//\n"
            "attribute vec3 in_Position;\n"
            "attribute vec4 in_Colour;\n"
            "attribute vec2 in_TextureCoord;\n\n"
            "varying vec2 v_vTexcoord;\n"
            "varying vec4 v_vColour;\n\n"
            "void main()\n{\n"
            "    vec4 object_space_pos = vec4( in_Position.x, in_Position.y, in_Position.z, 1.0);\n"
            "    gl_Position = gm_Matrices[MATRIX_WORLD_VIEW_PROJECTION] * object_space_pos;\n"
            "    v_vColour = in_Colour;\n"
            "    v_vTexcoord = in_TextureCoord;\n}\n");
        r.fragmentCode = QStringLiteral(
            "//\n// Simple passthrough fragment shader\n//\n"
            "varying vec2 v_vTexcoord;\n"
            "varying vec4 v_vColour;\n\n"
            "void main()\n{\n"
            "    gl_FragColor = v_vColour * texture2D( gm_BaseTexture, v_vTexcoord );\n}\n");
        shaders.append(std::move(r));
        break;
    }
    case ResourceCategory::Fonts: {
        FontResource r;
        r.name = name;
        r.atlasDirty = true;
        fonts.append(std::move(r));
        break;
    }
    case ResourceCategory::Timelines: {
        TimelineResource r;
        r.name = name;
        timelines.append(std::move(r));
        break;
    }
    case ResourceCategory::Objects: {
        ObjectResource r;
        r.name = name;
        objects.append(std::move(r));
        break;
    }
    case ResourceCategory::Rooms: {
        RoomResource r;
        r.name = name;
        const int slot = rooms.append(std::move(r));
        if (!roomOrder.contains(slot)) {
            roomOrder.append(slot);
        }
        break;
    }
    case ResourceCategory::Triggers: {
        TriggerResource r;
        r.name = name;
        r.constantName = name.toUpper();
        triggers.append(std::move(r));
        break;
    }
    case ResourceCategory::IncludedFiles: {
        IncludedFileResource r;
        r.name = name;
        r.origName = name;
        r.configCopyToMask.insert(activeConfigName, -1);
        includedFiles.append(std::move(r));
        break;
    }
    case ResourceCategory::Extensions: {
        ExtensionResource r;
        r.name = name;
        gmsExtensions.append(std::move(r));
        break;
    }
    case ResourceCategory::Macros: {
        MacroEntry m;
        m.name = name;
        m.value = QStringLiteral("0");
        macros.append(std::move(m));
        break;
    }
    default:
        return {};
    }

    dirty = true;
    return name;
}

QString Project::duplicateResource(ResourceCategory cat, const QString& sourceName) {
    const QString newName = generateUniqueName(cat, sourceName + QStringLiteral("_copy"));
    switch (cat) {
    case ResourceCategory::Sprites:
        if (const auto* s = sprites.findByName(sourceName)) {
            auto c = *s;
            c.name = newName;
            sprites.append(std::move(c));
            dirty = true;
            return newName;
        }
        break;
    case ResourceCategory::Sounds:
        if (const auto* s = sounds.findByName(sourceName)) {
            auto c = *s;
            c.name = newName;
            sounds.append(std::move(c));
            dirty = true;
            return newName;
        }
        break;
    case ResourceCategory::Backgrounds:
        if (const auto* s = backgrounds.findByName(sourceName)) {
            auto c = *s;
            c.name = newName;
            backgrounds.append(std::move(c));
            dirty = true;
            return newName;
        }
        break;
    case ResourceCategory::Paths:
        if (const auto* s = paths.findByName(sourceName)) {
            auto c = *s;
            c.name = newName;
            paths.append(std::move(c));
            dirty = true;
            return newName;
        }
        break;
    case ResourceCategory::Scripts:
        if (const auto* s = scripts.findByName(sourceName)) {
            auto c = *s;
            c.name = newName;
            scripts.append(std::move(c));
            dirty = true;
            return newName;
        }
        break;
    case ResourceCategory::Shaders:
        if (const auto* s = shaders.findByName(sourceName)) {
            auto c = *s;
            c.name = newName;
            shaders.append(std::move(c));
            dirty = true;
            return newName;
        }
        break;
    case ResourceCategory::Fonts:
        if (const auto* s = fonts.findByName(sourceName)) {
            auto c = *s;
            c.name = newName;
            fonts.append(std::move(c));
            dirty = true;
            return newName;
        }
        break;
    case ResourceCategory::Timelines:
        if (const auto* s = timelines.findByName(sourceName)) {
            auto c = *s;
            c.name = newName;
            timelines.append(std::move(c));
            dirty = true;
            return newName;
        }
        break;
    case ResourceCategory::Objects:
        if (const auto* s = objects.findByName(sourceName)) {
            auto c = *s;
            c.name = newName;
            objects.append(std::move(c));
            dirty = true;
            return newName;
        }
        break;
    case ResourceCategory::Rooms:
        if (const auto* s = rooms.findByName(sourceName)) {
            auto c = *s;
            c.name = newName;
            const int slot = rooms.append(std::move(c));
            roomOrder.append(slot);
            dirty = true;
            return newName;
        }
        break;
    case ResourceCategory::Triggers:
        if (const auto* s = triggers.findByName(sourceName)) {
            auto c = *s;
            c.name = newName;
            triggers.append(std::move(c));
            dirty = true;
            return newName;
        }
        break;
    default:
        break;
    }
    return {};
}

bool Project::renameResource(ResourceCategory cat, const QString& oldName, const QString& newName) {
    if (oldName == newName || newName.isEmpty()) {
        return false;
    }
    if (resourceNameExists(newName)) {
        return false;
    }

    bool ok = false;
    switch (cat) {
    case ResourceCategory::Sprites:
        if (auto* r = sprites.findByName(oldName)) {
            r->name = newName;
            ok = true;
            // Update object references
            for (int i = 0; i < objects.slotCount(); ++i) {
                if (auto* o = objects.atSlot(i)) {
                    if (o->spriteName == oldName) o->spriteName = newName;
                    if (o->maskName == oldName) o->maskName = newName;
                }
            }
        }
        break;
    case ResourceCategory::Sounds:
        if (auto* r = sounds.findByName(oldName)) { r->name = newName; ok = true; }
        break;
    case ResourceCategory::Backgrounds:
        if (auto* r = backgrounds.findByName(oldName)) {
            r->name = newName;
            ok = true;
            for (int i = 0; i < rooms.slotCount(); ++i) {
                if (auto* rm = rooms.atSlot(i)) {
                    for (auto& bg : rm->backgrounds) {
                        if (bg.bgName == oldName) bg.bgName = newName;
                    }
                    for (auto& t : rm->tiles) {
                        if (t.bgName == oldName) t.bgName = newName;
                    }
                }
            }
        }
        break;
    case ResourceCategory::Paths:
        if (auto* r = paths.findByName(oldName)) { r->name = newName; ok = true; }
        break;
    case ResourceCategory::Scripts:
        if (auto* r = scripts.findByName(oldName)) { r->name = newName; ok = true; }
        break;
    case ResourceCategory::Shaders:
        if (auto* r = shaders.findByName(oldName)) { r->name = newName; ok = true; }
        break;
    case ResourceCategory::Fonts:
        if (auto* r = fonts.findByName(oldName)) { r->name = newName; ok = true; }
        break;
    case ResourceCategory::Timelines:
        if (auto* r = timelines.findByName(oldName)) { r->name = newName; ok = true; }
        break;
    case ResourceCategory::Objects:
        if (auto* r = objects.findByName(oldName)) {
            r->name = newName;
            ok = true;
            for (int i = 0; i < objects.slotCount(); ++i) {
                if (auto* o = objects.atSlot(i)) {
                    if (o->parentName == oldName) o->parentName = newName;
                    for (auto& ev : o->events) {
                        if (ev.eventObjName == oldName) ev.eventObjName = newName;
                        for (auto& act : ev.actions) {
                            if (act.whoName == oldName) act.whoName = newName;
                        }
                    }
                }
            }
            for (int i = 0; i < rooms.slotCount(); ++i) {
                if (auto* rm = rooms.atSlot(i)) {
                    for (auto& v : rm->views) {
                        if (v.followObjName == oldName) v.followObjName = newName;
                    }
                    for (auto& inst : rm->instances) {
                        if (inst.objName == oldName) inst.objName = newName;
                    }
                }
            }
        }
        break;
    case ResourceCategory::Rooms:
        if (auto* r = rooms.findByName(oldName)) {
            r->name = newName;
            ok = true;
            for (int i = 0; i < paths.slotCount(); ++i) {
                if (auto* p = paths.atSlot(i)) {
                    if (p->backRoomName == oldName) p->backRoomName = newName;
                }
            }
        }
        break;
    case ResourceCategory::Triggers:
        if (auto* r = triggers.findByName(oldName)) {
            r->name = newName;
            ok = true;
            for (int i = 0; i < objects.slotCount(); ++i) {
                if (auto* o = objects.atSlot(i)) {
                    for (auto& ev : o->events) {
                        if (ev.triggerName == oldName) ev.triggerName = newName;
                    }
                }
            }
        }
        break;
    case ResourceCategory::IncludedFiles:
        for (auto& f : includedFiles) {
            if (f.name == oldName) { f.name = newName; ok = true; break; }
        }
        break;
    case ResourceCategory::Extensions:
        for (auto& e : gmsExtensions) {
            if (e.name == oldName) { e.name = newName; ok = true; break; }
        }
        break;
    case ResourceCategory::Macros:
        for (auto& m : macros) {
            if (m.name == oldName) { m.name = newName; ok = true; break; }
        }
        break;
    default:
        break;
    }

    if (ok) {
        if (trees.contains(cat)) {
            trees[cat].renameResource(oldName, newName);
        }
        dirty = true;
    }
    return ok;
}

bool Project::deleteResource(ResourceCategory cat, const QString& name) {
    bool ok = false;
    switch (cat) {
    case ResourceCategory::Sprites:     ok = sprites.removeByName(name); break;
    case ResourceCategory::Sounds:      ok = sounds.removeByName(name); break;
    case ResourceCategory::Backgrounds: ok = backgrounds.removeByName(name); break;
    case ResourceCategory::Paths:       ok = paths.removeByName(name); break;
    case ResourceCategory::Scripts:     ok = scripts.removeByName(name); break;
    case ResourceCategory::Shaders:     ok = shaders.removeByName(name); break;
    case ResourceCategory::Fonts:       ok = fonts.removeByName(name); break;
    case ResourceCategory::Timelines:   ok = timelines.removeByName(name); break;
    case ResourceCategory::Objects:     ok = objects.removeByName(name); break;
    case ResourceCategory::Rooms: {
        const int idx = rooms.indexOfName(name);
        if (idx >= 0) {
            rooms.clearSlot(idx);
            roomOrder.removeAll(idx);
            ok = true;
        }
        break;
    }
    case ResourceCategory::Triggers:    ok = triggers.removeByName(name); break;
    case ResourceCategory::IncludedFiles:
        for (int i = 0; i < includedFiles.size(); ++i) {
            if (includedFiles[i].name == name) { includedFiles.removeAt(i); ok = true; break; }
        }
        break;
    case ResourceCategory::Extensions:
        for (int i = 0; i < gmsExtensions.size(); ++i) {
            if (gmsExtensions[i].name == name) { gmsExtensions.removeAt(i); ok = true; break; }
        }
        break;
    case ResourceCategory::Macros:
        for (int i = 0; i < macros.size(); ++i) {
            if (macros[i].name == name) { macros.removeAt(i); ok = true; break; }
        }
        break;
    default:
        break;
    }

    if (ok) {
        if (trees.contains(cat)) {
            trees[cat].removeResource(name);
        }
        dirty = true;
    }
    return ok;
}

void Project::synchronizeTreesAndOrders() {
    auto syncCat = [&](ResourceCategory cat, const QStringList& names) {
        ResourceTreeNode& root = ensureCategoryTree(cat);
        for (const QString& n : names) {
            if (!root.containsResource(n)) {
                ResourceTreeNode leaf;
                leaf.name = n;
                leaf.isGroup = false;
                root.children.append(std::move(leaf));
            }
        }
    };

    syncCat(ResourceCategory::Sprites, sprites.activeNames());
    syncCat(ResourceCategory::Sounds, sounds.activeNames());
    syncCat(ResourceCategory::Backgrounds, backgrounds.activeNames());
    syncCat(ResourceCategory::Paths, paths.activeNames());
    syncCat(ResourceCategory::Scripts, scripts.activeNames());
    syncCat(ResourceCategory::Shaders, shaders.activeNames());
    syncCat(ResourceCategory::Fonts, fonts.activeNames());
    syncCat(ResourceCategory::Timelines, timelines.activeNames());
    syncCat(ResourceCategory::Objects, objects.activeNames());
    syncCat(ResourceCategory::Rooms, rooms.activeNames());
    syncCat(ResourceCategory::Triggers, triggers.activeNames());

    QStringList incNames;
    for (const auto& f : includedFiles) incNames.append(f.name);
    syncCat(ResourceCategory::IncludedFiles, incNames);

    QStringList extNames;
    for (const auto& e : gmsExtensions) extNames.append(e.name);
    syncCat(ResourceCategory::Extensions, extNames);

    QStringList macroNames;
    for (const auto& m : macros) macroNames.append(m.name);
    syncCat(ResourceCategory::Macros, macroNames);

    if (roomOrder.isEmpty()) {
        for (int i = 0; i < rooms.slotCount(); ++i) {
            if (rooms.hasSlot(i)) {
                roomOrder.append(i);
            }
        }
    }
}

QStringList Project::collectConversionWarnings(ProjectDialect targetDialect) const {
    QStringList warnings;
    const bool toGm8 = (targetDialect != ProjectDialect::GMS14);
    const bool toGms = (targetDialect == ProjectDialect::GMS14);

    if (toGm8) {
        if (shaders.activeCount() > 0) {
            warnings.append(QStringLiteral("%1 shader(s) cannot be stored in GM 8.x format and will be omitted.")
                                .arg(shaders.activeCount()));
        }
        if (gmsConfigs.size() > 1) {
            warnings.append(QStringLiteral("Only the active configuration will be preserved when saving to GM 8.x."));
        }
        int physObjCount = 0;
        for (int i = 0; i < objects.slotCount(); ++i) {
            if (const auto* o = objects.atSlot(i); o && o->physicsObject) {
                ++physObjCount;
            }
        }
        if (physObjCount > 0) {
            warnings.append(QStringLiteral("%1 object(s) use Box2D physics properties not supported by GM 8.x.")
                                .arg(physObjCount));
        }
        if (!gmsExtensions.isEmpty()) {
            warnings.append(QStringLiteral("%1 GMS 1.4 embedded extension(s) will be recorded by name only in GM 8.x.")
                                .arg(gmsExtensions.size()));
        }
        if (targetDialect == ProjectDialect::GM80 || targetDialect == ProjectDialect::GM81) {
            bool hasTransforms = false;
            for (int i = 0; i < rooms.slotCount(); ++i) {
                if (const auto* r = rooms.atSlot(i)) {
                    for (const auto& inst : r->instances) {
                        if (inst.scaleX != 1.0 || inst.scaleY != 1.0 ||
                            inst.rotation != 0.0 || inst.colour != 0xFFFFFFFFu) {
                            hasTransforms = true;
                            break;
                        }
                    }
                }
            }
            if (hasTransforms) {
                warnings.append(QStringLiteral("Room instance transforms (scale/rotation/colour) are not stored in .gmk/.gm81."));
            }
        }
    }

    if (toGms) {
        if (triggers.activeCount() > 0) {
            warnings.append(QStringLiteral("%1 GM 8.x trigger(s) are not supported by GameMaker: Studio 1.4 and will be omitted.")
                                .arg(triggers.activeCount()));
        }
        if (!gm8ExtensionPackages.isEmpty() && gmsExtensions.isEmpty()) {
            warnings.append(QStringLiteral("%1 GM 8.x .ged extension package reference(s) cannot be auto-converted to GMS .extension.gmx.")
                                .arg(gm8ExtensionPackages.size()));
        }
    }

    return warnings;
}

} // namespace gmide
