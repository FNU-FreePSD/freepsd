#include "boot/bootdisk.h"
#include "inc/bootart.h"
#include "inc/product.h"

void putstr(const char *s);

#define DEFAULT_DELAY 3
#define TICKS_PER_SECOND 10
#define PANEL_WIDTH 41
#define PANEL_HEIGHT 18
#define GAP 3

// fnufetch uses ANSI 33 (normal yellow), the firmware's brown attribute.
enum { CAPYBARA = 6, GREY = 7, WHITE = 15, SELECTED = 0x70 };
enum { MULTI, SINGLE, PROMPT, REBOOT, CONSOLE, ROOT, OPTIONS, ITEMS };
enum { BACK, X2APIC, X86BIOS, OPTION_ITEMS };

struct menu {
  struct bootenv *env;
  const struct boot_console *ui;
  uint left, top;
  int disk_root, options, selected, stopped;
  const char *notice;
};

static uint len(const char *s) {
  uint n = 0;
  while (s[n])
    n++;
  return n;
}

static int equal(const char *a, const char *b) {
  while (*a && *a == *b)
    a++, b++;
  return *a == *b;
}

static int delay_of(struct bootenv *env) {
  const char *s = env_get(env, "autoboot_delay");
  int value = 0;

  if (s == 0)
    return DEFAULT_DELAY;
  if (*s == 'N' || *s == 'n')
    return -1;
  int negative = *s == '-';
  if (negative)
    s++;
  if (!*s)
    return DEFAULT_DELAY;
  while (*s >= '0' && *s <= '9') {
    int digit = *s++ - '0';
    if (value > (__INT_MAX__ / TICKS_PER_SECOND - digit) / 10)
      return DEFAULT_DELAY;
    value = value * 10 + digit;
  }
  return *s ? DEFAULT_DELAY : negative ? -value : value;
}

static void draw(const struct menu *m, uint x, uint y, uint color, const char *s) {
  const struct boot_console *ui = m->ui;
  uint n = len(s);

  if (x >= ui->cols || y >= ui->rows)
    return;
  if (n > ui->cols - x)
    n = ui->cols - x;
  if (n)
    ui->draw(x, y, color, s, n);
}

static void line(const struct menu *m, uint row, uint color, const char *text) {
  char buf[PANEL_WIDTH - 1];
  uint i = 0;

  while (text[i] && i + 1 < sizeof(buf)) {
    buf[i] = text[i];
    i++;
  }
  while (i + 1 < sizeof(buf))
    buf[i++] = ' ';
  buf[i] = 0;
  draw(m, m->left + 1, m->top + row, color, buf);
}

static void frame(struct menu *m) {
  const char **art = logo_small;
  uint width = 0, height = 0;
  char border[PANEL_WIDTH + 1];

  for (uint i = 0; logo_wide[i]; i++)
    if (len(logo_wide[i]) > width)
      width = len(logo_wide[i]);
  if (m->ui->cols >= PANEL_WIDTH + GAP + width + 2)
    art = logo_wide;
  width = 0;
  while (art[height]) {
    uint n = len(art[height++]);
    if (n > width)
      width = n;
  }
  uint span = PANEL_WIDTH + GAP + width;
  int show_art = m->ui->cols >= span + 2;
  m->left = (m->ui->cols - (show_art ? span : PANEL_WIDTH)) / 2;
  m->top = (m->ui->rows - PANEL_HEIGHT) / 2;
  m->ui->clear();
  if (m->top >= 4 && m->ui->cols >= 50) {
    draw(m, m->left, m->top - 4, WHITE, " ___  _  _  _  _");
    draw(m, m->left, m->top - 3, WHITE, "|__  |\\ | |  | |");
    draw(m, m->left, m->top - 2, WHITE, "|    | \\| |__| |  " FNU_PRODUCT_NAME "  " FNU_PRODUCT_VERSION);
  } else
    draw(m, m->left, m->top - 2, WHITE, FNU_PRODUCT_NAME "  " FNU_PRODUCT_VERSION);
  for (uint i = 0; i < PANEL_WIDTH; i++)
    border[i] = '=';
  border[0] = border[PANEL_WIDTH - 1] = '+';
  border[PANEL_WIDTH] = 0;
  draw(m, m->left, m->top, GREY, border);
  draw(m, m->left, m->top + PANEL_HEIGHT - 1, GREY, border);
  for (uint i = 1; i < PANEL_HEIGHT - 1; i++) {
    draw(m, m->left, m->top + i, GREY, "|");
    draw(m, m->left + PANEL_WIDTH - 1, m->top + i, GREY, "|");
  }
  if (show_art)
    for (uint i = 0; i < height; i++)
      draw(m, m->left + PANEL_WIDTH + GAP, m->top + (PANEL_HEIGHT - height) / 2 + i,
           CAPYBARA, art[i]);
}

