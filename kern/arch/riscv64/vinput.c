#include "defs.h"
#include "kbdreg.h"
#include "rv.h"
#include "vio.h"

struct input_event { ushort type, code; int value; };
struct input {
  struct vio dev;
  struct vqueue events, status;
  struct input_event packet[VQ_N];
  int mouse, active;
};
static struct input devices[2];
static keyboard_t kbd;
static struct kbdxlate xlate;
static struct fnu_keymap keymap;
static struct fnu_accentmap accents;
static struct fnu_fkeytab keys[FNU_KB_NFKEYS];
static int unit = -1, dx, dy, wheel;
static uint buttons;

static int control(keyboard_t *k, uint64_t cmd, void *arg) {
  if (cmd == FNU_KBSETLEDS) {
    KBD_LED_VAL(k) = *(int *)arg;
    return 0;
  }
  return genkbd_modeioctl(k, &xlate, cmd, arg);
}
static void clear(keyboard_t *k) {
  (void)k;
  genkbd_clear_state(&xlate);
}
static const struct keyboard_switch ops = {.ioctl = control, .clear_state = clear};

static void feed(int sc) {
  uint32 c = genkbd_scancode(&kbd, &xlate, sc);
  if (c != FNU_NOKEY)
    console_key(&kbd, c);
  while ((c = genkbd_pending(&xlate)) != FNU_NOKEY)
    console_key(&kbd, c);
}

static void key(struct input_event e) {
  // Standard evdev codes through F12 follow set 1. Extended keys need E0.
  static const uchar extended[] = {
    0x1c, 0x1d, 0x35, 0x37, 0x38, 0, 0x47, 0x48, 0x49, 0x4b, 0x4d,
    0x4f, 0x50, 0x51, 0x52, 0x53
  };
  if (e.type != 1 || !e.code)
    return;
  int sc = e.code;
  if (sc > 88) {
    if (sc < 96 || sc >= 112 || !extended[sc - 96])
      return;
    sc = extended[sc - 96] | 0x100;
  }
  mtx_enter(&kbd_lock);
  if (sc & 0x100)
    feed(0xe0);
  feed((sc & 0xff) | (e.value ? 0 : 0x80));
  mtx_leave(&kbd_lock);
}

static void mouse(struct input_event e) {
  if (e.type == 2) {
    if (e.code == 0) dx = e.value;
    if (e.code == 1) dy = e.value;
    if (e.code == 8) wheel = e.value;
  } else if (e.type == 1 && e.code >= 272 && e.code <= 274) {
    uint bit = 1U << (e.code - 272);
    buttons = e.value ? buttons | bit : buttons & ~bit;
  } else if (e.type == 0 && e.code == 0) {
    wsmouse_input(unit, dx, -dy, wheel, buttons);
    dx = dy = wheel = 0;
  }
}

static void receive(struct input *d) {
  struct vqueue *q = &d->events;
  vio_write(&d->dev, 0x64, vio_read(&d->dev, 0x60));
  while (q->consumed != q->used.idx) {
    vio_fence();
    uint i = q->consumed++ % VQ_N, id = q->used.ring[i].id;
    if (id >= VQ_N)
      continue;
    if (q->used.ring[i].len == sizeof(struct input_event)) {
      if (d->mouse)
        mouse(d->packet[id]);
      else
        key(d->packet[id]);
    }
    vio_submit(q, id);
  }
  vio_write(&d->dev, 0x50, 0);
}
static void first(void) { receive(&devices[0]); }
static void second(void) { receive(&devices[1]); }

void rv_input_init(void) {
  uint slot = 0;
  int keyboard = 0;
  for (uint j = 0; j < 2; j++) {
    struct input *d = &devices[j];
    if (vio_open_next(&d->dev, 18, 0, slot))
      break;
    slot = ((uintptr_t)d->dev.regs - VIRTIO_VA) / PGSIZE + 1;
    volatile uchar *cfg = (volatile uchar *)d->dev.regs + 0x100;
    cfg[0] = 0x11; // VIRTIO_INPUT_CFG_EV_BITS
    cfg[1] = 2; // EV_REL
    vio_fence();
    d->mouse = cfg[2] != 0;
    if (vio_queue(&d->dev, 0, &d->events) || vio_queue(&d->dev, 1, &d->status))
      continue;
    if (d->mouse) {
      if (unit >= 0 || (unit = wsmouse_new()) < 0)
        continue;
      wsmouse_attach(unit);
    } else {
      if (keyboard)
        continue;
      keyboard = 1;
      kbd_init_struct(&kbd, "vkbd", FNU_KB_101, 0, 0);
      kbd_default_maps(&keymap, &accents, keys);
      kbd_set_maps(&kbd, &keymap, &accents, keys, FNU_KB_NFKEYS);
      kbd.kb_sw = &ops;
      KBD_FOUND_DEVICE(&kbd);
      KBD_PROBE_DONE(&kbd);
      KBD_INIT_DONE(&kbd);
      xlate.mode = FNU_KB_XLATE;
      kbd_register(&kbd);
    }
    for (uint i = 0; i < VQ_N; i++) {
      d->events.desc[i] = (struct vdesc){V2P(&d->packet[i]), sizeof(d->packet[i]), VQ_WRITE, 0};
      vio_submit(&d->events, i);
    }
    d->active = 1;
    plic_enable(d->dev.irq, j ? second : first);
    vio_write(&d->dev, 0x70, 15);
    vio_write(&d->dev, 0x50, 0);
    printf("VirtIO input: %s\n", d->mouse ? "mouse" : "keyboard");
  }
}

void rv_input_resume(void) {
  for (uint j = 0; j < nitems(devices); j++) {
    struct input *d = &devices[j];
    if (!d->active)
      continue;
    uint slot = ((uintptr_t)d->dev.regs - VIRTIO_VA) / PGSIZE;
    memset(&d->events, 0, sizeof(d->events));
    memset(&d->status, 0, sizeof(d->status));
    if (vio_open_next(&d->dev, 18, 0, slot) || vio_queue(&d->dev, 0, &d->events) ||
        vio_queue(&d->dev, 1, &d->status))
      panic("hibernate: cannot restart input");
    for (uint i = 0; i < VQ_N; i++) {
      d->events.desc[i] = (struct vdesc){V2P(&d->packet[i]), sizeof(d->packet[i]), VQ_WRITE, 0};
      vio_submit(&d->events, i);
    }
    vio_write(&d->dev, 0x70, 15);
    vio_write(&d->dev, 0x50, 0);
  }
}
