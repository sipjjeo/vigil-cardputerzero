#define _GNU_SOURCE
/*
 * VIGIL input: Cardputer Zero built-in TCA8418 keyboard (evdev) decoder.
 *
 * The Cardputer Zero does NOT ship a standard PC keymap:
 *  - "SYM" layer keys arrive with custom evdev codes (26, 27, 39 ... 93) that are
 *    resolved through /usr/share/keymaps/tca8418_keypad_m5stack_keymap.map (XKB
 *    keysym names). A built-in copy of the launcher default table is used as
 *    fallback so symbols work even if the file is missing.
 *  - "FN" layer combos arrive as normal navigation key codes (arrows, Home ...).
 *  - The built-in keypad has no dedicated arrow cluster; per the CardputerZero
 *    launcher convention F / X / Z / C act as Up / Down / Left / Right outside
 *    text entry (in the login text fields they stay letters).
 *  - The "Aa" key is Shift (held); CapsLock toggles letters if the driver emits
 *    KEY_CAPSLOCK. SYM itself is a layer key handled by the kernel and normally
 *    produces no character of its own.
 */
#include "input.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/input.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#ifndef KEY_FN
#define KEY_FN 0x1d0
#endif

#define ESC_LONG_MS 700
#define REPEAT_DELAY_MS 450
#define REPEAT_RATE_MS 110

static int g_fd = -1;
static int g_shift = 0;
static int g_caps = 0;
static int g_fn = 0;
static int g_builtin = 1;
static int g_text_mode = 0;
static int g_esc_down = 0;
static long long g_esc_at = 0;

/* auto-repeat state (raw evdev gives no repeat for matrix keypads) */
static int g_held_code = -1;
static int g_held_repeatable = 0;
static vkey_t g_held_key;
static long long g_held_at = 0;
static long long g_next_rep = 0;

static long long monotonic_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* ====================== TCA8418 custom symbol keymap ====================== */

typedef struct {
    int code;
    char ch; /* 0 means mapped but not a printable char we can send */
} kmap_t;

/* Default table from the CardputerZero launcher (cp0_keyboard_keymap.c) */
static const kmap_t k_default_map[] = {
    {26, '!'}, {27, '@'}, {39, '#'}, {40, '$'}, {41, '%'}, {43, '^'},
    {51, '&'}, {52, '*'}, {53, '('}, {94, ')'}, {55, '~'}, {69, '`'},
    {70, '_'}, {71, '-'}, {72, '+'}, {73, '='}, {74, '['}, {75, ']'},
    {76, '{'}, {77, '}'}, {79, ';'}, {80, ':'}, {81, '\''}, {82, '"'},
    {83, '<'}, {85, '>'}, {86, '\\'}, {89, '|'}, {90, ','}, {91, '.'},
    {92, '/'}, {93, '?'},
};

#define KMAP_MAX 96
static kmap_t g_map[KMAP_MAX];
static int g_nmap = 0;

/* XKB keysym name -> printable ASCII character */
static const struct { const char *name; char ch; } k_names[] = {
    {"exclam", '!'}, {"quotedbl", '"'}, {"numbersign", '#'}, {"dollar", '$'},
    {"percent", '%'}, {"ampersand", '&'}, {"apostrophe", '\''}, {"quoteright", '\''},
    {"parenleft", '('}, {"parenright", ')'}, {"asterisk", '*'}, {"plus", '+'},
    {"comma", ','}, {"minus", '-'}, {"period", '.'}, {"slash", '/'},
    {"colon", ':'}, {"semicolon", ';'}, {"less", '<'}, {"equal", '='},
    {"greater", '>'}, {"question", '?'}, {"at", '@'}, {"bracketleft", '['},
    {"backslash", '\\'}, {"bracketright", ']'}, {"asciicircum", '^'},
    {"underscore", '_'}, {"grave", '`'}, {"quoteleft", '`'}, {"braceleft", '{'},
    {"bar", '|'}, {"braceright", '}'}, {"asciitilde", '~'}, {"space", ' '},
    {"nobreakspace", ' '}, {"zero", '0'}, {"one", '1'}, {"two", '2'},
    {"three", '3'}, {"four", '4'}, {"five", '5'}, {"six", '6'},
    {"seven", '7'}, {"eight", '8'}, {"nine", '9'},
    {NULL, 0},
};

