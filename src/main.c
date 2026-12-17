#include "api.h"
#include "input.h"
#include "net.h"
#include "ui.h"
#include "util.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <lvgl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <time.h>

#ifdef HOST_SIM
#include <dirent.h>
#endif

/* ================= config ================= */

typedef struct {
    char host[256];
    char user[64];
    char token[1024];
    int insecure;
} config_t;

static config_t g_cfg;
static char g_cfg_path[512] = "";

static void cfg_default_path(void) {
    const char *p = getenv("VIGIL_CONFIG");
    if (p && *p) { str_copy(g_cfg_path, sizeof g_cfg_path, p); return; }
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg && *xdg) snprintf(g_cfg_path, sizeof g_cfg_path, "%s/vigil/config", xdg);
    else snprintf(g_cfg_path, sizeof g_cfg_path, "%s/.config/vigil/config", getenv("HOME") ? getenv("HOME") : "/tmp");
}

static void cfg_load(void) {
    FILE *f = fopen(g_cfg_path, "r");
    if (!f) {
        /* fall back to system-wide defaults for first run */
        const char *alts[] = { "/etc/vigil/config", "/usr/share/APPLaunch/share/vigil/config", NULL };
        for (int i = 0; alts[i] && !f; i++) f = fopen(alts[i], "r");
    }
    if (!f) return;
    char line[1400];
    while (fgets(line, sizeof line, f)) {
        size_t l = strlen(line);
        while (l && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = 0;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *v = eq + 1;
        if (!strcmp(line, "host")) str_copy(g_cfg.host, sizeof g_cfg.host, v);
        else if (!strcmp(line, "user")) str_copy(g_cfg.user, sizeof g_cfg.user, v);
        else if (!strcmp(line, "token")) str_copy(g_cfg.token, sizeof g_cfg.token, v);
        else if (!strcmp(line, "insecure")) g_cfg.insecure = atoi(v);
    }
    fclose(f);
}

static void cfg_save(void) {
    if (api_is_demo()) return;
    size_t l = strlen(g_cfg_path);
    (void)l;
    char *slash = strrchr(g_cfg_path, '/');
    if (slash) {
        char dir[512];
        size_t dl = (size_t)(slash - g_cfg_path);
        if (dl < sizeof dir) {
            memcpy(dir, g_cfg_path, dl);
            dir[dl] = 0;
            /* mkdir -p */
            for (char *p = dir + 1; *p; p++) {
                if (*p == '/') { *p = 0; mkdir(dir, 0700); *p = '/'; }
            }
            mkdir(dir, 0700);
        }
    }
    int fd = open(g_cfg_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return;
    FILE *f = fdopen(fd, "w");
    if (!f) { close(fd); return; }
    pthread_mutex_lock(&g_st.mu);
    fprintf(f, "host=%s\n", net_host_url());
    fprintf(f, "user=%s\n", g_st.user);
    fprintf(f, "token=%s\n", g_st.token);
    fprintf(f, "insecure=%d\n", g_cfg.insecure);
    pthread_mutex_unlock(&g_st.mu);
    fclose(f);
    chmod(g_cfg_path, 0600);
}

static void on_login_ok(void) { cfg_save(); }

/* ================= display ================= */

#ifdef HOST_SIM
static uint16_t g_fb[320 * 170];
static uint16_t g_cur[320 * 170];

static void mem_flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map) {
    int w = area->x2 - area->x1 + 1;
    uint16_t *src = (uint16_t *)px_map;
    for (int y = area->y1; y <= area->y2; y++) {
        for (int x = area->x1; x <= area->x2; x++) {
            if (x >= 0 && x < 320 && y >= 0 && y < 170) g_cur[y * 320 + x] = *src++;
        }
    }
    (void)w;
    lv_display_flush_ready(disp);
}

static void dump_ppm(const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", path); return; }
    fprintf(f, "P6\n320 170\n255\n");
    for (int i = 0; i < 320 * 170; i++) {
        uint16_t c = g_cur[i];
        unsigned char rgb[3];
        rgb[0] = (unsigned char)(((c >> 11) & 0x1F) * 255 / 31);
        rgb[1] = (unsigned char)(((c >> 5) & 0x3F) * 255 / 63);
        rgb[2] = (unsigned char)((c & 0x1F) * 255 / 31);
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}
#endif

#ifndef HOST_SIM
static int fb_is_target(const char *path) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    struct fb_var_screeninfo vi;
    int ok = ioctl(fd, FBIOGET_VSCREENINFO, &vi) == 0 && vi.xres == 320 && vi.yres == 170;
    close(fd);
    return ok ? 2 : 0;
}

static const char *find_fb(void) {
    static char pick[64] = "";
    const char *env = getenv("VIGIL_FB");
    if (env && *env) return env;
    FILE *f = fopen("/proc/fb", "r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof line, f)) {
            int idx;
            if (sscanf(line, "%d", &idx) != 1) continue;
            if (strstr(line, "st7789") || strstr(line, "mipi") || strstr(line, "panel") || strstr(line, "dbid") || strstr(line, "fb_st7789")) {
                snprintf(pick, sizeof pick, "/dev/fb%d", idx);
                fclose(f);
                return pick;
            }
        }
        fclose(f);
    }
    for (int i = 0; i < 8; i++) {
        char p[32];
        snprintf(p, sizeof p, "/dev/fb%d", i);
        if (fb_is_target(p) == 2) { str_copy(pick, sizeof pick, p); return pick; }
    }
    return "/dev/fb0";
}
#endif

