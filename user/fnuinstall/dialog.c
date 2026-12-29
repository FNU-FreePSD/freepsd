#include "installer.h"
#include "inc/product.h"
#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

#define DESKTOP "\033[0;96;44m"
#define PANEL "\033[0;30;47m"
#define HEADING "\033[0;34;47m"
#define INK "\033[0;97;44m"
#define BUTTON "\033[0;93;44m"
#define SHADOW "\033[0;40m"

static struct termios saved;
static int rows, cols, x, y, width, height;

static void at(int row, int col) {
  printf("\033[%d;%dH", row, col);
}

static void repeat(const char *s, int n) {
  while (n-- > 0)
    fputs(s, stdout);
}

int screen_open(void) {
  struct winsize size = {0};
  struct termios raw;
  if (tcgetattr(0, &saved) < 0)
    return -1;
  raw = saved;
  cfmakeraw(&raw);
  raw.c_cc[VMIN] = 1;
  raw.c_cc[VTIME] = 0;
  if (tcsetattr(0, TCSAFLUSH, &raw) < 0)
    return -1;
  ioctl(0, TIOCGWINSZ, &size);
  cols = size.ws_col ? size.ws_col : 80;
  rows = size.ws_row ? size.ws_row : 25;
  if (cols < 60 || rows < 15) {
    tcsetattr(0, TCSANOW, &saved);
    return -1;
  }
  printf("\033[?25l" DESKTOP "\033[2J\033[H " FNU_PRODUCT_NAME "   Installer   " FNU_PRODUCT_VERSION);
  at(2, 2);
  repeat("─", cols - 2);
  at(rows, 2);
  printf("Up/Down  Select    Tab  Buttons    Enter  OK    Esc  Back");
  fflush(stdout);
  return 0;
}

void screen_close(void) {
  printf("\033[0m\033[?25h\033[2J\033[H");
  fflush(stdout);
  tcsetattr(0, TCSANOW, &saved);
}

static void box(const char *title, int h) {
  width = cols - 6 < 68 ? cols - 6 : 68;
  height = h;
  x = (cols - width) / 2 + 1;
  y = (rows - height) / 2 + 1;
  printf(DESKTOP "\033[?25l");
  for (int i = 3; i < rows; i++) {
    at(i, 1);
    printf("\033[2K");
  }
  for (int i = 0; i < height; i++) {
    at(y + i + 1, x + 2);
    printf(SHADOW "%*s", width, "");
    at(y + i, x);
    printf(PANEL "│%*s│", width - 2, "");
  }
  at(y, x);
  printf(PANEL "┌");
  repeat("─", width - 2);
  printf("┐");
  at(y, x + (width - (int)strlen(title) - 2) / 2);
  printf(HEADING " %s ", title);
  at(y + height - 3, x);
  printf(PANEL "├");
  repeat("─", width - 2);
  printf("┤");
  at(y + height - 1, x);
  printf("└");
  repeat("─", width - 2);
  printf("┘");
}

static void text(int row, const char *s) {
  at(y + row, x + 2);
  printf(PANEL "%.*s", width - 4, s);
}

static void buttons(int cancel) {
  at(y + height - 2, x + width / 2 - 11);
  printf("%s[  OK  ]" PANEL "    %s[ Cancel ]" PANEL, cancel ? PANEL : BUTTON,
         cancel ? BUTTON : PANEL);
}

enum { UP = 256, DOWN, LEFT, RIGHT };
static int key(void) {
  unsigned char ch;
  fflush(stdout);
  if (read(0, &ch, 1) != 1)
    return 3;
  if (ch != 27)
    return ch;
  struct termios t;
  if (tcgetattr(0, &t) < 0)
    return 27;
  t.c_cc[VMIN] = 0;
  t.c_cc[VTIME] = 1;
  tcsetattr(0, TCSANOW, &t);
  int result = 27;
  if (read(0, &ch, 1) == 1 && (ch == '[' || ch == 'O') &&
      read(0, &ch, 1) == 1 && ch >= 'A' && ch <= 'D')
    result = UP + ch - 'A';
  t.c_cc[VMIN] = 1;
  t.c_cc[VTIME] = 0;
  tcsetattr(0, TCSANOW, &t);
  return result;
}