static char sym_name_char(const char *name) {
    if (!name || !*name) return 0;
    for (int i = 0; k_names[i].name; i++) {
        if (!strcmp(name, k_names[i].name)) return k_names[i].ch;
    }
    if (name[1] == 0 && (unsigned char)name[0] >= 33 && (unsigned char)name[0] < 127) return name[0];
    return 0;
}

static void keymap_add(int code, char ch) {
    for (int i = 0; i < g_nmap; i++) {
        if (g_map[i].code == code) { g_map[i].ch = ch; return; }
    }
    if (g_nmap < KMAP_MAX) { g_map[g_nmap].code = code; g_map[g_nmap].ch = ch; g_nmap++; }
}

static void keymap_load(void) {
    if (g_nmap) return;
    const char *path = getenv("VIGIL_KEYMAP");
    if (!path || !*path) path = "/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map";
    FILE *f = fopen(path, "r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof line, f)) {
            char *hash = strchr(line, '#');
            if (hash) *hash = 0;
            unsigned code = 0;
            char name[64] = "";
            if (sscanf(line, " keycode %u = %63s", &code, name) == 2) {
                keymap_add((int)code, sym_name_char(name));
            }
        }
        fclose(f);
    }
    /* Always keep the known defaults for anything the runtime map lacks
     * (the map file is tiny and sometimes missing on custom images). */
    for (size_t i = 0; i < sizeof k_default_map / sizeof k_default_map[0]; i++) {
        int present = 0;
        for (int k = 0; k < g_nmap; k++) if (g_map[k].code == k_default_map[i].code) { present = 1; break; }
        if (!present) keymap_add(k_default_map[i].code, k_default_map[i].ch);
    }
}

/* returns 1 if the code is a custom keymap key; *out gets its char (0 = none) */
static int keymap_lookup(int code, char *out) {
    keymap_load();
    for (int i = 0; i < g_nmap; i++) {
        if (g_map[i].code == code) { *out = g_map[i].ch; return 1; }
    }
    return 0;
}

/* ====================== device discovery ====================== */

