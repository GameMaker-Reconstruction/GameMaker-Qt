cmake_minimum_required(VERSION 3.24)

project(GameMakerQt
    VERSION 0.1.0
    DESCRIPTION "Cross-platform Qt6 recreation of GameMaker 8 / GameMaker: Studio 1.4 IDE"
    LANGUAGES C CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# Work around CMake + Ninja double-encoding MSVC /showIncludes prefix on Chinese Windows under UTF-8 terminals
# (prevents Ninja from silently dropping all .h header dependencies and producing stale .obj ABI mismatches).
if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja" AND DEFINED CMAKE_CL_SHOWINCLUDES_PREFIX)
    string(ASCII 229 168 137 227 132 166 229 137 176 _gm_mojibake_zh_prefix)
    string(FIND "${CMAKE_CL_SHOWINCLUDES_PREFIX}" "${_gm_mojibake_zh_prefix}" _gm_mojibake_pos)
    if(NOT _gm_mojibake_pos EQUAL -1)
        string(ASCII 230 179 168 230 132 143 58 32 229 140 133 229 144 171 230 150 135 228 187 182 58 32 32 _gm_utf8_zh_prefix)
        set(CMAKE_CL_SHOWINCLUDES_PREFIX "${_gm_utf8_zh_prefix}")
        set(CMAKE_C_CL_SHOWINCLUDES_PREFIX "${_gm_utf8_zh_prefix}")
        set(CMAKE_CXX_CL_SHOWINCLUDES_PREFIX "${_gm_utf8_zh_prefix}")
    endif()
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets OPTIONAL_COMPONENTS LinguistTools)

# Work around QTBUG-137687: Qt <= 6.8.3 references legacy -framework AGL via WrapOpenGL::WrapOpenGL,
# which Apple removed from the macOS 26 / Xcode 26 SDK.
if(APPLE)
    foreach(_qt_gl_target IN ITEMS WrapOpenGL::WrapOpenGL Qt6::Gui)
        if(TARGET ${_qt_gl_target})
            get_target_property(_gl_libs ${_qt_gl_target} INTERFACE_LINK_LIBRARIES)
            if(_gl_libs)
                string(REPLACE "-framework;AGL" "" _gl_libs "${_gl_libs}")
                string(REPLACE "-framework AGL" "" _gl_libs "${_gl_libs}")
                list(FILTER _gl_libs EXCLUDE REGEX "^$|(^|/)AGL(\\.framework)?$")
                set_target_properties(${_qt_gl_target} PROPERTIES INTERFACE_LINK_LIBRARIES "${_gl_libs}")
            endif()
        endif()
    endforeach()
endif()

qt_standard_project_setup()

# Release binary size & dead-code elimination options
option(GMIDE_ENABLE_LTCG "Enable Link-Time Code Generation (/GL /LTCG or -flto) for smaller release binaries" OFF)
if(MSVC)
    add_compile_options($<$<OR:$<CONFIG:Release>,$<CONFIG:MinSizeRel>>:/Gy>
                        $<$<OR:$<CONFIG:Release>,$<CONFIG:MinSizeRel>>:/Gw>)
    add_link_options($<$<OR:$<CONFIG:Release>,$<CONFIG:MinSizeRel>>:/OPT:REF>
                     $<$<OR:$<CONFIG:Release>,$<CONFIG:MinSizeRel>>:/OPT:ICF>)
    if(GMIDE_ENABLE_LTCG)
        add_compile_options($<$<OR:$<CONFIG:Release>,$<CONFIG:MinSizeRel>>:/GL>)
        add_link_options($<$<OR:$<CONFIG:Release>,$<CONFIG:MinSizeRel>>:/LTCG>)
        set(CMAKE_STATIC_LINKER_FLAGS_RELEASE "${CMAKE_STATIC_LINKER_FLAGS_RELEASE} /LTCG")
        set(CMAKE_STATIC_LINKER_FLAGS_MINSIZEREL "${CMAKE_STATIC_LINKER_FLAGS_MINSIZEREL} /LTCG")
    endif()
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options($<$<OR:$<CONFIG:Release>,$<CONFIG:MinSizeRel>>:-ffunction-sections>
                        $<$<OR:$<CONFIG:Release>,$<CONFIG:MinSizeRel>>:-fdata-sections>)
    if(APPLE)
        add_link_options($<$<OR:$<CONFIG:Release>,$<CONFIG:MinSizeRel>>:-Wl,-dead_strip>)
    else()
        add_link_options($<$<OR:$<CONFIG:Release>,$<CONFIG:MinSizeRel>>:-Wl,--gc-sections>)
    endif()
    if(GMIDE_ENABLE_LTCG)
        add_compile_options($<$<OR:$<CONFIG:Release>,$<CONFIG:MinSizeRel>>:-flto>)
        add_link_options($<$<OR:$<CONFIG:Release>,$<CONFIG:MinSizeRel>>:-flto>)
    endif()
