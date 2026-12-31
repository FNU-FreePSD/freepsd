// A small X11 client to exercise the port without a host Xlib or window manager.
#include <X11/X.h>
#include <X11/Xproto.h>
#include <errno.h>
#include <err.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define XCHECK_BYTE_ORDER 'B'
#else
#define XCHECK_BYTE_ORDER 'l'
#endif

static int fd;

static void transfer(void *data, size_t length, int sending) {
  unsigned char *p = data;
  while (length) {
    ssize_t n = sending ? write(fd, p, length) : read(fd, p, length);
    if (n < 0 && errno == EINTR)
      continue;
    if (n < 0)
      err(1, "X11 socket");
    if (n == 0)
      errx(1, "X11 connection closed");
    p += n;
    length -= n;
  }
}

int main(void) {
  struct sockaddr_un address = {.sun_family = AF_UNIX, .sun_path = "/tmp/.X11-unix/X0"};
  fd = socket(AF_UNIX, SOCK_STREAM, 0);
  if (fd < 0 || connect(fd, (struct sockaddr *)&address, sizeof(address)) < 0)
    err(1, "display :0");

  xConnClientPrefix request = {.byteOrder = XCHECK_BYTE_ORDER,
                                .majorVersion = X_PROTOCOL};
  transfer(&request, sizeof(request), 1);
  xConnSetupPrefix prefix;
  transfer(&prefix, sizeof(prefix), 0);
  size_t bytes = prefix.length * 4;
  if (prefix.success != 1 || bytes < sizeof(xConnSetup))
    errx(1, "X11 setup failed");
  xConnSetup *setup = malloc(bytes);
  if (!setup)
    err(1, "malloc");
  transfer(setup, bytes, 0);
  size_t offset = sizeof(*setup) + ((setup->nbytesVendor + 3) & ~3) +
                  setup->numFormats * sizeof(xPixmapFormat);
  if (!setup->numRoots || offset + sizeof(xWindowRoot) > bytes)
    errx(1, "missing X11 screen");
  xWindowRoot *root = (void *)((char *)setup + offset);
  printf("X11 %d, %dx%d. Click to change color, Esc to exit.\n",
         prefix.majorVersion, root->pixWidth, root->pixHeight);
  fflush(stdout);
  CARD32 window = setup->ridBase | 1;
  struct {
    xCreateWindowReq req;
    CARD32 color, mask;
  } create = {
    .req = {.reqType = X_CreateWindow, .length = sizeof(create) / 4,
            .wid = window, .parent = root->windowId,
            .x = root->pixWidth / 4, .y = root->pixHeight / 4,
            .width = root->pixWidth / 2, .height = root->pixHeight / 2,
            .mask = CWBackPixel | CWEventMask},
    .color = 0x2479ab,
    .mask = ExposureMask | KeyPressMask | KeyReleaseMask | ButtonPressMask |
            ButtonReleaseMask | PointerMotionMask
  };
  free(setup);
  transfer(&create, sizeof(create), 1);
  xResourceReq map = {.reqType = X_MapWindow, .length = sizeof(map) / 4, .id = window};
  transfer(&map, sizeof(map), 1);
  // No window manager is present to assign keyboard focus.
  xSetInputFocusReq focus = {.reqType = X_SetInputFocus, .revertTo = RevertToPointerRoot,
                             .length = sizeof(focus) / 4, .focus = window, .time = CurrentTime};
  transfer(&focus, sizeof(focus), 1);
  for (;;) {
    xEvent e;
    transfer(&e, sizeof(e), 0);
    int type = e.u.u.type & 127;
    if (type == X_Error)
      errx(1, "X11 error %d", e.u.u.detail);
    if (type == KeyPress && e.u.u.detail == 9)
      break;
    if (type == ButtonPress || type == KeyPress) {
      struct {
        xChangeWindowAttributesReq req;
        CARD32 color;
      } change = {
        .req = {.reqType = X_ChangeWindowAttributes, .length = sizeof(change) / 4,
                .window = window, .valueMask = CWBackPixel},
        .color = create.color ^ 0xffffff
      };
      create.color = change.color;
      transfer(&change, sizeof(change), 1);
      xClearAreaReq clear = {.reqType = X_ClearArea, .length = sizeof(clear) / 4,
                             .window = window};
      transfer(&clear, sizeof(clear), 1);
    }
  }
  close(fd);
  return 0;
}
