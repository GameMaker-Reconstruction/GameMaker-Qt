#pragma once

/* Shared miniaudio configuration across MiniaudioImpl.c, AudioTranscoder.cpp,
 * and SoundEditorForm.cpp so every translation unit uses identical ABI layouts.
 * High-level engine/node-graph/encoding/resource-manager subsystems are disabled
 * to minimize binary size while keeping decoders, resampling, and device I/O. */
#define MA_NO_ENGINE
#define MA_NO_NODE_GRAPH
#define MA_NO_GENERATION
#define MA_NO_ENCODING
#define MA_NO_RESOURCE_MANAGER

#include "miniaudio.h"
