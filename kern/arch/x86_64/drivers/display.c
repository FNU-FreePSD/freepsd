#include "defs.h"
#include "display_driver.h"
#include "inc/abi.h"
#include "realmode.h"
#include "vesa.h"
#include "virtio_gpu.h"
#include "x86.h"

#define VBE_DISPI_IOPORT_INDEX 0x01CE
#define VBE_DISPI_IOPORT_DATA 0x01CF
#define VBE_DISPI_INDEX_ID 0x0
#define VBE_DISPI_INDEX_XRES 0x1
#define VBE_DISPI_INDEX_YRES 0x2
#define VBE_DISPI_INDEX_BPP 0x3
#define VBE_DISPI_INDEX_ENABLE 0x4
#define VBE_DISPI_INDEX_VIRT_WIDTH 0x6
#define VBE_DISPI_INDEX_VIDEO_MEMORY_64K 0xa

static inline void dispi_write(uint16_t reg, uint16_t val) {
  outw(VBE_DISPI_IOPORT_INDEX, reg);
  outw(VBE_DISPI_IOPORT_DATA, val);
}

static inline uint16_t dispi_read(uint16_t reg) {
  outw(VBE_DISPI_IOPORT_INDEX, reg);
  return inw(VBE_DISPI_IOPORT_DATA);
}

static int dispi_detected;

void display_probe(void) {
  dispi_detected = (dispi_read(VBE_DISPI_INDEX_ID) & 0xfff0) == 0xb0c0;
}

void display_use_gpu(void) { dispi_detected = 0; }

int framebuffer_has_dispi(void) { return dispi_detected; }

uint64_t framebuffer_vram(void) {
  if ((dispi_read(VBE_DISPI_INDEX_ID) & 0xfff0) == 0xb0c0)
    return (uint64_t)dispi_read(VBE_DISPI_INDEX_VIDEO_MEMORY_64K) * 65536;
  return vesa_video_memory_known();
}

static int vesa_mode_now = -1;

static int display_set_vesa_mode(uint w, uint h) {
  struct vesa_modeinfo mi;
  uint ow = framebuffer_width(), oh = framebuffer_height();
  struct fnu_framebuffer next = *fbmode();
  uint64_t need;

  if (!vesa_available())
    return -1;
  if (vesa_set_mode(w, h, &mi) < 0)
    return -1;
  if (mi.phys_base == 0 || mi.pitch < mi.width * (mi.bpp / 8)) {
    vesa_set_mode(ow, oh, &mi);
    return -1;
  }

  next.base = mi.phys_base;
  next.width = mi.width;
  next.height = mi.height;
  next.pitch = mi.pitch;
  next.bpp = mi.bpp;
  next.red_pos = mi.red_pos;
  next.red_size = mi.red_size;
  next.green_pos = mi.green_pos;
  next.green_size = mi.green_size;
  next.blue_pos = mi.blue_pos;
  next.blue_size = mi.blue_size;
  need = (uint64_t)mi.pitch * mi.height;
  if (vesa_video_memory() > need)
    need = vesa_video_memory();
  if (framebuffer_reconfigure(&next, need) < 0) {
    vesa_set_mode(ow, oh, &mi);
    return -1;
  }
  vesa_mode_now = mi.mode;
  return 0;
}

// screen back after S3?
int display_back_after_s3(void) {
  return virtio_gpu_available() || dispi_detected || !framebuffer_available() || display_resume_bios();
}

// for the VIDEO line
const char *display_resume_how(void) {
  if (virtio_gpu_available())
    return "by the virtio device";
  if (dispi_detected)
    return "by its own registers";
  if (display_resume_bios())
    return realmode_available() ? "by the video bios in real mode" : "by the video bios in x86emu";
  return "dark, no video bios to post";
}

// SLEEP
// bios POST or not? under UEFI only the rom the loader kept works
int display_resume_bios(void) {
  if (virtio_gpu_available())
    return 0;
  if (!realmode_available())
    return !dispi_detected && framebuffer_available() && x86bios_has_rom();
  return !framebuffer_available() || (!dispi_detected && vesa_available());
}

// the bios's record of the adapter, for a resume without POST
void display_suspend(void) {
  if (display_resume_bios() && framebuffer_available() && vesa_available() && vesa_state_save() < 0)
    printf("display: the video bios keeps no state to come back to\n");
}

static int fits(uint16_t mode __unused, uint w, uint h, uint bpp, void *arg) {
  uint *best = arg;

  if (w <= framebuffer_width() && h <= framebuffer_height() && bpp >= 24 && w * h > best[0] * best[1]) {
    best[0] = w;
    best[1] = h;
  }
  return 0;
}