static int serial(struct bootenv *env) {
  const char *name = env_get(env, "console");
  return name && equal(name, "comconsole");
}

static void entries(struct menu *m) {
  const char *main[] = {
      " 1. Boot multi-user",
      " 2. Boot single-user",
      " 3. Loader prompt",
      " 4. Reboot",
      serial(m->env) ? " 5. Console       Serial" : " 5. Console       Video",
      !m->disk_root || env_true(m->env, "boot_ramdisk")
          ? " 6. Root          RAM disk" : " 6. Root          Disk",
      " 7. Boot options",
  };
  const char *options[] = {
      " 1. Return to main menu",
      env_true(m->env, "hw.x2apic_enable") ? " 2. Request x2APIC      Yes"
                                         : " 2. Request x2APIC      No",
      equal(env_get(m->env, "hw.x86bios") ?: "", "0") ? " 3. BIOS emulation      Off"
                                                      : " 3. BIOS emulation      On",
  };
  const char **items = m->options ? options : main;
  int count = m->options ? OPTION_ITEMS : ITEMS;

  if (m->ui->cols < PANEL_WIDTH || m->ui->rows < PANEL_HEIGHT + 4) {
    putstr(m->options ? "\nBoot options\n" : "\n" FNU_PRODUCT_NAME "  " FNU_PRODUCT_VERSION "\n");
    for (int i = 0; i < count; i++) {
      putstr(i == m->selected ? ">" : " ");
      putstr(items[i]);
      putstr("\n");
    }
    return;
  }
  draw(m, m->left + 3, m->top, WHITE, m->options ? " Boot options " : " OpenProninx loader ");
  for (int i = 0; i < ITEMS; i++)
    line(m, 2 + i, i == m->selected ? SELECTED : WHITE, i < count ? items[i] : "");
  line(m, 10, WHITE, m->options ? " Settings apply to this boot only" : " Direct keys");
  line(m, 11, GREY, m->options ? " Esc    Return to main menu" : " S      Single-user boot");
  line(m, 12, GREY, m->options ? "" : " Esc    Loader prompt");
  line(m, 14, GREY, " Up / Down    Select");
  line(m, 15, GREY, " Enter        Confirm");
}

static void status(struct menu *m, int seconds) {
  char msg[72] = "Autoboot in ";
  const char *text = m->notice;
  uint n = len(msg);

  if (!text && m->stopped)
    text = "Autoboot paused. Select an entry and press Enter.";
  if (!text) {
    char digits[12];
    uint i = 0;
    do {
      digits[i++] = (char)('0' + seconds % 10);
    } while ((seconds /= 10) != 0);
    while (i)
      msg[n++] = digits[--i];
    const char *suffix = " s   Enter boots, any other key pauses";
    while (*suffix)
      msg[n++] = *suffix++;
    msg[n] = 0;
    text = msg;
  }
  if (m->ui->cols < PANEL_WIDTH || m->ui->rows < PANEL_HEIGHT + 4) {
    putstr(text);
    putstr("\n");
    return;
  }
  draw(m, m->left, m->top + PANEL_HEIGHT + 1, GREY,
       "                                                                ");
  draw(m, m->left, m->top + PANEL_HEIGHT + 1, WHITE, text);
}

static int set(struct menu *m, const char *key, const char *value) {
  if (env_set(m->env, key, value) == 0)
    return 0;
  m->notice = "Boot environment full";
  return -1;
}

