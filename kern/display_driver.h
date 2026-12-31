#ifndef FREEPSD_DISPLAY_DRIVER_H
#define FREEPSD_DISPLAY_DRIVER_H

#include "inc/bootinfo.h"

struct console_font;
struct fnu_framebuffer *fbmode(void);
const struct console_font *framebuffer_face(uint w);
uint framebuffer_pitch(void);
uint framebuffer_pixel_bytes(void);
void framebuffer_repaint(void);
int framebuffer_reconfigure(const struct fnu_framebuffer *next, uint64_t remap);
void display_probe(void);
void display_use_gpu(void);

#endif
