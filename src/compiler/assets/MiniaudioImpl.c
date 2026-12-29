/* Single compilation unit for miniaudio's pure in-memory decoders (WAV/MP3/FLAC)
 * and resampler/channel/format converter. Device I/O and audio engine backends
 * are disabled so gmide_compiler has zero OS audio runtime dependencies. */
#define MA_NO_DEVICE_IO
#define MA_NO_ENGINE
#define MA_NO_NODE_GRAPH
#define MA_NO_GENERATION
#define MA_NO_ENCODING
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_THREADING
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