static int prompt(struct menu *m) {
  char command[128];
  uint n = 0;

  m->ui->clear();
  putstr(FNU_PRODUCT_NAME " loader\nboot  single  menu  reboot  show  set name=value\nloader> ");
  for (;;) {
    int k = m->ui->key();
    if (k == 27)
      return -1;
    if (k == '\r' || k == '\n') {
      command[n] = 0;
      putstr("\n");
      if (equal(command, "boot"))
        return env_true(m->env, "boot_single") ? SINGLE : MULTI;
      if (equal(command, "single"))
        return SINGLE;
      if (equal(command, "menu"))
        return -1;
      if (equal(command, "reboot"))
        m->ui->reboot();
      else if (equal(command, "show")) {
        for (const char *p = m->env->buf; *p; p += len(p) + 1) {
          putstr(p);
          putstr("\n");
        }
      } else if (n > 4 && command[0] == 's' && command[1] == 'e' &&
                 command[2] == 't' && command[3] == ' ') {
        char *name = command + 4, *p = name;
        while (*p && *p != '=' && *p != ' ')
          p++;
        if (p == name || *p != '=')
          putstr("Usage: set name=value\n");
        else {
          *p = 0;
          if (set(m, name, p + 1) < 0)
            putstr("Boot environment full\n");
        }
      } else if (n)
        putstr("boot  single  menu  reboot  show  set name=value\n");
      n = 0;
      putstr("loader> ");
    } else if ((k == 8 || k == 127) && n) {
      n--;
      putstr("\b \b");
    } else if (k >= 32 && k < 127 && n + 1 < sizeof(command)) {
      char echo[] = {(char)k, 0};
      command[n++] = (char)k;
      putstr(echo);
    } else if (k < 0)
      m->ui->nap();
  }
}

static int choose(struct menu *m, int item) {
  if (m->options) {
    if (item == BACK)
      m->options = 0;
    else if (item == X2APIC)
      set(m, "hw.x2apic_enable", env_true(m->env, "hw.x2apic_enable") ? "0" : "1");
    else if (item == X86BIOS) {
      const char *v = env_get(m->env, "hw.x86bios");
      set(m, "hw.x86bios", v && equal(v, "0") ? "1" : "0");
    }
    return 0;
  }
  if (item == PROMPT) {
    item = prompt(m);
    if (item < 0)
      return 0;
  }
  if (item == SINGLE || item == MULTI) {
    if (set(m, "boot_single", item == SINGLE ? "YES" : "NO") < 0)
      return 0;
    m->ui->clear();
    putstr(item == SINGLE ? "Single user.\n" : "Booting OpenProninx.\n");
    return 1;
  }
  if (item == REBOOT) {
    m->ui->reboot();
    m->notice = "Firmware could not reboot";
  } else if (item == CONSOLE)
    set(m, "console", serial(m->env) ? "vidconsole" : "comconsole");
  else if (item == ROOT) {
    if (m->disk_root)
      set(m, "boot_ramdisk", env_true(m->env, "boot_ramdisk") ? "NO" : "YES");
    else
      m->notice = "No disk root configured";
  } else if (item == OPTIONS)
    m->options = 1;
  return 0;
}

void autoboot(struct bootenv *env, const struct boot_console *ui, int disk_root) {
  int delay = delay_of(env);
  if (delay < 0)
    return;
  struct menu m = {.env = env, .ui = ui, .disk_root = disk_root,
                   .selected = env_true(env, "boot_single") ? SINGLE : MULTI};
  int compact = ui->cols < PANEL_WIDTH || ui->rows < PANEL_HEIGHT + 4;
  int ticks = delay * TICKS_PER_SECOND;
  if (!compact)
    frame(&m);
  entries(&m);
  for (;;) {
    if (!m.stopped && ticks % TICKS_PER_SECOND == 0)
      status(&m, ticks / TICKS_PER_SECOND);
    int k = ui->key();
    if (k < 0) {
      if (!m.stopped && ticks == 0)
        break;
      ui->nap();
      if (!m.stopped)
        ticks--;
      continue;
    }
    m.stopped = 1;
    m.notice = 0;
    int count = m.options ? OPTION_ITEMS : ITEMS;
    int item = -1;
    if (k == BOOT_UP || k == BOOT_DOWN)
      m.selected = (m.selected + (k == BOOT_UP ? count - 1 : 1)) % count;
    else if (k == '\r' || k == '\n')
      item = m.selected;
    else if (k == 27)
      item = m.options ? BACK : PROMPT;
    else if (!m.options && (k == 's' || k == 'S'))
      item = SINGLE;
    else if (k >= '1' && k < '1' + count)
      item = k - '1';
    if (item >= 0) {
      m.selected = item;
      if (choose(&m, item))
        return;
      if (m.options && m.selected >= OPTION_ITEMS)
        m.selected = BACK;
      if (!compact)
        frame(&m);
    }
    entries(&m);
    status(&m, 0);
  }
  ui->clear();
}