static const char *find_kbd(void) {
    static const char *paths[] = {
        "/dev/input/by-path/platform-3f804000.i2c-event",
        NULL
    };
    for (int i = 0; paths[i]; i++) {
        if (access(paths[i], R_OK) == 0) return paths[i];
    }
    DIR *d = opendir("/dev/input");
    if (!d) return NULL;
    struct dirent *e;
    static char cand[128];
    static char pick[128];
    pick[0] = 0;
    while ((e = readdir(d)) != NULL) {
        if (strncmp(e->d_name, "event", 5) != 0) continue;
        snprintf(cand, sizeof cand, "/dev/input/%.60s", e->d_name);
        if (access(cand, R_OK) != 0) continue;
        int fd = open(cand, O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        unsigned long bits = 0;
        if (ioctl(fd, EVIOCGBIT(0, sizeof bits), &bits) >= 0 && (bits & (1UL << EV_KEY))) {
            snprintf(pick, sizeof pick, "%s", cand);
            close(fd);
            break;
        }
        close(fd);
        if (!pick[0]) snprintf(pick, sizeof pick, "%s", cand);
    }
    closedir(d);
    return pick[0] ? pick : NULL;
}

int input_init(const char *forced_path) {
    const char *path = forced_path;
    if (!path || !*path) path = getenv("VIGIL_INPUT");
    if (!path || !*path) path = find_kbd();
    if (!path || !*path) return -1;
    g_fd = open(path, O_RDONLY | O_NONBLOCK);
    if (g_fd < 0) return -1;

    char name[256] = "";
    if (ioctl(g_fd, EVIOCGNAME(sizeof name), name) < 0) name[0] = 0;
    g_builtin = 0;
    if (strcasestr(name, "tca8418") || strstr(path, "3f804000")) g_builtin = 1;
    if (!g_builtin) {
        /* --input /dev/input/eventN: compare against the built-in keypad node */
        char rp_path[PATH_MAX], rp_builtin[PATH_MAX];
        if (realpath(path, rp_path) &&
            realpath("/dev/input/by-path/platform-3f804000.i2c-event", rp_builtin) &&
            !strcmp(rp_path, rp_builtin)) g_builtin = 1;
    }
    const char *force = getenv("VIGIL_BUILTIN");
    if (force && *force) g_builtin = atoi(force) != 0;
    if (g_builtin) keymap_load();
    fprintf(stderr, "vigil: keyboard %s (name=\"%s\", builtin=%d, keymap=%d)\n", path, name, g_builtin, g_nmap);
    return 0;
}

void input_shutdown(void) {
    if (g_fd >= 0) close(g_fd);
    g_fd = -1;
}

static char letter_for(int code) {
    /* evdev letter codes are not contiguous (KEY_A=30, KEY_B=48 ...) */
    switch (code) {
        case KEY_A: return 'a'; case KEY_B: return 'b'; case KEY_C: return 'c';
        case KEY_D: return 'd'; case KEY_E: return 'e'; case KEY_F: return 'f';
        case KEY_G: return 'g'; case KEY_H: return 'h'; case KEY_I: return 'i';
        case KEY_J: return 'j'; case KEY_K: return 'k'; case KEY_L: return 'l';
        case KEY_M: return 'm'; case KEY_N: return 'n'; case KEY_O: return 'o';
        case KEY_P: return 'p'; case KEY_Q: return 'q'; case KEY_R: return 'r';
        case KEY_S: return 's'; case KEY_T: return 't'; case KEY_U: return 'u';
        case KEY_V: return 'v'; case KEY_W: return 'w'; case KEY_X: return 'x';
        case KEY_Y: return 'y'; case KEY_Z: return 'z';
        default: return 0;
    }
}

static char ascii_for(int code, int shift, int caps) {
    char l = letter_for(code);
    if (l) {
        int upper = (shift ? 1 : 0) ^ (caps ? 1 : 0);
        return (char)(upper ? (l - 'a' + 'A') : l);
    }
    if (code >= KEY_1 && code <= KEY_9) {
        static const char *un = "!@#$%^&*(";
        return shift ? un[code - KEY_1] : (char)('1' + (code - KEY_1));
    }
    if (code == KEY_0) return shift ? ')' : '0';
    switch (code) {
        case KEY_SPACE: return ' ';
        case KEY_SEMICOLON: return shift ? ':' : ';';
        case KEY_APOSTROPHE: return shift ? '"' : '\'';
        case KEY_COMMA: return shift ? '<' : ',';
        case KEY_DOT: return shift ? '>' : '.';
        case KEY_SLASH: return shift ? '?' : '/';
        case KEY_MINUS: return shift ? '_' : '-';
        case KEY_EQUAL: return shift ? '+' : '=';
        case KEY_LEFTBRACE: return shift ? '{' : '[';
        case KEY_RIGHTBRACE: return shift ? '}' : ']';
        case KEY_BACKSLASH: return shift ? '|' : '\\';
        case KEY_GRAVE: return shift ? '~' : '`';
        default: return 0;
    }
}

/* Queue of decoded keys */
#define KQ 96
static vkey_t kq[KQ];
static int kq_h = 0, kq_t = 0;

static void push(vkey_t k) {
    if ((kq_t + 1) % KQ == kq_h) return;
    kq[kq_t] = k;
    kq_t = (kq_t + 1) % KQ;
}

void input_inject(vkey_t k) { push(k); }

void input_set_text_mode(int text_mode) { g_text_mode = text_mode ? 1 : 0; }

static int is_repeatable(vkey_t k) {
    return k.type == VK_UP || k.type == VK_DOWN || k.type == VK_LEFT || k.type == VK_RIGHT ||
           k.type == VK_BACKSPACE;
}

static void handle_key(int code, int value, long long ts) {
    int down = value != 0;
    int repeat_ev = (value == 2);

    if (code == KEY_LEFTSHIFT || code == KEY_RIGHTSHIFT) { if (!repeat_ev) g_shift = down; return; }
    if (code == KEY_CAPSLOCK) { if (value == 1) g_caps = !g_caps; return; }
    if (code == KEY_LEFTCTRL || code == KEY_RIGHTCTRL || code == KEY_LEFTALT || code == KEY_RIGHTALT ||
        code == KEY_LEFTMETA || code == KEY_RIGHTMETA) return;
    if (code == KEY_FN) { if (!repeat_ev) g_fn = down; return; }
    if (code == KEY_ESC) {
        if (value == 1) { g_esc_down = 1; g_esc_at = ts ? ts : monotonic_ms(); }
        else if (value == 0 && g_esc_down) {
            g_esc_down = 0;
            long long now = ts ? ts : monotonic_ms();
            vkey_t k = { (now - g_esc_at >= ESC_LONG_MS) ? VK_ESC_LONG : VK_ESC, 0 };
            push(k);
        }
        return;
    }
    if (!down) {
        if (g_held_code == code) { g_held_code = -1; g_held_repeatable = 0; }
        return;
    }

    vkey_t k = { VK_NONE, 0 };
    switch (code) {
        case KEY_UP: k.type = VK_UP; break;
        case KEY_DOWN: k.type = VK_DOWN; break;
        case KEY_LEFT: k.type = VK_LEFT; break;
        case KEY_RIGHT: k.type = VK_RIGHT; break;
        case KEY_PAGEUP: k.type = VK_UP; break;
        case KEY_PAGEDOWN: k.type = VK_DOWN; break;
        case KEY_NEXT: k.type = VK_RIGHT; break;
        case KEY_PREVIOUS: k.type = VK_LEFT; break;
        case KEY_ENTER:
        case KEY_KPENTER: k.type = VK_ENTER; break;
        case KEY_BACKSPACE:
        case KEY_DELETE: k.type = VK_BACKSPACE; break;
        case KEY_TAB: k.type = VK_TAB; break;
        case KEY_HOME:
        case KEY_END: k.type = VK_HOME; break;
        default: break;
    }

    if (k.type == VK_NONE) {
        char mapped = 0;
        if (g_builtin && keymap_lookup(code, &mapped)) {
            /* TCA8418 SYM-layer custom code: use the keysym character as-is */
            if (mapped >= 32 && mapped < 127) { k.type = VK_CHAR; k.ch = mapped; }
        } else if (g_builtin && !g_text_mode &&
                   (code == KEY_F || code == KEY_X || code == KEY_Z || code == KEY_C)) {
            /* CardputerZero convention: F/X/Z/C act as arrows outside text entry */
            if (code == KEY_F) k.type = VK_UP;
            else if (code == KEY_X) k.type = VK_DOWN;
            else if (code == KEY_Z) k.type = VK_LEFT;
            else k.type = VK_RIGHT;
        } else {
            char c = ascii_for(code, g_shift, g_caps);
            if (c) { k.type = VK_CHAR; k.ch = c; }
        }
    }

    if (k.type != VK_NONE) push(k);

    if (value == 1) {
        g_held_code = code;
        g_held_key = k;
        g_held_repeatable = is_repeatable(k);
        g_held_at = monotonic_ms();
        g_next_rep = g_held_at + REPEAT_DELAY_MS;
    } else if (g_held_code == code && g_held_repeatable) {
        g_next_rep = monotonic_ms() + REPEAT_RATE_MS;
    }
}

int input_poll(vkey_t *out) {
    if (g_fd >= 0) {
        struct input_event ev[32];
        for (;;) {
            ssize_t n = read(g_fd, ev, sizeof ev);
            if (n < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) break;
                break;
            }
            if (n == 0) break;
            int cnt = (int)(n / (ssize_t)sizeof(ev[0]));
            for (int i = 0; i < cnt; i++) {
                if (ev[i].type == EV_KEY) {
                    long long ts = (long long)ev[i].time.tv_sec * 1000 + ev[i].time.tv_usec / 1000;
                    handle_key(ev[i].code, ev[i].value, ts);
                }
            }
            if (n < (ssize_t)sizeof ev) break;
        }
    }
    if (g_held_code >= 0 && g_held_repeatable) {
        long long now = monotonic_ms();
        if (now >= g_next_rep) {
            push(g_held_key);
            g_next_rep = now + REPEAT_RATE_MS;
        }
    }
    if (kq_h != kq_t) {
        *out = kq[kq_h];
        kq_h = (kq_h + 1) % KQ;
        return 1;
    }
    return 0;
}