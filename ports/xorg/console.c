#include "inputstr.h"
#include "scrnintstr.h"
#include "pixmapstr.h"
#include "damage.h"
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
static DamagePtr damage;
static unsigned char *packed;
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
    packed = malloc(FNU_FB_MAX_BYTES);
    if (!packed)
        FatalError("Cannot allocate console transfer buffer\n");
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

static void present(PixmapPtr pixmap, int x, int y, int w, int h)
{
    size_t bytes = (size_t)w * 4;
    int limit = FNU_FB_MAX_BYTES / bytes;
    const unsigned char *src = (unsigned char *)pixmap->devPrivate.ptr +
        (size_t)y * pixmap->devKind + x * 4;
    if (!limit)
        FatalError("Console scanline too wide\n");
    while (h > 0) {
        int count = h < limit ? h : limit;
        const unsigned char *data = src;
        if (bytes != pixmap->devKind && count > 1) {
            for (int i = 0; i < count; i++)
                memcpy(packed + i * bytes, src + i * pixmap->devKind, bytes);
            data = packed;
        }
        struct fnu_fbrect rect = {(uintptr_t)data, x, y, w, count};
        if (ioctl(console, FNU_FBRECT, &rect) < 0)
            FatalError("Console update failed: %s\n", strerror(errno));
        src += count * pixmap->devKind;
        y += count;
        h -= count;
    }
}

static void present_damage(void)
{
    RegionPtr region = DamageRegion(damage);
    if (!RegionNotEmpty(region))
        return;
    ScreenPtr screen = screenInfo.screens[0];
    PixmapPtr pixmap = screen->GetScreenPixmap(screen);
    int count = RegionNumRects(region);
    BoxPtr boxes = RegionRects(region);
    /* Bound ioctl and synchronous GPU flush counts for fragmented regions. */
    if (count > 8) {
        boxes = RegionExtents(region);
        count = 1;
    }
    for (int i = 0; i < count; i++) {
        int x = boxes[i].x1 < 0 ? 0 : boxes[i].x1;
        int y = boxes[i].y1 < 0 ? 0 : boxes[i].y1;
        int right = boxes[i].x2 > width ? width : boxes[i].x2;
        int bottom = boxes[i].y2 > height ? height : boxes[i].y2;
        if (right > x && bottom > y)
            present(pixmap, x, y, right - x, bottom - y);
    }
    DamageEmpty(damage);
}

static CARD32 refresh(OsTimerPtr t, CARD32 now, void *data)
{
    input();
    present_damage();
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
    ScreenPtr screen = screenInfo.screens[0];
    PixmapPtr pixmap = screen->GetScreenPixmap(screen);
    if (pixmap->devKind != width * 4 || pixmap->drawable.height != height)
        FatalError("Unsupported console pixmap layout\n");
    /* Internal drawing includes the software cursor and its saved background. */
    damage = DamageCreate(NULL, NULL, DamageReportNone, TRUE, screen, NULL);
    if (!damage)
        FatalError("Cannot track display changes\n");
    DamageRegister(&pixmap->drawable, damage);
    present(pixmap, 0, 0, width, height);
    timer = TimerSet(NULL, 0, 16, refresh, NULL);
}

void fnu_stop(void)
{
    TimerFree(timer);
    timer = NULL;
    valuator_mask_free(&motion);
    if (damage)
        DamageDestroy(damage);
    damage = NULL;
    free(packed);
    packed = NULL;
    if (console >= 0) {
        ioctl(console, FNU_FBRELEASE, 0);
        close(console);
        console = -1;
    }
}