static uint32_t tick_cb(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

static long long sim_ms = 0;

static void run_script_step(const char *tok, vkey_t *k) {
    k->type = VK_NONE;
    k->ch = 0;
    if (!strcmp(tok, "up")) k->type = VK_UP;
    else if (!strcmp(tok, "down")) k->type = VK_DOWN;
    else if (!strcmp(tok, "left")) k->type = VK_LEFT;
    else if (!strcmp(tok, "right")) k->type = VK_RIGHT;
    else if (!strcmp(tok, "enter")) k->type = VK_ENTER;
    else if (!strcmp(tok, "esc")) k->type = VK_ESC;
    else if (!strcmp(tok, "esclong")) k->type = VK_ESC_LONG;
    else if (!strcmp(tok, "backspace")) k->type = VK_BACKSPACE;
    else if (!strcmp(tok, "tab")) k->type = VK_TAB;
    else if (strlen(tok) == 1) { k->type = VK_CHAR; k->ch = tok[0]; }
}

static void usage(void) {
    fprintf(stderr,
        "usage: vigil [--demo] [--host URL] [--user U] [--pass P] [--token T] [--insecure]\n"
        "             [--fb DEV] [--input DEV] [--config PATH]\n"
#ifdef HOST_SIM
        "             [--script k1,k2,...] [--seconds N] [--shot out.ppm] [--view N]\n"
#endif
    );
}

int main(int argc, char **argv) {
    const char *arg_demo = NULL, *arg_host = NULL, *arg_user = NULL, *arg_pass = NULL, *arg_token = NULL;
    const char *arg_fb = NULL, *arg_input = NULL, *arg_config = NULL;
    int arg_insecure = -1;
#ifdef HOST_SIM
    const char *arg_script = NULL, *arg_shot = NULL;
    int arg_seconds = 4, arg_view = -1;
#endif

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--demo")) arg_demo = "demo";
        else if (!strcmp(argv[i], "--host") && i + 1 < argc) arg_host = argv[++i];
        else if (!strcmp(argv[i], "--user") && i + 1 < argc) arg_user = argv[++i];
        else if (!strcmp(argv[i], "--pass") && i + 1 < argc) arg_pass = argv[++i];
        else if (!strcmp(argv[i], "--token") && i + 1 < argc) arg_token = argv[++i];
        else if (!strcmp(argv[i], "--insecure")) arg_insecure = 1;
        else if (!strcmp(argv[i], "--fb") && i + 1 < argc) arg_fb = argv[++i];
        else if (!strcmp(argv[i], "--input") && i + 1 < argc) arg_input = argv[++i];
        else if (!strcmp(argv[i], "--config") && i + 1 < argc) arg_config = argv[++i];
#ifdef HOST_SIM
        else if (!strcmp(argv[i], "--script") && i + 1 < argc) arg_script = argv[++i];
        else if (!strcmp(argv[i], "--shot") && i + 1 < argc) arg_shot = argv[++i];
        else if (!strcmp(argv[i], "--seconds") && i + 1 < argc) arg_seconds = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--view") && i + 1 < argc) arg_view = atoi(argv[++i]);
#endif
        else if (!strcmp(argv[i], "--config") && i + 1 < argc) arg_config = argv[++i];
        else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { usage(); return 0; }
    }

    if (arg_config) str_copy(g_cfg_path, sizeof g_cfg_path, arg_config);
    else cfg_default_path();
    cfg_load();
    if (arg_host) str_copy(g_cfg.host, sizeof g_cfg.host, arg_host);
    if (arg_demo) str_copy(g_cfg.host, sizeof g_cfg.host, "demo");
    if (arg_user) str_copy(g_cfg.user, sizeof g_cfg.user, arg_user);
    if (arg_token) str_copy(g_cfg.token, sizeof g_cfg.token, arg_token);
    if (arg_insecure == 1) g_cfg.insecure = 1;
    const char *eh = getenv("VIGIL_HOST");
    if (eh && *eh) str_copy(g_cfg.host, sizeof g_cfg.host, eh);
    const char *et = getenv("VIGIL_TOKEN");
    if (et && *et) str_copy(g_cfg.token, sizeof g_cfg.token, et);
    const char *eu = getenv("VIGIL_USER");
    if (eu && *eu) str_copy(g_cfg.user, sizeof g_cfg.user, eu);
    if (!g_cfg.host[0]) str_copy(g_cfg.host, sizeof g_cfg.host, "http://127.0.0.1:8787");

#ifdef HOST_SIM
    (void)arg_fb; (void)arg_input;
    net_set_host(g_cfg.host);
    net_set_insecure(g_cfg.insecure);
    if (arg_demo || !strcmp(g_cfg.host, "demo")) { g_cfg.token[0] = 0; g_cfg.user[0] = 0; }
#else
    net_set_host(g_cfg.host);
    net_set_insecure(g_cfg.insecure);
#endif

    lv_init();
    lv_tick_set_cb(tick_cb);

#ifdef HOST_SIM
    lv_display_t *disp = lv_display_create(320, 170);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    static uint8_t draw_buf[320 * 170 * 2];
    lv_display_set_buffers(disp, draw_buf, NULL, sizeof draw_buf, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, mem_flush);
    lv_display_set_default(disp);
    (void)g_fb;
#else
    {
        const char *fbp = arg_fb ? arg_fb : find_fb();
        if (!fbp) fbp = "/dev/fb0";
        lv_display_t *disp = lv_linux_fbdev_create();
        if (!disp) { fprintf(stderr, "vigil: cannot create fbdev display\n"); return 1; }
        if (lv_linux_fbdev_set_file(disp, fbp) != LV_RESULT_OK) {
            fprintf(stderr, "vigil: cannot open framebuffer %s\n", fbp);
            return 1;
        }
        fprintf(stderr, "vigil: framebuffer %s\n", fbp);
    }
#endif

    {
        int demo = !strcmp(g_cfg.host, "demo");
        if (arg_pass && !demo) {
            /* password from CLI: login over the network before UI starts is unnecessary;
               it is applied through the login UI; keep value unused here */
        }
        api_init(demo ? NULL : (g_cfg.token[0] ? g_cfg.token : NULL), demo ? NULL : g_cfg.user);
    }
    (void)arg_pass;

    (void)sim_ms;

    input_init((arg_input && *arg_input) ? arg_input : NULL);
    ui_init();
    ui_on_login_ok(on_login_ok);

#ifdef HOST_SIM
    /* advance simulated time, run demo ticks, then apply script, then dump */
    {
        lv_tick_set_cb(NULL); /* avoid jumping wall-clock; keep tick at 0 for deterministic frames */
    }
    for (int i = 0; i < arg_seconds; i++) {
        /* simulate demo tick 1/sec */
        for (int k = 0; k < 5; k++) { lv_tick_inc(200); lv_timer_handler(); ui_pump(); usleep(1000); }
    }
    if (arg_view >= 0) ui_show_view(arg_view);
    if (arg_script && *arg_script) {
        char buf[512];
        str_copy(buf, sizeof buf, arg_script);
        char *save = NULL;
        for (char *tok = strtok_r(buf, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
            vkey_t k;
            run_script_step(tok, &k);
            if (k.type != VK_NONE) ui_key(&k);
            ui_force_rebuild();
            lv_tick_inc(50); lv_timer_handler(); ui_pump();
        }
    }
    if (!api_is_demo()) usleep(400000);   /* let queued live jobs reach the server */
    ui_force_rebuild();
    for (int k = 0; k < 5; k++) { lv_tick_inc(100); lv_timer_handler(); ui_pump(); }
    lv_refr_now(disp);
    if (arg_shot) dump_ppm(arg_shot);
    return 0;
#else
    for (;;) {
        uint32_t t = lv_timer_handler();
        ui_pump();
        if (ui_wants_exit()) break;
        usleep(t > 10 ? 8000 : 3000);
    }
    input_shutdown();
    api_shutdown();
    cfg_save();
    lv_deinit();
    return 0;
#endif
}