int select_item(const char *title, const char *question, const char **items, int count) {
  int visible = count < rows - 10 ? count : rows - 10;
  int selected = 0, first = 0, cancel = 0;
  if (visible <= 0)
    return -1;
  box(title, visible + 8);
  text(2, question);
  for (;;) {
    if (selected < first)
      first = selected;
    if (selected >= first + visible)
      first = selected - visible + 1;
    for (int i = 0; i < visible; i++) {
      at(y + 4 + i, x + 3);
      printf("%s%-*.*s", first + i == selected ? INK : PANEL, width - 6, width - 6,
             items[first + i]);
    }
    buttons(cancel);
    int k = key();
    if (k == 27 || k == 3)
      return -1;
    if (k == '\r' || k == '\n')
      return cancel ? -1 : selected;
    if (k == UP || k == DOWN) {
      selected = (selected + (k == UP ? count - 1 : 1)) % count;
      cancel = 0;
    } else if (k == '\t' || k == LEFT || k == RIGHT)
      cancel = !cancel;
  }
}

int field(const char *title, const char *label, char *value, size_t size, int hidden) {
  size_t n = strlen(value);
  int cancel = 0;
  box(title, 10);
  text(2, label);
  for (;;) {
    int w = width - 6;
    size_t start = n >= (size_t)w ? n - w + 1 : 0;
    at(y + 4, x + 3);
    printf(INK "%*s", w, "");
    at(y + 4, x + 3);
    if (hidden)
      repeat("*", n - start);
    else
      fputs(value + start, stdout);
    buttons(cancel);
    at(y + 4, x + 3 + n - start);
    printf(cancel ? "\033[?25l" : "\033[?25h");
    int k = key();
    if (k == 27 || k == 3)
      return -1;
    if (k == '\r' || k == '\n')
      return cancel ? -1 : 0;
    if (k == '\t' || k == LEFT || k == RIGHT)
      cancel = !cancel;
    else if ((k == 8 || k == 127) && n)
      value[--n] = 0;
    else if (k >= 32 && k < 127 && n + 1 < size) {
      value[n++] = (char)k;
      value[n] = 0;
      cancel = 0;
    }
  }
}

int ipv4_form(char values[4][16]) {
  const char *names[] = {"IP address", "Subnet mask", "Default router", "DNS server"};
  int active = 0, cancel = 0;
  box("Network configuration", 13);
  text(2, "Static IPv4 configuration");
  for (;;) {
    for (int i = 0; i < 4; i++) {
      at(y + 4 + i, x + 5);
      printf(PANEL "%-20s%s%-16s", names[i], i == active ? INK : "\033[0;97;46m",
             values[i]);
    }
    buttons(cancel);
    at(y + 4 + active, x + 25 + strlen(values[active]));
    printf(cancel ? "\033[?25l" : "\033[?25h");
    int k = key();
    size_t n = strlen(values[active]);
    if (k == 27 || k == 3)
      return -1;
    if (k == UP || k == DOWN) {
      active = (active + (k == UP ? 3 : 1)) % 4;
      cancel = 0;
    } else if (k == '\t' || k == LEFT || k == RIGHT)
      cancel = !cancel;
    else if (k == '\r' || k == '\n') {
      struct in_addr addr;
      if (cancel)
        return -1;
      if (inet_pton(AF_INET, values[active], &addr) != 1) {
        text(8, "Enter a valid IPv4 address.");
        continue;
      }
      text(8, "                           ");
      if (++active == 4) {
        for (active = 0; active < 4; active++)
          if (inet_pton(AF_INET, values[active], &addr) != 1)
            break;
        if (active == 4)
          return 0;
      }
    } else if ((k == 8 || k == 127) && n)
      values[active][n - 1] = 0;
    else if ((k == '.' || (k >= '0' && k <= '9')) && n < 15) {
      values[active][n] = (char)k;
      values[active][n + 1] = 0;
      cancel = 0;
    }
  }
}

void message(const char *title, const char *textline) {
  box(title, 9);
  text(2, textline);
  at(y + height - 2, x + width / 2 - 4);
  printf(BUTTON "[  OK  ]");
  while (1) {
    int k = key();
    if (k == '\r' || k == '\n' || k == 27 || k == 3)
      return;
  }
}

void progress(const char *label, int percent) {
  static int last = -1;
  if (percent == 0 || percent == 100)
    box("Installation", 10);
  else if (percent == last)
    return;
  last = percent;
  text(2, label);
  at(y + 4, x + 3);
  int filled = (width - 6) * percent / 100;
  printf(INK "%*s" PANEL "%*s", filled, "", width - 6 - filled, "");
  at(y + 5, x + width / 2 - 2);
  printf(PANEL "%3d%%", percent);
  fflush(stdout);
}
