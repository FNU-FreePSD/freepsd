/* SPDX-License-Identifier: BSD-3-Clause */
/* X11 front end for the same BSD terminal emulator used by the console. */
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/Xutil.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <util.h>
#include "teken.h"

#define HISTORY_ROWS 512

struct cell {
    teken_char_t ch;
    teken_attr_t attr;
};

struct terminal {
    Display *display;
    Window window;
    GC gc;
    XFontStruct *font;
    teken_t parser;
    struct cell *cells, *history;
    int head, saved, offset;
    int master, cols, rows, cw, ch, bar, width, height;
    int drag_x, drag_y;
    int hidden, dirty, moving, focused;
};

static const unsigned long palette[] = {
    0x18212c, 0xf2777a, 0x91ce81, 0xf9cf76, 0x78a9ff, 0xc499de, 0x78d6d6, 0xe2e8ef,
    0x566879, 0xff9a9d, 0xb4e89e, 0xffe6a1, 0x9eceff, 0xe3b8fa, 0x9bf2ef, 0xffffff
};

static void put(void *arg, const teken_pos_t *p, teken_char_t ch, const teken_attr_t *attr)
{
    struct terminal *t = arg;
    if (p->tp_row < t->rows && p->tp_col < t->cols)
        t->cells[p->tp_row * t->cols + p->tp_col] = (struct cell){ch, *attr};
}

static void fill(void *arg, const teken_rect_t *r, teken_char_t ch, const teken_attr_t *attr)
{
    for (teken_pos_t p = r->tr_begin; p.tp_row < r->tr_end.tp_row; p.tp_row++)
        for (p.tp_col = r->tr_begin.tp_col; p.tp_col < r->tr_end.tp_col; p.tp_col++)
            put(arg, &p, ch, attr);
}

static void copy(void *arg, const teken_rect_t *r, const teken_pos_t *p)
{
    struct terminal *t = arg;
    int rows = r->tr_end.tp_row - r->tr_begin.tp_row;
    int cols = r->tr_end.tp_col - r->tr_begin.tp_col;
    if (p->tp_row + rows > t->rows || p->tp_col + cols > t->cols ||
        r->tr_end.tp_row > t->rows || r->tr_end.tp_col > t->cols)
        return;
    /* Save only lines displaced by a full-screen upward scroll. */
    if (!p->tp_row && !p->tp_col && cols == t->cols &&
        r->tr_end.tp_row == t->rows && r->tr_begin.tp_row) {
        for (int i = 0; i < r->tr_begin.tp_row; i++) {
            struct cell *line = t->history + t->head * T_NUMCOL;
            memset(line, 0, T_NUMCOL * sizeof(*line));
            memcpy(line, t->cells + i * t->cols, cols * sizeof(*line));
            t->head = (t->head + 1) % HISTORY_ROWS;
            if (t->saved < HISTORY_ROWS) t->saved++;
            if (t->offset && t->offset < t->saved) t->offset++;
        }
    }
    for (int i = 0; i < rows; i++) {
        int row = p->tp_row > r->tr_begin.tp_row ? rows - 1 - i : i;
        struct cell *from = t->cells + (r->tr_begin.tp_row + row) * t->cols + r->tr_begin.tp_col;
        struct cell *to = t->cells + (p->tp_row + row) * t->cols + p->tp_col;
        memmove(to, from, cols * sizeof(*to));
    }
}

static void cursor(void *arg, const teken_pos_t *pos)
{
    ((struct terminal *)arg)->dirty = 1;
}

static void bell(void *arg)
{
    XBell(((struct terminal *)arg)->display, 0);
}

static void parameter(void *arg, int cmd, unsigned int value)
{
    if (cmd == TP_SHOWCURSOR)
        ((struct terminal *)arg)->hidden = !value;
}

static void respond(void *arg, const void *buf, size_t length)
{
    struct terminal *t = arg;
    if (t->master >= 0)
        write(t->master, buf, length);
}

static const teken_funcs_t callbacks = {
    .tf_putchar = put, .tf_fill = fill, .tf_copy = copy, .tf_cursor = cursor,
    .tf_bell = bell, .tf_param = parameter, .tf_respond = respond
};

static struct winsize size(const struct terminal *t)
{
    return (struct winsize){.ws_row = t->rows, .ws_col = t->cols,
        .ws_xpixel = t->cols * t->cw, .ws_ypixel = t->rows * t->ch};
}

static void resize(struct terminal *t, int width, int height)
{
    t->width = width;
    t->height = height;
    t->dirty = 1;
    int cols = width / t->cw;
    int rows = (height - t->bar) / t->ch;
    if (cols > T_NUMCOL) cols = T_NUMCOL;
    if (cols < 1 || rows < 1 || rows > 512)
        return;
    if (cols == t->cols && rows == t->rows)
        return;
    struct cell *cells = calloc(rows * cols, sizeof(*cells));
    if (!cells)
        err(1, "screen");
    for (int y = 0; y < rows && y < t->rows; y++)
        memcpy(cells + y * cols, t->cells + y * t->cols,
               (cols < t->cols ? cols : t->cols) * sizeof(*cells));
    free(t->cells);
    t->cells = cells;
    t->cols = cols;
    t->rows = rows;
    teken_pos_t grid = {.tp_row = rows, .tp_col = cols};
    if (t->master < 0) {
        teken_init(&t->parser, &callbacks, t);
        teken_set_winsize(&t->parser, &grid);
    } else {
        teken_set_winsize_noreset(&t->parser, &grid);
        struct winsize ws = size(t);
        ioctl(t->master, TIOCSWINSZ, &ws);
    }
}

