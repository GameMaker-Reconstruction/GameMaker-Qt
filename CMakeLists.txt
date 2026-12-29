cmake_minimum_required(VERSION 3.24)

project(GameMakerQt
    VERSION 0.1.0
    DESCRIPTION "Cross-platform Qt6 recreation of GameMaker 8 / GameMaker: Studio 1.4 IDE"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Multimedia LinguistTools)

qt_standard_project_setup()

# Core domain library (no Qt Widgets dependency)
add_library(gmide_core STATIC
    src/core/ActionLibrary.h
    src/core/ActionLibrary.cpp
    src/core/AppSettings.h
    src/core/AppSettings.cpp
    src/core/LocalizationManager.h
    src/core/LocalizationManager.cpp
    src/core/ProjectDialect.h
    src/core/ProjectDialect.cpp
    src/core/ProjectModel.h
    src/core/ProjectModel.cpp
    src/core/ToolchainRunner.h
    src/core/ToolchainRunner.cpp
)
target_include_directories(gmide_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(gmide_core PUBLIC Qt6::Core Qt6::Gui)

# 4-Format Persistence Backends (.gmk, .gm81, .gm82, .project.gmx)
add_library(gmide_formats STATIC
    src/formats/IProjectBackend.h
    src/formats/FontAtlasBaker.h
    src/formats/FontAtlasBaker.cpp
    src/formats/GmkBackend.h
    src/formats/GmkBackend.cpp
    src/formats/Gm82Backend.h
    src/formats/Gm82Backend.cpp
    src/formats/GmxBackend.h
    src/formats/GmxBackend.cpp
    src/formats/ProjectIO.h
    src/formats/ProjectIO.cpp
)
target_include_directories(gmide_formats PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(gmide_formats PUBLIC gmide_core Qt6::Core Qt6::Gui)

# Skinning & icon resource library
add_library(gmide_skin STATIC
    src/skin/ColPalette.h
    src/skin/ColPalette.cpp
    src/skin/SkinManager.h
    src/skin/SkinManager.cpp
    src/skin/GmProxyStyle.h
    src/skin/GmProxyStyle.cpp
    src/skin/VclWindowFrame.h
    src/skin/VclWindowFrame.cpp
)
target_include_directories(gmide_skin PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(gmide_skin PUBLIC gmide_core Qt6::Widgets)
if(WIN32)
    target_link_libraries(gmide_skin PUBLIC dwmapi)
endif()

# UI library (MainWindow, WorkspaceWindowManager, CompileForm, Preferences, Code Engine & Resource Editors)
add_library(gmide_ui STATIC
    src/ui/code/GmlDictionary.h
    src/ui/code/GmlDictionary.cpp
    src/ui/code/GmlHighlighter.h
    src/ui/code/GmlHighlighter.cpp
    src/ui/code/CodeEditorWidget.h
    src/ui/code/CodeEditorWidget.cpp
    src/ui/editors/ResourceEditorWindow.h
    src/ui/editors/ResourceEditorWindow.cpp
    src/ui/editors/ScriptEditorForm.h
    src/ui/editors/ScriptEditorForm.cpp
    src/ui/editors/ShaderEditorForm.h
    src/ui/editors/ShaderEditorForm.cpp
    src/ui/editors/CodeActionEditorForm.h
    src/ui/editors/CodeActionEditorForm.cpp
    src/ui/editors/DnDActionWidgets.h
    src/ui/editors/DnDActionWidgets.cpp
    src/ui/editors/EventSelectorDialog.h
    src/ui/editors/EventSelectorDialog.cpp
    src/ui/editors/ActionParamsDialog.h
    src/ui/editors/ActionParamsDialog.cpp
    src/ui/editors/ObjectPhysicsShapeDialog.h
    src/ui/editors/ObjectPhysicsShapeDialog.cpp
    src/ui/editors/ObjectEditorForm.h
    src/ui/editors/ObjectEditorForm.cpp
    src/ui/editors/TimelineEditorForm.h
    src/ui/editors/TimelineEditorForm.cpp
    src/ui/editors/TriggerEditorDialog.h
    src/ui/editors/TriggerEditorDialog.cpp
    src/ui/editors/MacrosEditorDialog.h
    src/ui/editors/MacrosEditorDialog.cpp
    src/ui/editors/IncludedFileEditorForm.h
    src/ui/editors/IncludedFileEditorForm.cpp
    src/ui/editors/GameInfoEditorForm.h
    src/ui/editors/GameInfoEditorForm.cpp
    src/ui/editors/ImageProcessing.h
    src/ui/editors/ImageProcessing.cpp
    src/ui/editors/ImageEffectDialog.h
    src/ui/editors/ImageEffectDialog.cpp
    src/ui/editors/ImageEditorForm.h
    src/ui/editors/ImageEditorForm.cpp
    src/ui/editors/MaskEditorDialog.h
    src/ui/editors/MaskEditorDialog.cpp
    src/ui/editors/StripImportDialog.h
    src/ui/editors/StripImportDialog.cpp
    src/ui/editors/SpriteStripEditorForm.h
    src/ui/editors/SpriteStripEditorForm.cpp
    src/ui/editors/SpriteEditorForm.h
    src/ui/editors/SpriteEditorForm.cpp
    src/ui/editors/BackgroundEditorForm.h
    src/ui/editors/BackgroundEditorForm.cpp
    src/ui/editors/SoundEditorForm.h
    src/ui/editors/SoundEditorForm.cpp
    src/ui/editors/FontEditorForm.h
    src/ui/editors/FontEditorForm.cpp
    src/ui/editors/PathEditorForm.h
    src/ui/editors/PathEditorForm.cpp
    src/ui/editors/RoomEditorForm.h
    src/ui/editors/RoomEditorForm.cpp
    src/ui/editors/GlobalGameSettingsDialog.h
    src/ui/editors/GlobalGameSettingsDialog.cpp
    src/ui/editors/ExtensionEditorForm.h
    src/ui/editors/ExtensionEditorForm.cpp
    src/ui/main/CompileForm.h
    src/ui/main/CompileForm.cpp
    src/ui/main/ResourceTreeWidget.h
    src/ui/main/ResourceTreeWidget.cpp
    src/ui/main/WorkspaceWindowManager.h
    src/ui/main/WorkspaceWindowManager.cpp
    src/ui/main/MainWindow.h
    src/ui/main/MainWindow.cpp
    src/ui/dialogs/PreferencesDialog.h
    src/ui/dialogs/PreferencesDialog.cpp
    src/ui/dialogs/ConfigManagerDialog.h
    src/ui/dialogs/ConfigManagerDialog.cpp
)
target_include_directories(gmide_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(gmide_ui PUBLIC gmide_core gmide_formats gmide_skin Qt6::Widgets Qt6::Multimedia)

# Main executable
qt_add_executable(GameMakerQt
    src/app/main.cpp
)
set_target_properties(GameMakerQt PROPERTIES OUTPUT_NAME "GameMaker-Qt")
target_link_libraries(GameMakerQt PRIVATE gmide_ui gmide_formats gmide_skin gmide_core Qt6::Widgets)

if(WIN32)
    set_target_properties(GameMakerQt PROPERTIES WIN32_EXECUTABLE TRUE)
endif()

# Copy extracted runtime resources next to the executable for fast loading & skin customization
add_custom_command(TARGET GameMakerQt POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/resources"
        "$<TARGET_FILE_DIR:GameMakerQt>/resources"
    COMMENT "Syncing GameMaker-Qt runtime resources..."
)

# Localization scaffolding (translations/*.ts -> *.qm)
file(GLOB GMIDE_TS_FILES "${CMAKE_CURRENT_SOURCE_DIR}/resources/translations/*.ts")
if(GMIDE_TS_FILES)
    qt_add_translations(GameMakerQt TS_FILES ${GMIDE_TS_FILES})
endif()
