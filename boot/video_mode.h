#ifndef BOOT_VIDEO_MODE_H
#define BOOT_VIDEO_MODE_H

/* Zero selects firmware detection. Keep its helpers referenced in both builds. */
#ifndef VBE_WIDTH
#define VBE_WIDTH 0
#define VBE_HEIGHT 0
#endif
#ifndef VBE_FALLBACK_WIDTH
#define VBE_FALLBACK_WIDTH 1024
#endif
#ifndef VBE_FALLBACK_HEIGHT
#define VBE_FALLBACK_HEIGHT 768
#endif

#endif