static void draw(struct terminal *t)
{
    Display *d = t->display;
    Window w = t->window;
    GC gc = t->gc;
    int bar = t->bar;
    XSetForeground(d, gc, t->focused ? 0x315e86 : 0x374757);
    XFillRectangle(d, w, gc, 0, 0, t->width, bar);
    XSetForeground(d, gc, palette[15]);
    const char title[] = "OpenProninx   /   Terminal";
    int baseline = (bar - t->ch) / 2 + t->font->ascent;
    XDrawString(d, w, gc, t->cw, baseline, title, sizeof(title) - 1);
    XDrawString(d, w, gc, t->width - 2 * bar + t->cw, baseline, "+", 1);
    XDrawString(d, w, gc, t->width - bar + t->cw, baseline, "x", 1);
    XSetForeground(d, gc, palette[0]);
    XFillRectangle(d, w, gc, 0, bar, t->width, t->height);
    const teken_pos_t *cursor = teken_get_cursor(&t->parser);
    for (int y = 0; y < t->rows; y++) {
        int col = 0;
        while (col < t->cols) {
            XChar2b text[T_NUMCOL];
            int index = y - t->offset;
            struct cell *row = index < 0 ?
                t->history + ((t->head + index + HISTORY_ROWS) % HISTORY_ROWS) * T_NUMCOL :
                t->cells + index * t->cols;
            teken_attr_t attr = row[col].attr;
            int first = col;
            while (col < t->cols && !memcmp(&attr, &row[col].attr, sizeof(attr))) {
                teken_char_t c = row[col].ch;
                if (!c || (attr.ta_format & TF_CJK_RIGHT))
                    c = ' ';
                if (c > 0xffff)
                    c = '?';
                text[col - first] = (XChar2b){c >> 8, c};
                col++;
            }
            int fg = attr.ta_fgcolor & 15, bg = attr.ta_bgcolor & 15;
            if (attr.ta_format & TF_BOLD)
                fg |= TC_LIGHT;
            if (attr.ta_format & TF_REVERSE) {
                int tmp = fg;
                fg = bg;
                bg = tmp;
            }
            XSetForeground(d, gc, palette[fg]);
            XSetBackground(d, gc, palette[bg]);
            int x = first * t->cw, y0 = bar + y * t->ch;
            XDrawImageString16(d, w, gc, x, y0 + t->font->ascent, text, col - first);
            if (attr.ta_format & TF_UNDERLINE)
                XDrawLine(d, w, gc, x, y0 + t->ch - 1, col * t->cw - 1, y0 + t->ch - 1);
        }
    }
    if (!t->hidden && !t->offset) {
        XSetForeground(d, gc, palette[15]);
        XDrawRectangle(d, w, gc, cursor->tp_col * t->cw, bar + cursor->tp_row * t->ch,
                       t->cw - 1, t->ch - 1);
    }
    XFlush(d);
    t->dirty = 0;
}

static void new_window(struct terminal *t)
{
    if (fork() == 0) {
        close(t->master);
        close(ConnectionNumber(t->display));
        execl("/usr/bin/fnuterm", "fnuterm", (char *)NULL);
        _exit(127);
    }
}