// old mode, else the biggest the bios has
static void resume_mode(void) {
  struct vesa_modeinfo mi;
  uint best[2] = {0, 0};

  if (vesa_set_mode(framebuffer_width(), framebuffer_height(), &mi) == 0 && mi.phys_base == fbmode()->base &&
      mi.pitch == framebuffer_pitch() && mi.bpp == framebuffer_pixel_bytes() * 8)
    return;
  if (display_set_vesa_mode(framebuffer_width(), framebuffer_height()) == 0) {
    console_redraw();
    return;
  }
  vesa_each_mode(fits, best);
  if (best[0] != 0 && display_set_vesa_mode(best[0], best[1]) == 0)
    console_redraw();
  else
    printf("display: the video bios has no mode for the console\n");
}

// POST again (x86emu), mode, saved state
// after S4 under UEFI the GOP did it already
void display_resume(int state, int posted) {
  struct realregs r;
  int bios = display_resume_bios() && (state == 3 || realmode_available());

  if (virtio_gpu_available())
    return;
  if (bios && !posted) {
    pm_trace_step(PMT_EMUPOST, 0);
    if (x86bios_post() < 0) {
      printf("display: the video bios could not be posted again, not calling it\n");
      return;
    }
  }
  if (!framebuffer_available()) {
    if (realmode_available()) {
      memset(&r, 0, sizeof(r));
      r.ax = 0x0003;
      video_bios_int(&r);
    }
    console_redraw();
    return;
  }
  if (dispi_detected) {
    dispi_write(VBE_DISPI_INDEX_ENABLE, 0);
    dispi_write(VBE_DISPI_INDEX_XRES, (uint16_t)framebuffer_width());
    dispi_write(VBE_DISPI_INDEX_YRES, (uint16_t)framebuffer_height());
    dispi_write(VBE_DISPI_INDEX_BPP, (uint16_t)(framebuffer_pixel_bytes() * 8));
    dispi_write(VBE_DISPI_INDEX_VIRT_WIDTH, (uint16_t)(framebuffer_pitch() / framebuffer_pixel_bytes()));
    dispi_write(VBE_DISPI_INDEX_ENABLE, 0x01 | 0x40);
    inb(0x3da);
    outb(0x3c0, 0x20);
  } else if (bios && vesa_available()) {
    resume_mode();
  }
  if (bios) {
    pm_trace_step(PMT_VBESTATE, 0);
    vesa_state_restore();
  }
  framebuffer_repaint();
}

int display_set_resolution(uint w, uint h) {
  uint ow = framebuffer_width(), oh = framebuffer_height();
  struct fnu_framebuffer next = *fbmode();
  uint32_t new_pitch = w * 4;
  uint64_t need = (uint64_t)new_pitch * h;
  uint64_t vram;

  if (virtio_gpu_available())
    return virtio_gpu_set_resolution(w, h);
  if (!framebuffer_available())
    return -1;
  if (w < 320 || h < 200 || w > 8192 || h > 8192 || (w % 8) != 0)
    return -1;
  if (!dispi_detected)
    return display_set_vesa_mode(w, h);
  vram = (uint64_t)dispi_read(VBE_DISPI_INDEX_VIDEO_MEMORY_64K) * 65536;
  if (vram != 0 && need > vram)
    return -1;

  dispi_write(VBE_DISPI_INDEX_ENABLE, 0);
  dispi_write(VBE_DISPI_INDEX_XRES, (uint16_t)w);
  dispi_write(VBE_DISPI_INDEX_YRES, (uint16_t)h);
  dispi_write(VBE_DISPI_INDEX_BPP, 32);
  dispi_write(VBE_DISPI_INDEX_VIRT_WIDTH, (uint16_t)w);
  dispi_write(VBE_DISPI_INDEX_ENABLE, 0x01 | 0x40);
  if (dispi_read(VBE_DISPI_INDEX_XRES) != w ||
      dispi_read(VBE_DISPI_INDEX_YRES) != h) {
    dispi_write(VBE_DISPI_INDEX_XRES, (uint16_t)ow);
    dispi_write(VBE_DISPI_INDEX_YRES, (uint16_t)oh);
    dispi_write(VBE_DISPI_INDEX_ENABLE, 0x01 | 0x40);
    return -1;
  }

  next.width = w;
  next.height = h;
  next.pitch = new_pitch;
  next.bpp = 32;
  if (framebuffer_reconfigure(&next, 0) < 0) {
    dispi_write(VBE_DISPI_INDEX_XRES, (uint16_t)ow);
    dispi_write(VBE_DISPI_INDEX_YRES, (uint16_t)oh);
    dispi_write(VBE_DISPI_INDEX_ENABLE, 0x01 | 0x40);
    return -1;
  }
  printf("VBE: resolution changed to %dx%d\n", w, h);
  return 0;
}

int display_can_modeset(void) {
  return virtio_gpu_available() ||
         (framebuffer_available() && (dispi_detected || realmode_available()));
}

#define ANYMODE_MAX 64
static struct {
  uint16_t w, h;
} anymodes[ANYMODE_MAX];
static int nanymodes;

