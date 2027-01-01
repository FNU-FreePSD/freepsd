#include "inc/abi.h"
#include "defs.h"
#include "rv.h"
#include "vio.h"
#include "virtio_gpu.h"

static struct vio gpu;
static struct vqueue control;
static uchar request[1024] __aligned(16), response[1024] __aligned(16);
static int stopped;
static uint native_width, native_height;

// Called with the common GPU lock, including from the console flush path.
static int command(void *cmd, uint n, void *out, uint size) {
  if (stopped || n > sizeof(request) || size > sizeof(response))
    return -1;
  memcpy(request, cmd, n);
  control.desc[0] = (struct vdesc){V2P(request), n, VQ_NEXT, 1};
  control.desc[1] = (struct vdesc){V2P(response), size, VQ_WRITE, 0};
  vio_submit(&control, 0);
  vio_write(&gpu, 0x50, 0);
  ulong start = cpu_counter();
  while (control.consumed == control.used.idx) {
    if (cpu_counter() - start > timebase) {
      stopped = 1;
      vio_write(&gpu, 0x70, 0);
      return -1;
    }
    cpu_relax();
  }
  vio_fence();
  uint slot = control.consumed++ % VQ_N;
  if (control.used.ring[slot].id || control.used.ring[slot].len != size)
    return -1;
  memcpy(out, response, size);
  return 0;
}

void rv_gpu_resume(void) {
  if (!native_width)
    return;
  memset(&control, 0, sizeof(control));
  stopped = 0;
  if (vio_open(&gpu, 16, 0) || vio_queue(&gpu, 0, &control))
    panic("hibernate: cannot restart GPU");
  control.avail.flags = 1;
  vio_write(&gpu, 0x70, 15);
  if (virtio_gpu_resume_transport())
    panic("hibernate: cannot restore scanout");
}

void rv_gpu_init(void) {
  if (vio_open(&gpu, 16, 0) || vio_queue(&gpu, 0, &control))
    return;
  control.avail.flags = 1;
  vio_write(&gpu, 0x70, 15);
  if (virtio_gpu_attach_transport(command))
    printf("vtgpu: scanout unavailable\n");
  else {
    native_width = virtio_gpu_width();
    native_height = virtio_gpu_height();
  }
}

#include "display_driver.h"
#include "font.h"

void display_probe(void) {}
void display_use_gpu(void) {}
uint64_t framebuffer_vram(void) {
  return virtio_gpu_available() ? (uint64_t)virtio_gpu_pitch() * virtio_gpu_height() : 0;
}

// The native scanout is always mode zero in the list of graphics modes.
static const uint modes[][2] = {{0, 0}, {640, 480}, {800, 600}, {1024, 768}, {1280, 800}};
static int current;

int display_mode_current(void) {
  return virtio_gpu_available() ? FNU_M_VESA_BASE + current : -1;
}

int display_mode_info(int mode, struct fnu_video_info *vi) {
  if (!virtio_gpu_available() || mode < FNU_M_VESA_BASE ||
      mode >= FNU_M_VESA_BASE + (int)nitems(modes))
    return -1;
  int i = mode - FNU_M_VESA_BASE;
  uint w = i ? modes[i][0] : native_width;
  uint h = i ? modes[i][1] : native_height;
  const struct console_font *font = framebuffer_face(w);
  *vi = (struct fnu_video_info){
      .vi_mode = mode, .vi_width = w, .vi_height = h,
      .vi_cwidth = font->width, .vi_cheight = font->height,
      .vi_flags = FNU_V_INFO_COLOR | FNU_V_INFO_GRAPHICS | FNU_V_INFO_LINEAR | FNU_V_INFO_NONVGA,
      .vi_depth = 32, .vi_planes = 1, .vi_pixel_size = 4,
      .vi_mem_model = FNU_V_INFO_MM_DIRECT, .vi_buffer_size = w * h * 4,
      .vi_pixel_fields = {16, 8, 0}, .vi_pixel_fsizes = {8, 8, 8}};
  return 0;
}
int display_mode_find(uint w, uint h) {
  if (virtio_gpu_available()) {
    if (w == native_width && h == native_height)
      return FNU_M_VESA_BASE;
    for (uint i = 1; i < nitems(modes); i++)
      if (w == modes[i][0] && h == modes[i][1])
        return FNU_M_VESA_BASE + i;
  }
  return -1;
}
int display_mode_set(int mode) {
  struct fnu_video_info vi;
  if (display_mode_info(mode, &vi) ||
      virtio_gpu_set_resolution(vi.vi_width, vi.vi_height))
    return -1;
  current = mode - FNU_M_VESA_BASE;
  return 0;
}