static void key(struct terminal *t, XKeyEvent *event)
{
    KeySym sym;
    char buf[64];
    int n = XLookupString(event, buf, sizeof(buf), &sym, NULL);
    if ((event->state & Mod1Mask) && sym == XK_Return) {
        new_window(t);
        return;
    }
    const struct { KeySym sym; unsigned int code; } keys[] = {
        {XK_Up, TKEY_UP}, {XK_Down, TKEY_DOWN}, {XK_Left, TKEY_LEFT},
        {XK_Right, TKEY_RIGHT}, {XK_Home, TKEY_HOME}, {XK_End, TKEY_END},
        {XK_Insert, TKEY_INSERT}, {XK_Delete, TKEY_DELETE},
        {XK_Page_Up, TKEY_PAGE_UP}, {XK_Page_Down, TKEY_PAGE_DOWN}
    };
    const char *seq = NULL;
    if (sym >= XK_F1 && sym <= XK_F12)
        seq = teken_get_sequence(&t->parser, TKEY_F1 + sym - XK_F1);
    for (unsigned i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
        if (sym == keys[i].sym)
            seq = teken_get_sequence(&t->parser, keys[i].code);
    if (seq)
        respond(t, seq, strlen(seq));
    else if (n > 0) {
        if (event->state & Mod1Mask)
            respond(t, "\033", 1);
        if (sym == XK_BackSpace)
            buf[0] = 127;
        respond(t, buf, n);
    }
}

static int handle(struct terminal *t, XEvent *event)
{
    Display *d = t->display;
    Window w = t->window;
    switch (event->type) {
    case MapNotify:
        XSetInputFocus(d, w, RevertToPointerRoot, CurrentTime);
        break;
    case Expose:
        t->dirty = 1;
        break;
    case FocusIn:
    case FocusOut:
        t->focused = event->type == FocusIn;
        t->dirty = 1;
        break;
    case ConfigureNotify:
        resize(t, event->xconfigure.width, event->xconfigure.height);
        break;
    case KeyPress:
        t->offset = 0;
        t->dirty = 1;
        key(t, &event->xkey);
        break;
    case ButtonPress:
        if (event->xbutton.button == Button4 || event->xbutton.button == Button5) {
            t->offset += event->xbutton.button == Button4 ? 3 : -3;
            if (t->offset < 0) t->offset = 0;
            if (t->offset > t->saved) t->offset = t->saved;
            t->dirty = 1;
        }
        if (event->xbutton.button != Button1)
            break;
        XRaiseWindow(d, w);
        XSetInputFocus(d, w, RevertToPointerRoot, CurrentTime);
        if (event->xbutton.y < t->bar) {
            if (event->xbutton.x >= t->width - t->bar)
                return 0;
            if (event->xbutton.x >= t->width - 2 * t->bar)
                new_window(t);
            else {
                t->moving = 1;
                t->drag_x = event->xbutton.x;
                t->drag_y = event->xbutton.y;
            }
        }
        break;
    case MotionNotify:
        if (t->moving)
            XMoveWindow(d, w, event->xmotion.x_root - t->drag_x, event->xmotion.y_root - t->drag_y);
        break;
    case ButtonRelease:
        t->moving = 0;
        break;
    case DestroyNotify:
        return 0;
    }
    return 1;
}

int main(void)
{
    struct terminal t = {.master = -1};
    Display *d = t.display = XOpenDisplay(NULL);
    if (!d)
        errx(1, "cannot open display");
    t.font = XLoadQueryFont(d, "9x15");
    if (!t.font)
        errx(1, "cannot load 9x15");
    t.cw = t.font->max_bounds.width;
    t.ch = t.font->ascent + t.font->descent;
    t.bar = t.ch + t.cw;
    int screen = DefaultScreen(d);
    int width = DisplayWidth(d, screen), height = DisplayHeight(d, screen);
    t.history = calloc(HISTORY_ROWS * T_NUMCOL, sizeof(*t.history));
    if (!t.history) err(1, "scrollback");
    resize(&t, width * 3 / 4 / t.cw * t.cw, (height * 3 / 4 - t.bar) / t.ch * t.ch + t.bar);
    if (!t.cells)
        errx(1, "unsupported screen size");
    int offset = (getpid() % 5) * t.bar;
    t.window = XCreateSimpleWindow(d, DefaultRootWindow(d), width / 16 + offset,
        height / 16 + offset, t.width, t.height, 1, 0x60819b, palette[0]);
    XStoreName(d, t.window, "OpenProninx Terminal");
    t.gc = XCreateGC(d, t.window, 0, NULL);
    XSetFont(d, t.gc, t.font->fid);
    XSelectInput(d, t.window, ExposureMask | KeyPressMask | StructureNotifyMask |
                 FocusChangeMask | ButtonPressMask | ButtonReleaseMask | Button1MotionMask);
    struct winsize ws = size(&t);
    pid_t shell = forkpty(&t.master, NULL, NULL, &ws);
    if (shell < 0)
        err(1, "forkpty");
    if (!shell) {
        close(ConnectionNumber(d));
        setenv("TERM", "xterm", 1);
        execl("/usr/bin/sh", "sh", (char *)NULL);
        _exit(127);
    }
    XMapWindow(d, t.window);
    struct pollfd fds[] = {{ConnectionNumber(d), POLLIN, 0}, {t.master, POLLIN, 0}};
    for (;;) {
        while (XPending(d)) {
            XEvent event;
            XNextEvent(d, &event);
            if (!handle(&t, &event))
                goto done;
        }
        if (t.dirty)
            draw(&t);
        XFlush(d);
        pid_t child;
        while ((child = waitpid(-1, NULL, WNOHANG)) > 0)
            if (child == shell)
                goto done;
        if (poll(fds, 2, 100) < 0) {
            if (errno == EINTR)
                continue;
            err(1, "poll");
        }
        if (fds[1].revents & POLLIN) {
            char buf[4096];
            ssize_t n = read(t.master, buf, sizeof(buf));
            if (n <= 0)
                break;
            teken_input(&t.parser, buf, n);
            t.dirty = 1;
        } else if (fds[1].revents & (POLLERR | POLLHUP | POLLNVAL))
            break;
    }
done:
    close(t.master);
    XCloseDisplay(d);
    free(t.history);
    free(t.cells);
    return 0;
}
