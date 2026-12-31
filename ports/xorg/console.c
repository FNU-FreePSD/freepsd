#include "inputstr.h"
#include "scrnintstr.h"
#include "pixmapstr.h"
#include "os.h"
#include <sys/ioctl.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

static int console = -1;
static DeviceIntPtr mouse_device, keyboard;
static OsTimerPtr timer;
static unsigned char *previous;
static int width, height;
static unsigned buttons;
static ValuatorMask *motion;

void fnu_display(int *w, int *h)
{
    struct fnu_fbtype info;
    console = open("/dev/console", O_RDWR | O_CLOEXEC);
    if (console < 0 || ioctl(console, FNU_FBTYPE, &info) < 0 ||
        info.fb_depth != 32 || ioctl(console, FNU_FBCLAIM, 0) < 0)
        FatalError("Cannot acquire a 32-bit OpenProninx console\n");
    *w = width = info.fb_width;
    *h = height = info.fb_height;
    previous = malloc((size_t)width * height * 4);
    if (!previous)
        FatalError("Cannot allocate the display shadow\n");
}

static void input(void)
{
    // OpenProninx extended AT codes mapped to XKB evdev keycodes.
    static const unsigned char extended[] = {
        104, 105, 106, 107, 108, 110, 111, 112, 113, 114, 115, 116,
        117, 118, 119, 127, 133, 134, 135, 127
    };
    static const int map[] = {1, 3, 2};
    struct fnu_fbevent e;
    for (int i = 0; i < 256 && ioctl(console, FNU_FBEVENT, &e) == 0; i++) {
        if (e.key) {
            unsigned int code = e.key & 127;
            if (code >= 0x59 && code - 0x59 < sizeof(extended))
                code = extended[code - 0x59];
            else
                code += 8;
            QueueKeyboardEvents(keyboard, e.key & 128 ? KeyRelease : KeyPress, code);
            continue;
        }
        if (e.dx || e.dy) {
            valuator_mask_zero(motion);
            valuator_mask_set(motion, 0, e.dx);
            valuator_mask_set(motion, 1, -e.dy);
            QueuePointerEvents(mouse_device, MotionNotify, 0, POINTER_RELATIVE, motion);
        }
        for (int b = 0; b < 3; b++) {
            if ((buttons ^ e.buttons) & (1u << b))
                QueuePointerEvents(mouse_device, e.buttons & (1u << b) ? ButtonPress : ButtonRelease,
                                   map[b], 0, NULL);
        }
        buttons = e.buttons;
        if (e.wheel) {
            int b = e.wheel > 0 ? 4 : 5;
            QueuePointerEvents(mouse_device, ButtonPress, b, 0, NULL);
            QueuePointerEvents(mouse_device, ButtonRelease, b, 0, NULL);
        }
    }
}

static void present(Bool full)
{
    ScreenPtr screen = screenInfo.screens[0];
    PixmapPtr pixmap = screen->GetScreenPixmap(screen);
    unsigned char *pixels = pixmap->devPrivate.ptr;
    size_t stride = width * 4;
    if (pixmap->devKind != stride || pixmap->drawable.height != height)
        FatalError("Unsupported console pixmap layout\n");
    for (int y = 0; y < height;) {
        size_t offset = y * stride;
        if (!full && !memcmp(previous + offset, pixels + offset, stride)) {
            y++;
            continue;
        }
        int count = 1;
        while (y + count < height && (count + 1) * stride <= FNU_FB_MAX_BYTES &&
               (full || memcmp(previous + offset + count * stride,
                               pixels + offset + count * stride, stride)))
            count++;
        struct fnu_fbrows rows = {(uintptr_t)(pixels + offset), width, y, count};
        if (ioctl(console, FNU_FBROWS, &rows) < 0)
            FatalError("Console update failed: %s\n", strerror(errno));
        memcpy(previous + offset, pixels + offset, count * stride);
        y += count;
    }
}

static CARD32 refresh(OsTimerPtr t, CARD32 now, void *data)
{
    input();
    present(FALSE);
    return 16;
}

void fnu_start(DeviceIntPtr p, DeviceIntPtr k)
{
    mouse_device = p;
    keyboard = k;
    buttons = 0;
    motion = valuator_mask_new(2);
    if (!motion)
        FatalError("Could not allocate pointer state\n");
    present(TRUE);
    timer = TimerSet(NULL, 0, 16, refresh, NULL);
}

void fnu_stop(void)
{
    TimerFree(timer);
    timer = NULL;
    valuator_mask_free(&motion);
    free(previous);
    previous = NULL;
    if (console >= 0) {
        ioctl(console, FNU_FBRELEASE, 0);
        close(console);
        console = -1;
    }
}