static int listed(void) {
  return !virtio_gpu_available() && !dispi_detected && framebuffer_available() &&
         realmode_available() && vesa_available();
}

static int anymode_number(uint w, uint h) {
  int i;

  for (i = 0; i < nanymodes; i++)
    if (anymodes[i].w == w && anymodes[i].h == h)
      return FNU_M_VESA_BASE + i;
  if (nanymodes == ANYMODE_MAX)
    return -1;
  anymodes[nanymodes].w = (uint16_t)w;
  anymodes[nanymodes].h = (uint16_t)h;
  return FNU_M_VESA_BASE + nanymodes++;
}

static void mode_fill(struct fnu_video_info *vi, int mode, uint w, uint h,
                      uint bpp) {
  const struct fnu_framebuffer *info = fbmode();
  const struct console_font *f = framebuffer_face(w);
  uint cw, ch;

  memset(vi, 0, sizeof(*vi));
  vi->vi_mode = mode;
  vi->vi_flags = FNU_V_INFO_COLOR | FNU_V_INFO_GRAPHICS | FNU_V_INFO_LINEAR |
                 (listed() ? FNU_V_INFO_VESA : FNU_V_INFO_NONVGA);
  vi->vi_width = (int)w;
  vi->vi_height = (int)h;
  vi->vi_cwidth = (int)f->width;
  vi->vi_cheight = (int)f->height;
  vi->vi_depth = (int)bpp;
  vi->vi_planes = 1;
  vi->vi_mem_model = FNU_V_INFO_MM_DIRECT;
  vi->vi_pixel_size = (int)((bpp + 7) / 8);
  cw = w;
  ch = h;
  display_get_resolution(&cw, &ch, 0);
  if (cw == w && ch == h) {
    vi->vi_buffer = framebuffer_phys();
    vi->vi_buffer_size = (uint64_t)framebuffer_pitch() * framebuffer_height();
    vi->vi_pixel_fields[0] = info->red_pos;
    vi->vi_pixel_fields[1] = info->green_pos;
    vi->vi_pixel_fields[2] = info->blue_pos;
    vi->vi_pixel_fsizes[0] = info->red_size;
    vi->vi_pixel_fsizes[1] = info->green_size;
    vi->vi_pixel_fsizes[2] = info->blue_size;
  }
}

static int vesa_current_number(void) {
  uint w, h, bpp;
  int i;

  if (vesa_mode_now >= 0)
    return vesa_mode_now;
  display_get_resolution(&w, &h, &bpp);
  for (i = FNU_M_VESA_BASE; i <= FNU_M_VESA_MODE_MAX; i++) {
    uint mw, mh, mbpp;

    if (vesa_mode_lookup((uint16_t)i, &mw, &mh, &mbpp) == 0 && mw == w &&
        mh == h && mbpp == bpp)
      return vesa_mode_now = i;
  }
  return -1;
}

// FNU_FBGETMODE
int display_mode_current(void) {
  uint w, h;

  if (listed())
    return vesa_current_number();
  display_get_resolution(&w, &h, 0);
  return anymode_number(w, h);
}

// FNU_FBMODEINFO
int display_mode_info(int mode, struct fnu_video_info *vi) {
  uint w, h, bpp;

  if (listed()) {
    if (mode < FNU_M_VESA_BASE || mode > FNU_M_VESA_MODE_MAX ||
        vesa_mode_lookup((uint16_t)mode, &w, &h, &bpp) < 0)
      return -1;
    mode_fill(vi, mode, w, h, bpp);
    return 0;
  }
  display_mode_current();
  if (mode < FNU_M_VESA_BASE || mode >= FNU_M_VESA_BASE + nanymodes)
    return -1;
  display_get_resolution(0, 0, &bpp);
  mode_fill(vi, mode, anymodes[mode - FNU_M_VESA_BASE].w,
            anymodes[mode - FNU_M_VESA_BASE].h, bpp);
  return 0;
}

// FNU_FBFINDMODE
int display_mode_find(uint w, uint h) {
  uint cw, ch;
  int i, best = -1;
  uint bestbpp = 0;

  if (listed()) {
    for (i = FNU_M_VESA_BASE; i <= FNU_M_VESA_MODE_MAX; i++) {
      uint mw, mh, mbpp;

      if (vesa_mode_lookup((uint16_t)i, &mw, &mh, &mbpp) == 0 && mw == w &&
          mh == h && mbpp > bestbpp) {
        best = i;
        bestbpp = mbpp;
      }
    }
    return best;
  }
  display_get_resolution(&cw, &ch, 0);
  if (!display_can_modeset() && (cw != w || ch != h))
    return -1;
  display_mode_current();
  return anymode_number(w, h);
}

// FNU_FBSETMODE
int display_mode_set(int mode) {
  struct fnu_video_info vi;

  if (display_mode_info(mode, &vi) < 0)
    return -1;
  return display_set_resolution((uint)vi.vi_width, (uint)vi.vi_height);
}