endif()

# Core domain library (no Qt Widgets dependency)
add_library(gmide_core STATIC
    src/core/ActionLibrary.h
    src/core/ActionLibrary.cpp
    src/core/AppSettings.h
    src/core/AppSettings.cpp
    src/core/Gm8ExtensionManager.h
    src/core/Gm8ExtensionManager.cpp
    src/core/KeyBindingsManager.h
    src/core/KeyBindingsManager.cpp
    src/core/LocalizationManager.h
    src/core/LocalizationManager.cpp
    src/core/ProjectDialect.h
    src/core/ProjectDialect.cpp
    src/core/ProjectModel.h
    src/core/ProjectModel.cpp
)
target_include_directories(gmide_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(gmide_core PUBLIC Qt6::Core Qt6::Gui)

# Public-domain minimal 7-Zip (.7z) C decoder (Igor Pavlov LZMA SDK 24.09) for GMS .gmez extraction
add_library(gm_lzma STATIC
    third_party/lzma/7zAlloc.c
    third_party/lzma/7zArcIn.c
    third_party/lzma/7zBuf.c
    third_party/lzma/7zCrc.c
    third_party/lzma/7zCrcOpt.c
    third_party/lzma/7zDec.c
    third_party/lzma/7zStream.c
    third_party/lzma/Bcj2.c
    third_party/lzma/Bra.c
    third_party/lzma/Bra86.c
    third_party/lzma/CpuArch.c
    third_party/lzma/Delta.c
    third_party/lzma/LzmaDec.c
    third_party/lzma/Lzma2Dec.c
    third_party/lzma/Ppmd7.c
    third_party/lzma/Ppmd7Dec.c
)
set_target_properties(gm_lzma PROPERTIES AUTOMOC OFF AUTORCC OFF AUTOUIC OFF)
target_include_directories(gm_lzma PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/lzma)
target_compile_definitions(gm_lzma PRIVATE Z7_PPMD_SUPPORT)
if(MSVC)
    target_compile_options(gm_lzma PRIVATE /W0)
else()
    target_compile_options(gm_lzma PRIVATE -w)
endif()

# 4-Format Persistence Backends (.gmk, .gm81, .gm82, .project.gmx)
add_library(gmide_formats STATIC
    src/formats/IProjectBackend.h
    src/formats/ArchiveExtractor.h
    src/formats/ArchiveExtractor.cpp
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
target_link_libraries(gmide_formats PUBLIC gmide_core Qt6::Core Qt6::Gui PRIVATE gm_lzma)
if(WIN32)
    target_link_libraries(gmide_formats PUBLIC gdi32)
endif()

# Third-party in-process audio codecs from git submodules (libogg + libvorbis + miniaudio)
set(GM_OGG_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${GM_OGG_GEN_DIR}/ogg")
file(WRITE "${GM_OGG_GEN_DIR}/ogg/config_types.h"
"#ifndef __CONFIG_TYPES_H__\n"
"#define __CONFIG_TYPES_H__\n"
"#include <stdint.h>\n"
"typedef int16_t ogg_int16_t;\n"
"typedef uint16_t ogg_uint16_t;\n"
"typedef int32_t ogg_int32_t;\n"
"typedef uint32_t ogg_uint32_t;\n"
"typedef int64_t ogg_int64_t;\n"
"typedef uint64_t ogg_uint64_t;\n"
"#endif\n"
)

add_library(gm_ogg STATIC
    third_party/ogg/src/bitwise.c
    third_party/ogg/src/framing.c
)
target_include_directories(gm_ogg PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/ogg/include
    ${GM_OGG_GEN_DIR}
)

add_library(gm_vorbis STATIC
    third_party/vorbis/lib/mdct.c
    third_party/vorbis/lib/smallft.c
    third_party/vorbis/lib/block.c
    third_party/vorbis/lib/envelope.c
    third_party/vorbis/lib/window.c
    third_party/vorbis/lib/lsp.c
    third_party/vorbis/lib/lpc.c
    third_party/vorbis/lib/analysis.c
    third_party/vorbis/lib/synthesis.c
    third_party/vorbis/lib/psy.c
    third_party/vorbis/lib/info.c
    third_party/vorbis/lib/floor1.c
    third_party/vorbis/lib/floor0.c
    third_party/vorbis/lib/res0.c
    third_party/vorbis/lib/mapping0.c
    third_party/vorbis/lib/registry.c
    third_party/vorbis/lib/codebook.c
    third_party/vorbis/lib/sharedbook.c
    third_party/vorbis/lib/lookup.c
    third_party/vorbis/lib/bitrate.c
    third_party/vorbis/lib/vorbisenc.c
    third_party/vorbis/lib/vorbisfile.c
)
target_include_directories(gm_vorbis
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/vorbis/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/vorbis/lib
)
target_link_libraries(gm_vorbis PUBLIC gm_ogg)
if(UNIX)
    target_link_libraries(gm_vorbis PUBLIC m)
endif()
if(MSVC)
    target_compile_definitions(gm_vorbis PRIVATE _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE)
    target_compile_options(gm_ogg PRIVATE /W0)
    target_compile_options(gm_vorbis PRIVATE /W0)
else()
    target_compile_options(gm_ogg PRIVATE -w)
    target_compile_options(gm_vorbis PRIVATE -w)
endif()

# Third-party GLSL ES frontend from git submodule (glslang, frontend AST only - no SPIR-V/binaries/tests)
set(BUILD_EXTERNAL OFF CACHE BOOL "" FORCE)
set(ENABLE_SPIRV OFF CACHE BOOL "" FORCE)
set(ENABLE_HLSL OFF CACHE BOOL "" FORCE)
set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
set(ENABLE_GLSLANG_BINARIES OFF CACHE BOOL "" FORCE)
set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
set(GLSLANG_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(ENABLE_PCH OFF CACHE BOOL "" FORCE)
set(ENABLE_RTTI ON CACHE BOOL "" FORCE)
set(ENABLE_EXCEPTIONS ON CACHE BOOL "" FORCE)
add_subdirectory(third_party/glslang EXCLUDE_FROM_ALL)
set_target_properties(glslang glslang-default-resource-limits PROPERTIES AUTOMOC OFF AUTORCC OFF AUTOUIC OFF)
if(MSVC)
    target_compile_options(glslang PRIVATE /W0)
    target_compile_options(glslang-default-resource-limits PRIVATE /W0)
else()
    target_compile_options(glslang PRIVATE -w)
    target_compile_options(glslang-default-resource-limits PRIVATE -w)
endif()

# Native high-performance C++20 asset & GML compiler library (pluggable multi-backend)
add_library(gmide_compiler STATIC
    src/compiler/CompilerTypes.h
    src/compiler/ICompilerBackend.h
    src/compiler/CompilerDriver.h
    src/compiler/CompilerDriver.cpp
    src/compiler/assets/BinaryBuffer.h
    src/compiler/assets/MiniaudioConfig.h
    src/compiler/assets/MiniaudioImpl.c
    src/compiler/assets/AudioTranscoder.h
    src/compiler/assets/AudioTranscoder.cpp
    src/compiler/assets/ShaderTranspiler.h
    src/compiler/assets/ShaderTranspiler.cpp
    src/compiler/assets/TexturePacker.h
    src/compiler/assets/TexturePacker.cpp
    src/compiler/frontend/GmlBuiltins.h
    src/compiler/frontend/GmlBuiltins.cpp
    src/compiler/frontend/GmlToken.h
    src/compiler/frontend/GmlLexer.h
    src/compiler/frontend/GmlLexer.cpp
    src/compiler/frontend/GmlAst.h
    src/compiler/frontend/GmlParser.h
    src/compiler/frontend/GmlParser.cpp
    src/compiler/frontend/DnDTranspiler.h
    src/compiler/frontend/DnDTranspiler.cpp
    src/compiler/backends/gms14/VmBytecode.h
    src/compiler/backends/gms14/GmlVmCodegen.h
    src/compiler/backends/gms14/GmlVmCodegen.cpp
    src/compiler/backends/gms14/IffWriter.h
    src/compiler/backends/gms14/IffWriter.cpp
    src/compiler/backends/gms14/Gms14IffBackend.h
    src/compiler/backends/gms14/Gms14IffBackend.cpp
    src/compiler/backends/gm8/Gm8ExeBackend.h
    src/compiler/backends/gm8/Gm8ExeBackend.cpp
    src/core/ToolchainRunner.h
    src/core/ToolchainRunner.cpp
)
target_include_directories(gmide_compiler
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src
           ${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniaudio
)
target_link_libraries(gmide_compiler
    PUBLIC gmide_formats gmide_core gm_vorbis gm_ogg Qt6::Core Qt6::Gui
    PRIVATE glslang::glslang glslang::glslang-default-resource-limits
)
if(UNIX AND NOT APPLE)
    target_link_libraries(gmide_compiler PUBLIC pthread dl)
endif()

# Standalone CLI compiler executable (invoked by IDE ToolchainRunner and usable from CI/CLI)
add_executable(gm_compiler
    src/compiler/cli/main.cpp
)
set_target_properties(gm_compiler PROPERTIES OUTPUT_NAME "gm-compiler")
target_link_libraries(gm_compiler PRIVATE gmide_compiler gmide_formats gmide_core Qt6::Core Qt6::Gui)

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
    src/debugger/GmsDebugTypes.h
    src/debugger/GmsDebugClient.h
    src/debugger/GmsDebugClient.cpp
    src/ui/debugger/GmsDebuggerWindow.h
    src/ui/debugger/GmsDebuggerWindow.cpp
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
    src/ui/dialogs/KeyBindingsRuntime.h
    src/ui/dialogs/KeyBindingsRuntime.cpp
    src/ui/dialogs/KeyBindingsDialog.h
    src/ui/dialogs/KeyBindingsDialog.cpp
    src/ui/dialogs/ConfigManagerDialog.h
    src/ui/dialogs/ConfigManagerDialog.cpp
    src/ui/dialogs/ProgressDialog.h
    src/ui/dialogs/ProgressDialog.cpp
    src/ui/dialogs/SearchInScriptsDialog.h
    src/ui/dialogs/SearchInScriptsDialog.cpp
    src/ui/dialogs/ProjectCheckWindows.h
    src/ui/dialogs/ProjectCheckWindows.cpp
)
target_include_directories(gmide_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(gmide_ui PUBLIC gmide_core gmide_formats gmide_compiler gmide_skin Qt6::Widgets)
if(WIN32)
    target_link_libraries(gmide_ui PUBLIC ws2_32)
endif()

# Main executable
set(GMIDE_APP_SOURCES
    src/app/main.cpp
)
if(WIN32)
    list(APPEND GMIDE_APP_SOURCES src/app/GameMakerQt.rc)
endif()

qt_add_executable(GameMakerQt
    ${GMIDE_APP_SOURCES}
)
set_target_properties(GameMakerQt PROPERTIES OUTPUT_NAME "GameMaker-Qt")
target_link_libraries(GameMakerQt PRIVATE gmide_ui gmide_formats gmide_skin gmide_core Qt6::Widgets)

if(WIN32)
    set_target_properties(GameMakerQt PROPERTIES WIN32_EXECUTABLE TRUE)
elseif(APPLE)
    set_target_properties(GameMakerQt PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_BUNDLE_NAME "GameMaker-Qt"
        MACOSX_BUNDLE_GUI_IDENTIFIER "io.github.gamemakerqt.ide"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_ICON_FILE "GameMaker-Qt.icns"
    )
endif()

if(APPLE)
    set(GMIDE_IDE_DATA_DIR "$<TARGET_FILE_DIR:GameMakerQt>/../Resources")
else()
    set(GMIDE_IDE_DATA_DIR "$<TARGET_FILE_DIR:GameMakerQt>")
endif()

# Copy extracted runtime resources next to the executable (or into .app/Contents/Resources on macOS)
add_custom_command(TARGET GameMakerQt POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${GMIDE_IDE_DATA_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/resources"
        "${GMIDE_IDE_DATA_DIR}/resources"
    COMMENT "Syncing GameMaker-Qt runtime resources..."
)

# Sync portable runtimes next to executables (GM8 Win32 runner on all hosts + host-platform GMS runner)
if(WIN32)
    set(GMIDE_HOST_RUNTIME_PLATFORM "windows")
elseif(APPLE)
    set(GMIDE_HOST_RUNTIME_PLATFORM "macos")
else()
    set(GMIDE_HOST_RUNTIME_PLATFORM "linux")
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/runtime/gm8/windows")
    add_custom_command(TARGET gm_compiler POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:gm_compiler>/runtime/gm8/windows"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/runtime/gm8/windows"
            "$<TARGET_FILE_DIR:gm_compiler>/runtime/gm8/windows"
        COMMENT "Syncing portable GM 8.x runtime..."
    )
    add_custom_command(TARGET GameMakerQt POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${GMIDE_IDE_DATA_DIR}/runtime/gm8/windows"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/runtime/gm8/windows"
            "${GMIDE_IDE_DATA_DIR}/runtime/gm8/windows"
        COMMENT "Syncing portable GM 8.x runtime..."
    )
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/runtime/gms/${GMIDE_HOST_RUNTIME_PLATFORM}")
    add_custom_command(TARGET GameMakerQt POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${GMIDE_IDE_DATA_DIR}/runtime/gms/${GMIDE_HOST_RUNTIME_PLATFORM}"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/runtime/gms/${GMIDE_HOST_RUNTIME_PLATFORM}"
            "${GMIDE_IDE_DATA_DIR}/runtime/gms/${GMIDE_HOST_RUNTIME_PLATFORM}"
        COMMENT "Syncing portable GMS 1.4 (${GMIDE_HOST_RUNTIME_PLATFORM}) runtime..."
    )
    if(UNIX AND NOT APPLE AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/runtime/gms/linux/runner")
        add_custom_command(TARGET GameMakerQt POST_BUILD
            COMMAND chmod +x "${GMIDE_IDE_DATA_DIR}/runtime/gms/linux/runner"
        )
    elseif(APPLE AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/runtime/gms/macos/YoYoRunner.app/Contents/MacOS/Mac_Runner")
        add_custom_command(TARGET GameMakerQt POST_BUILD
            COMMAND chmod +x "${GMIDE_IDE_DATA_DIR}/runtime/gms/macos/YoYoRunner.app/Contents/MacOS/Mac_Runner"
        )
    endif()
endif()

# Localization scaffolding (translations/*.ts -> *.qm)
file(GLOB GMIDE_TS_FILES "${CMAKE_CURRENT_SOURCE_DIR}/resources/translations/*.ts")
if(GMIDE_TS_FILES AND TARGET Qt6::lrelease)
    qt_add_translations(GameMakerQt TS_FILES ${GMIDE_TS_FILES})
endif()
