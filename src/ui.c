#include "ui.h"
#include "api.h"
#include "net.h"

#include <lvgl.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* ================= palette ================= */
#define C_BG       0x0E0D14
#define C_RAIL     0x120F19
#define C_TOP      0x15131E
#define C_CARD     0x181522
#define C_LIFT     0x221D33
#define C_CMD      0x0E0D14
#define C_LINE     0x2A2140
#define C_PURPLE   0x6B34DB
#define C_PURPLE_L 0x8F6BFF
#define C_GREEN    0x3DDC97
#define C_AMBER    0xFFB020
#define C_RED      0xFF5D6C
#define C_ORANGE   0xFF8A4C
#define C_BLUE     0x4CC9F0
#define C_TEXT     0xECE8F5
#define C_MUTED    0xB9B3D1
#define C_DIM      0x8079A0
#define C_OFF      0x4A4560

#define F10  (&lv_font_montserrat_10)
#define F12  (&lv_font_montserrat_12)
#define F14  (&lv_font_montserrat_14)
#define F16  (&lv_font_montserrat_16)
LV_FONT_DECLARE(font_cjk14)
LV_FONT_DECLARE(font_cjk16)
#define CJK14 (&font_cjk14)
#define CJK16 (&font_cjk16)

#define SCR_W 320
#define SCR_H 170

/* ================= view model ================= */
enum {
    V_HOME = 0, V_TASKS, V_APPR, V_FINDINGS, V_RADAR, V_SETTINGS, V_DETAIL, V_LOGIN
};

static int g_view = V_HOME;
static int g_detail_tab = 0;
static int g_sel_tasks = 0, g_scroll_tasks = 0;
static int g_sel_appr = 0;
static int g_sel_find = 0, g_scroll_find = 0;
static int g_sel_ctrl = 0;
static int g_sel_set = 0, g_scroll_set = 0;
static int g_feed_scroll = 0;
static int g_always_id = -1;
static unsigned long long g_always_at = 0;
static char g_toast[160] = "";
static unsigned long long g_toast_until = 0;
static int g_force = 0;
static int g_exit_req = 0;
static char g_login_host[160] = "";
static char g_login_user[48] = "";
static char g_login_pass[64] = "";
static int g_login_field = 0;
static char g_login_err[160] = "";
static void (*g_login_ok_cb)(void) = NULL;
static unsigned long long s_last_build = 0;
static unsigned long long s_last_demo = 0;
static unsigned long long s_next_health = 0, s_next_pending = 0, s_next_activity = 0, s_next_tasks = 0;
static unsigned long long s_next_find = 0, s_next_cov = 0, s_next_stats = 0, s_next_posture = 0;
static int s_prev_login_res = 0;

static lv_obj_t *g_root;
static lv_obj_t *g_top;
static lv_obj_t *g_rail;
static lv_obj_t *g_content;
static lv_obj_t *g_hint_box, *g_hint;
static lv_obj_t *g_login_root;
static lv_obj_t *g_top_host, *g_top_status, *g_top_dot;
static lv_obj_t *g_rail_item[6], *g_rail_icon[6];
static lv_obj_t *g_rail_badge;
static uint16_t g_radar_buf[116 * 116] __attribute__((aligned(4)));

/* ================= small helpers ================= */

static void toast(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_toast, sizeof g_toast, fmt, ap);
    va_end(ap);
    g_toast_until = now_ms() + 2600;
    g_force = 1;
}

static void set_hidden(lv_obj_t *o, int hidden) {
    if (!o) return;
    if (hidden) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static lv_obj_t *mk_box(lv_obj_t *par, int x, int y, int w, int h, uint32_t bg, int r) {
    lv_obj_t *o = lv_obj_create(par);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    if (bg != (uint32_t)-1) {
        lv_obj_set_style_bg_color(o, lv_color_hex(bg), 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    }
    lv_obj_set_style_radius(o, r, 0);
    return o;
}

static lv_obj_t *mk_box2(lv_obj_t *par, int x, int y, int w, int h, uint32_t bg, int r, uint32_t border, int bw) {
    lv_obj_t *o = mk_box(par, x, y, w, h, bg, r);
    if (bw > 0) {
        lv_obj_set_style_border_width(o, bw, 0);
        lv_obj_set_style_border_color(o, lv_color_hex(border), 0);
        lv_obj_set_style_border_opa(o, LV_OPA_COVER, 0);
    }
    return o;
}

static lv_obj_t *mk_label(lv_obj_t *par, const lv_font_t *f, uint32_t col, const char *txt, int x, int y) {
    lv_obj_t *l = lv_label_create(par);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_label_set_text(l, txt ? txt : "");
    lv_obj_set_pos(l, x, y);
    return l;
}

static lv_obj_t *mk_label_dots(lv_obj_t *par, const lv_font_t *f, uint32_t col, const char *txt, int x, int y, int w) {
    lv_obj_t *l = mk_label(par, f, col, txt, x, y);
    lv_obj_set_size(l, w, f->line_height);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    return l;
}

static lv_obj_t *mk_label_wrap(lv_obj_t *par, const lv_font_t *f, uint32_t col, const char *txt, int x, int y, int w, int max_h) {
    lv_obj_t *l = mk_label(par, f, col, txt, x, y);
    lv_obj_set_width(l, w);
    if (max_h > 0) lv_obj_set_height(l, max_h);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    return l;
}

static lv_obj_t *mk_label_align(lv_obj_t *par, const lv_font_t *f, uint32_t col, const char *txt, lv_align_t align, int dx, int dy) {
    lv_obj_t *l = mk_label(par, f, col, txt, 0, 0);
    lv_obj_align(l, align, dx, dy);
    return l;
}

static lv_obj_t *mk_pill(lv_obj_t *par, int x, int y, int w, int h, uint32_t bg, const lv_font_t *f, uint32_t fg, const char *txt, int radius) {
    lv_obj_t *b = mk_box(par, x, y, w, h, bg, radius);
    mk_label_align(b, f, fg, txt, LV_ALIGN_CENTER, 0, 0);
    return b;
}

static lv_obj_t *mk_pill_r(lv_obj_t *par, int x, int y, int w, int h, uint32_t bg, const lv_font_t *f, uint32_t fg, const char *txt, int radius) {
    lv_obj_t *b = mk_box(par, x, y, w, h, bg, radius);
    lv_obj_t *l = mk_label(b, f, fg, txt, 0, 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, -1);
    return b;
}

static const char *status_zh(const char *st) {
    if (!st) return "未知";
    if (!strcmp(st, "running")) return "运行中";
    if (!strcmp(st, "paused")) return "已暂停";
    if (!strcmp(st, "done")) return "已完成";
    if (!strcmp(st, "failed")) return "失败";
    if (!strcmp(st, "timeout")) return "超时";
    if (!strcmp(st, "queued")) return "排队中";
    if (!strcmp(st, "created")) return "已创建";
    return st;
}

static uint32_t status_color(const char *st) {
    if (!st) return C_DIM;
    if (!strcmp(st, "running")) return C_GREEN;
    if (!strcmp(st, "paused")) return C_AMBER;
    if (!strcmp(st, "done")) return C_BLUE;
    if (!strcmp(st, "failed") || !strcmp(st, "timeout")) return C_RED;
    if (!strcmp(st, "queued")) return C_PURPLE_L;
    return C_DIM;
}

static const char *status_short(const char *st) {
    if (!st) return "?";
    if (!strcmp(st, "running")) return "RUN";
    if (!strcmp(st, "paused")) return "PAUSE";
    if (!strcmp(st, "done")) return "DONE";
    if (!strcmp(st, "failed")) return "FAIL";
    if (!strcmp(st, "timeout")) return "TIMEOUT";
    if (!strcmp(st, "queued")) return "QUEUE";
    if (!strcmp(st, "created")) return "NEW";
    return "?";
}

static int find_active_task(void) {
    if (g_st.active_id[0]) {
        for (int i = 0; i < g_st.ntasks; i++) if (!strcmp(g_st.tasks[i].id, g_st.active_id)) return i;
    }
    for (int i = 0; i < g_st.ntasks; i++) if (!strcmp(g_st.tasks[i].status, "running")) return i;
    return g_st.ntasks > 0 ? 0 : -1;
}

static const char *sev_short(const char *s) {
    if (!strcmp(s, "critical")) return "CRIT";
    if (!strcmp(s, "high")) return "HIGH";
    if (!strcmp(s, "medium")) return "MED";
    return "LOW";
}

static uint32_t sev_color(const char *s) {
    if (!strcmp(s, "critical")) return C_RED;
    if (!strcmp(s, "high")) return C_ORANGE;
    if (!strcmp(s, "medium")) return C_AMBER;
    return C_MUTED;
}

static uint32_t sev_bg(const char *s) {
    if (!strcmp(s, "critical")) return 0x3A1620;
    if (!strcmp(s, "high")) return 0x38210F;
    if (!strcmp(s, "medium")) return 0x33290F;
    return 0x232030;
}

static int count_running(void) {
    int n = 0;
    for (int i = 0; i < g_st.ntasks; i++) if (!strcmp(g_st.tasks[i].status, "running")) n++;
    return n;
}

/* ================= chrome (topbar / rail / hint) ================= */

static void build_chrome(lv_obj_t *scr) {
    g_top = mk_box(scr, 0, 0, SCR_W, 18, C_TOP, 0);
    lv_obj_set_style_border_side(g_top, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(g_top, 1, 0);
    lv_obj_set_style_border_color(g_top, lv_color_hex(0x1F1A2E), 0);
    mk_box(g_top, 2, 4, 3, 10, C_PURPLE_L, 1);
    mk_label(g_top, F14, C_TEXT, "VIGIL", 8, 0);
    g_top_host = mk_label_dots(g_top, F10, C_DIM, "", 56, 4, 176);
    g_top_dot = mk_box(g_top, 246, 6, 6, 6, C_OFF, 3);
    g_top_status = mk_label(g_top, F10, C_MUTED, "", 256, 4);

    g_rail = mk_box(scr, 0, 18, 26, 152, C_RAIL, 0);
    lv_obj_set_style_border_side(g_rail, LV_BORDER_SIDE_RIGHT, 0);
    lv_obj_set_style_border_width(g_rail, 1, 0);
    lv_obj_set_style_border_color(g_rail, lv_color_hex(0x1F1A2E), 0);
    static const char *icons[6] = {
        LV_SYMBOL_HOME, LV_SYMBOL_LIST, LV_SYMBOL_WARNING,
        LV_SYMBOL_EYE_OPEN, LV_SYMBOL_GPS, LV_SYMBOL_SETTINGS
    };
    for (int i = 0; i < 6; i++) {
        g_rail_item[i] = mk_box(g_rail, 0, 4 + i * 24, 25, 24, (uint32_t)-1, 0);
        lv_obj_t *l = mk_label(g_rail_item[i], F16, C_DIM, icons[i], 0, 0);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, 0);
        g_rail_icon[i] = l;
    }
    g_rail_badge = mk_box(g_rail_item[2], 17, 2, 6, 6, C_AMBER, 3);

    g_content = mk_box(scr, 26, 18, 294, 134, C_BG, 0);

    g_hint_box = mk_box(scr, 26, 152, 294, 18, 0x0F0D17, 0);
    lv_obj_set_style_border_side(g_hint_box, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(g_hint_box, 1, 0);
    lv_obj_set_style_border_color(g_hint_box, lv_color_hex(0x1F1A2E), 0);
    g_hint = mk_label_dots(g_hint_box, CJK14, C_DIM, "", 4, 0, 258);
}

static void update_chrome(void) {
    int logged, has_err;
    char err[96];
    pthread_mutex_lock(&g_st.mu);
    logged = g_st.logged_in;
    has_err = g_st.last_err != 0;
    str_copy(err, sizeof err, g_st.last_err_msg);
    pthread_mutex_unlock(&g_st.mu);

    lv_label_set_text(g_top_host, net_host_url());
    int demo = api_is_demo();
    if (demo) {
        lv_label_set_text(g_top_status, "DEMO");
        lv_obj_set_style_text_color(g_top_status, lv_color_hex(C_AMBER), 0);
        lv_obj_set_style_bg_color(g_top_dot, lv_color_hex(C_AMBER), 0);
    } else if (has_err) {
        lv_label_set_text(g_top_status, "OFFLINE");
        lv_obj_set_style_text_color(g_top_status, lv_color_hex(C_RED), 0);
        lv_obj_set_style_bg_color(g_top_dot, lv_color_hex(C_RED), 0);
    } else if (logged) {
        lv_label_set_text(g_top_status, "LIVE");
        lv_obj_set_style_text_color(g_top_status, lv_color_hex(C_GREEN), 0);
        lv_obj_set_style_bg_color(g_top_dot, lv_color_hex(C_GREEN), 0);
    } else {
        lv_label_set_text(g_top_status, "IDLE");
        lv_obj_set_style_text_color(g_top_status, lv_color_hex(C_DIM), 0);
        lv_obj_set_style_bg_color(g_top_dot, lv_color_hex(C_OFF), 0);
    }

    int active = g_view < 6 ? g_view : (g_view == V_DETAIL ? 1 : -1);
    for (int i = 0; i < 6; i++) {
        if (i == active) {
            lv_obj_set_style_bg_color(g_rail_item[i], lv_color_hex(C_LIFT), 0);
            lv_obj_set_style_bg_opa(g_rail_item[i], LV_OPA_COVER, 0);
            lv_obj_set_style_text_color(g_rail_icon[i], lv_color_hex(C_TEXT), 0);
            lv_obj_set_style_border_side(g_rail_item[i], LV_BORDER_SIDE_LEFT, 0);
            lv_obj_set_style_border_width(g_rail_item[i], 2, 0);
            lv_obj_set_style_border_color(g_rail_item[i], lv_color_hex(C_PURPLE_L), 0);
        } else {
            lv_obj_set_style_bg_opa(g_rail_item[i], LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(g_rail_item[i], 0, 0);
            lv_obj_set_style_text_color(g_rail_icon[i], lv_color_hex(C_DIM), 0);
        }
    }
    int np;
    pthread_mutex_lock(&g_st.mu); np = g_st.npending; pthread_mutex_unlock(&g_st.mu);
    set_hidden(g_rail_badge, np == 0);

    /* hint bar: toast > error > section hint */
    uint32_t hc = C_DIM;
    if (g_toast[0] && now_ms() < g_toast_until) {
        lv_label_set_text(g_hint, g_toast);
        hc = C_AMBER;
    } else if (has_err && err[0]) {
        lv_label_set_text(g_hint, err);
        hc = C_RED;
    } else {
        const char *h = "";
        switch (g_view) {
            case V_HOME: h = "F/X/Z/C 导航 · 1-6 切屏 · 长按 Esc 退出"; break;
            case V_TASKS: h = "F/X 选择 · Enter 进入 · Z/C 切屏 · R 刷新"; break;
            case V_APPR: h = "Enter 允许 · 退格 拒绝 · A×2 始终 · F/X 切换"; break;
            case V_FINDINGS: h = "F/X 选择 · R 复测 · Z/C 切屏 · Esc 返回"; break;
            case V_RADAR: h = "F/X/Z/C 导航 · R 刷新覆盖率 · Esc 返回"; break;
            case V_SETTINGS: h = "F/X 选择 · Enter 执行 · Z/C 切屏 · R 刷新"; break;
            case V_DETAIL:
                if (g_detail_tab == 0) h = "F/X 滚动 · P 暂停 · T 加速 · E +10m";
                else if (g_detail_tab == 1) h = "F/X 选择 · R 复测 · 1/2/3 标签";
                else h = "F/X 选择 · Enter 执行 · Esc 返回";
                break;
            default: break;
        }
        lv_label_set_text(g_hint, h);
    }
    lv_obj_set_style_text_color(g_hint, lv_color_hex(hc), 0);
}

/* ================= HOME ================= */

static void build_home(void) {
    pthread_mutex_lock(&g_st.mu);
    int ai = find_active_task();
    if (ai >= 0) {
        task_t *t = &g_st.tasks[ai];
        lv_obj_t *hero = mk_box2(g_content, 2, 0, 290, 44, C_CARD, 8, C_LINE, 1);
        mk_box(hero, 10, 8, 7, 7, status_color(t->status), 4);
        mk_label_dots(hero, CJK16, C_TEXT, t->name[0] ? t->name : t->id, 23, -1, 186);
        char sub[96];
        if (t->goals_total > 0) snprintf(sub, sizeof sub, "%s · 目标 %d/%d", status_zh(t->status), t->goals_met, t->goals_total);
        else snprintf(sub, sizeof sub, "%s · #%s", status_zh(t->status), t->id);
        mk_label(hero, CJK14, C_MUTED, sub, 23, 20);

        if (g_st.npending > 0) {
            char chip[32];
            snprintf(chip, sizeof chip, "审批 %d", g_st.npending);
            mk_pill_r(hero, 290 - 8 - 62, 4, 62, 18, 0x33250F, CJK14, C_AMBER, chip, 9);
        } else if (t->turbo) {
            mk_pill_r(hero, 290 - 8 - 52, 5, 52, 16, 0x2A1E52, F10, C_PURPLE_L, "TURBO", 8);
        }

        if (t->has_findings) {
            char b[8];
            uint32_t cols[4] = { C_RED, C_ORANGE, C_AMBER, 0x9A93B8 };
            int vals[4] = { t->f_crit, t->f_high, t->f_med, t->f_low };
            const char *ltr[4] = { "C", "H", "M", "L" };
            for (int i = 0; i < 4; i++) {
                snprintf(b, sizeof b, "%s%d", ltr[i], vals[i]);
                mk_label(hero, F12, vals[i] ? cols[i] : C_OFF, b, 290 - 8 - 4 * 24 + i * 24, 24);
            }
        }
    } else {
        lv_obj_t *hero = mk_box2(g_content, 2, 0, 290, 44, C_CARD, 8, C_LINE, 1);
        mk_label(hero, CJK16, C_TEXT, "暂无活跃任务", 12, 2);
        mk_label(hero, CJK14, C_DIM, "按 2 查看任务列表", 12, 22);
    }

    /* pulse strip */
    lv_obj_t *ple = mk_box(g_content, 2, 46, 290, 28, C_CARD, 6);
    int maxv = 1;
    int vals[60];
    for (int i = 0; i < 60; i++) {
        vals[i] = api_pulse_get(59 - i);
        if (vals[i] > maxv) maxv = vals[i];
    }
    for (int i = 0; i < 60; i++) {
        if (vals[i] <= 0) continue;
        int h = 3 + (vals[i] * 15) / (maxv > 5 ? maxv : 5);
        if (h > 19) h = 19;
        uint32_t col = vals[i] >= 4 ? C_AMBER : C_GREEN;
        if (i == 59) col = C_PURPLE_L;
        lv_obj_t *bar = mk_box(ple, 6 + (i * 279) / 100, 26 - h, 3, h, col, 1);
        (void)bar;
    }

    /* ticker */
    lv_obj_t *tk = mk_box(g_content, 2, 76, 290, 34, C_CARD, 6);
    if (g_st.nfeed == 0) {
        mk_label_align(tk, CJK14, C_DIM, "等待活动…", LV_ALIGN_LEFT_MID, 8, 0);
    } else {
        for (int k = 0; k < 2; k++) {
            int idx = g_st.nfeed - 1 - k;
            if (idx < 0) break;
            feed_t *f = &g_st.feed[idx];
            int y = k * 17;
            mk_label(tk, F10, C_DIM, f->time[0] ? f->time : "--:--", 6, y + 3);
            mk_label_dots(tk, CJK14, f->is_error ? C_RED : C_MUTED, f->summary, 52, y, 232);
        }
    }

    /* tiles */
    int run = count_running();
    int found = g_st.nfindings;
    int total_f = g_st.st_total > found ? g_st.st_total : found;
    char v1[24], v2[24], v3[24];
    snprintf(v1, sizeof v1, "%d/%d", run, g_st.ntasks);
    snprintf(v2, sizeof v2, "%d", total_f);
    if (g_st.cov_loaded && g_st.cov_enabled && g_st.cov_pct >= 0) snprintf(v3, sizeof v3, "%.0f%%", g_st.cov_pct);
    else snprintf(v3, sizeof v3, "--");
    const char *caps[3] = { "TASKS", "FINDS", "COVER" };
    const char *tvals[3] = { v1, v2, v3 };
    uint32_t vcol[3] = { C_TEXT, g_st.st_crit > 0 ? C_RED : C_TEXT, C_GREEN };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *tile = mk_box(g_content, 2 + i * 98, 112, 94, 20, C_LIFT, 5);
        mk_label(tile, F10, C_DIM, caps[i], 6, 4);
        mk_label_align(tile, F12, vcol[i], tvals[i], LV_ALIGN_TOP_RIGHT, -6, 2);
    }
    pthread_mutex_unlock(&g_st.mu);
}

/* ================= TASKS ================= */

static void build_tasks(void) {
    pthread_mutex_lock(&g_st.mu);
    int n = g_st.ntasks;
    if (g_sel_tasks >= n) g_sel_tasks = n > 0 ? n - 1 : 0;
    if (g_sel_tasks < 0) g_sel_tasks = 0;
    char hdr[64];
    snprintf(hdr, sizeof hdr, "任务 · %d", n);
    mk_label(g_content, CJK14, C_TEXT, hdr, 2, 0);
    char r[48];
    snprintf(r, sizeof r, "RUN %d", count_running());
    mk_label_align(g_content, F10, C_GREEN, r, LV_ALIGN_TOP_RIGHT, -4, 4);

    if (n == 0) {
        mk_label_align(g_content, CJK14, C_DIM, "暂无任务", LV_ALIGN_CENTER, 0, 8);
        pthread_mutex_unlock(&g_st.mu);
        return;
    }
    if (g_sel_tasks < g_scroll_tasks) g_scroll_tasks = g_sel_tasks;
    if (g_sel_tasks >= g_scroll_tasks + 4) g_scroll_tasks = g_sel_tasks - 3;
    if (g_scroll_tasks > n - 4) g_scroll_tasks = n > 4 ? n - 4 : 0;

    for (int row = 0; row < 4; row++) {
        int i = g_scroll_tasks + row;
        if (i >= n) break;
        task_t *t = &g_st.tasks[i];
        int sel = i == g_sel_tasks;
        lv_obj_t *b = mk_box2(g_content, 0, 18 + row * 29, 294, 28, sel ? C_LIFT : C_CARD, 6, C_PURPLE_L, sel ? 1 : 0);
        mk_box(b, 7, 9, 6, 6, status_color(t->status), 3);
        mk_label_dots(b, CJK14, C_TEXT, t->name[0] ? t->name : t->id, 18, 0, 140);
        char sub[64];
        if (t->goals_total > 0) snprintf(sub, sizeof sub, "%s  %d/%d", status_short(t->status), t->goals_met, t->goals_total);
        else snprintf(sub, sizeof sub, "%s", status_short(t->status));
        mk_label_dots(b, F10, C_DIM, sub, 18, 16, 120);
        if (t->has_findings) {
            char fc[32];
            snprintf(fc, sizeof fc, "C%d H%d M%d", t->f_crit, t->f_high, t->f_med);
            mk_label_align(b, F10, C_MUTED, fc, LV_ALIGN_TOP_RIGHT, -8, 3);
        }
        if (t->turbo) mk_pill_r(b, 294 - 8 - 34, 15, 34, 12, 0x2A1E52, F10, C_PURPLE_L, "TURBO", 4);
        else if (t->goals_total > 0) {
            lv_obj_t *bar = lv_bar_create(b);
            lv_obj_remove_style_all(bar);
            lv_obj_set_pos(bar, 294 - 8 - 62, 21);
            lv_obj_set_size(bar, 62, 4);
            lv_bar_set_range(bar, 0, t->goals_total);
            lv_bar_set_value(bar, t->goals_met, LV_ANIM_OFF);
            lv_obj_set_style_bg_color(bar, lv_color_hex(C_LIFT), LV_PART_MAIN);
            lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
            lv_obj_set_style_radius(bar, 2, LV_PART_MAIN);
            lv_obj_set_style_bg_color(bar, lv_color_hex(status_color(t->status)), LV_PART_INDICATOR);
            lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
            lv_obj_set_style_radius(bar, 2, LV_PART_INDICATOR);
        }
    }
    pthread_mutex_unlock(&g_st.mu);
}

/* ================= findings list (shared) ================= */

static void build_findings_list(lv_obj_t *par, int y, int rows, int row_h) {
    int n = g_st.nfindings;
    if (g_sel_find >= n) g_sel_find = n > 0 ? n - 1 : 0;
    if (g_sel_find < 0) g_sel_find = 0;
    if (n == 0) {
        mk_label_align(par, CJK14, C_DIM, "暂无发现", LV_ALIGN_CENTER, 0, (row_h * rows) / 2);
        return;
    }
    if (g_sel_find < g_scroll_find) g_scroll_find = g_sel_find;
    if (g_sel_find >= g_scroll_find + rows) g_scroll_find = g_sel_find - rows + 1;
    if (g_scroll_find > n - rows) g_scroll_find = n > rows ? n - rows : 0;
    for (int r = 0; r < rows; r++) {
        int i = g_scroll_find + r;
        if (i >= n) break;
        finding_t *f = &g_st.findings[i];
        int sel = i == g_sel_find;
        lv_obj_t *b = mk_box2(par, 0, y + r * row_h, 294, row_h - 1, sel ? C_LIFT : C_CARD, 5, C_PURPLE_L, sel ? 1 : 0);
        mk_pill(b, 5, 6, 36, 16, sev_color(f->severity), F10, 0x120D16, sev_short(f->severity), 4);
        mk_label_dots(b, CJK14, C_TEXT, f->name[0] ? f->name : f->vulnclass, 47, -1, 186);
        char sub[80];
        snprintf(sub, sizeof sub, "%s", f->target[0] ? f->target : f->vulnclass);
        mk_label_dots(b, F10, C_DIM, sub, 47, 15, 186);
        mk_label_align(b, F10, !strcmp(f->status, "pending") ? C_AMBER : !strcmp(f->status, "accepted") ? C_GREEN : C_DIM,
                       f->status, LV_ALIGN_TOP_RIGHT, -8, 2);
    }
}

/* ================= DETAIL ================= */

static void build_detail(void) {
    pthread_mutex_lock(&g_st.mu);
    int ai = api_focus_index();
    task_t *t = ai >= 0 ? &g_st.tasks[ai] : NULL;

    /* header */
    mk_label_dots(g_content, CJK14, C_TEXT, t ? (t->name[0] ? t->name : t->id) : "任务", 2, 1, 142);
    static const char *tabs[3] = { "1 直播", "2 发现", "3 控制" };
    for (int i = 0; i < 3; i++) {
        int act = i == g_detail_tab;
        lv_obj_t *tb = mk_box(g_content, 148 + i * 48, 0, 45, 19, act ? C_PURPLE : C_CARD, 9);
        mk_label_align(tb, CJK14, act ? C_TEXT : C_DIM, tabs[i], LV_ALIGN_CENTER, 0, -1);
    }
    int cy = 22;

    if (g_detail_tab == 0) {
        int n = g_st.nfeed;
        int rows = 4;
        int maxs = n > rows ? n - rows : 0;
        if (g_feed_scroll > maxs) g_feed_scroll = maxs;
        if (g_feed_scroll < 0) g_feed_scroll = 0;
        if (n == 0) {
            mk_label_align(g_content, CJK14, C_DIM, "暂无活动 · 等待 worker", LV_ALIGN_CENTER, 0, 40);
        } else {
            int end = n - g_feed_scroll;
            int start = end - rows;
            static const char *kinds[] = { "tool_use", "tool_result", "thinking", "text", "result", "intent" };
            for (int r = 0; r < rows; r++) {
                int idx = start + r;
                if (idx < 0 || idx >= end) continue;
                feed_t *f = &g_st.feed[idx];
                int y = cy + r * 28;
                uint32_t kc = C_DIM;
                if (!strcmp(f->kind, "tool_use")) kc = C_PURPLE_L;
                else if (!strcmp(f->kind, "tool_result")) kc = C_GREEN;
                else if (!strcmp(f->kind, "text")) kc = C_BLUE;
                else if (!strcmp(f->kind, "result")) kc = C_AMBER;
                char meta[96];
                snprintf(meta, sizeof meta, "[%s] %s | %s", f->time[0] ? f->time : "--:--:--", f->worker[0] ? f->worker : "worker", f->kind[0] ? f->kind : "log");
                mk_label_dots(g_content, F10, kc, meta, 2, y, 284);
                mk_label_dots(g_content, CJK14, f->is_error ? C_RED : C_TEXT, f->summary, 2, y + 11, 284);
            }
        }
    } else if (g_detail_tab == 1) {
        /* chips */
        char c1[16], c2[16], c3[16], c4[16];
        snprintf(c1, sizeof c1, "CRIT %d", g_st.st_crit);
        snprintf(c2, sizeof c2, "HIGH %d", g_st.st_high);
        snprintf(c3, sizeof c3, "MED %d", g_st.st_med);
        snprintf(c4, sizeof c4, "LOW %d", g_st.st_low);
        const char *ch[4] = { c1, c2, c3, c4 };
        uint32_t chc[4] = { C_RED, C_ORANGE, C_AMBER, C_MUTED };
        uint32_t chb[4] = { 0x3A1620, 0x38210F, 0x33290F, 0x232030 };
        for (int i = 0; i < 4; i++) mk_pill(g_content, 2 + i * 50, cy, 48, 16, chb[i], F10, chc[i], ch[i], 4);
        build_findings_list(g_content, cy + 19, 3, 28);
    } else if (g_detail_tab == 2) {
        if (g_sel_ctrl > 3) g_sel_ctrl = 3;
        const char *labels[4] = {
            (t && t->paused) ? "继续任务 Resume" : "暂停任务 Pause",
            "加速模式 Turbo",
            "延长 +10 分钟",
            "延长 +30 分钟"
        };
        const char *vals[4] = { "", (t && t->turbo) ? "ON" : "OFF", "+600s", "+1800s" };
        for (int i = 0; i < 4; i++) {
            int sel = i == g_sel_ctrl;
            lv_obj_t *row = mk_box2(g_content, 0, cy + i * 27, 294, 26, sel ? C_LIFT : C_CARD, 6, C_PURPLE_L, sel ? 1 : 0);
            mk_label(row, CJK14, C_TEXT, labels[i], 10, 4);
            if (vals[i][0]) mk_label_align(row, F12, C_PURPLE_L, vals[i], LV_ALIGN_RIGHT_MID, -10, 0);

        }
    }
    pthread_mutex_unlock(&g_st.mu);
}

/* ================= APPR ================= */

static void build_appr(void) {
    pthread_mutex_lock(&g_st.mu);
    int n = g_st.npending;
    if (n == 0) {
        lv_obj_t *c = mk_box(g_content, 128, 26, 38, 38, 0x133326, 19);
        lv_obj_set_style_border_width(c, 2, 0);
        lv_obj_set_style_border_color(c, lv_color_hex(C_GREEN), 0);
        mk_label_align(c, F16, C_GREEN, LV_SYMBOL_OK, LV_ALIGN_CENTER, 0, 0);
        mk_label_align(g_content, CJK16, C_TEXT, "无待审批", LV_ALIGN_TOP_MID, 0, 72);
        mk_label_align(g_content, CJK14, C_DIM, "一切安静", LV_ALIGN_TOP_MID, 0, 100);
        pthread_mutex_unlock(&g_st.mu);
        return;
    }
    if (g_sel_appr >= n) g_sel_appr = n - 1;
    if (g_sel_appr < 0) g_sel_appr = 0;
    pending_t *p = &g_st.pending[g_sel_appr];

    mk_label(g_content, CJK14, C_AMBER, "待审批", 2, 0);
    char cnt[24];
    snprintf(cnt, sizeof cnt, "%d / %d", g_sel_appr + 1, n);
    mk_label_align(g_content, F12, C_MUTED, cnt, LV_ALIGN_TOP_RIGHT, -4, 2);

    int armed = g_always_id == p->id && (now_ms() - g_always_at) < 1600;
    double ph = (double)(now_ms() % 1600) / 1600.0;
    int opa = 90 + (int)(150.0 * (0.5 + 0.5 * sin(ph * 2.0 * 3.14159265)));

    lv_obj_t *card = mk_box2(g_content, 0, 18, 294, 84, C_CARD, 8, armed ? C_PURPLE_L : C_AMBER, 2);
    lv_obj_set_style_border_opa(card, armed ? 255 : opa, 0);

    char top[48];
    snprintf(top, sizeof top, "#%d · 待审批", p->id);
    mk_label(card, CJK14, C_AMBER, top, 10, 0);

    uint32_t rc = sev_color(p->risk[0] ? p->risk : "medium");
    char rtxt[40];
    if (p->risk_score > 0) snprintf(rtxt, sizeof rtxt, "%s  %d", sev_short(p->risk), p->risk_score);
    else snprintf(rtxt, sizeof rtxt, "%s", sev_short(p->risk));
    mk_pill(card, 294 - 10 - 88, 4, 88, 16, rc, F10, 0x140D16, rtxt, 4);

    char tl[200];
    snprintf(tl, sizeof tl, "%s  /  %s  /  %s", p->tool[0] ? p->tool : "tool", p->agent[0] ? p->agent : "agent", p->target[0] ? p->target : p->task_name);
    mk_label_dots(card, F12, C_MUTED, tl, 10, 17, 272);

    lv_obj_t *cmd = mk_box(card, 8, 33, 278, 30, C_CMD, 4);
    lv_obj_t *cmd_lbl = mk_label_wrap(cmd, F12, C_TEXT, p->command[0] ? p->command : "(no tool input)", 6, 0, 266, 30);

    mk_label_dots(card, CJK14, C_MUTED, p->reason[0] ? p->reason : "无说明", 10, 64, 272);
    (void)cmd_lbl;

    /* action buttons */
    lv_obj_t *b1 = mk_box2(g_content, 0, 105, 94, 25, 0x10291E, 6, C_GREEN, 1);
    mk_label_align(b1, CJK14, C_GREEN, "Enter 允许", LV_ALIGN_CENTER, 0, -1);
    lv_obj_t *b2 = mk_box2(g_content, 100, 105, 94, 25, 0x2A141B, 6, C_RED, 1);
    mk_label_align(b2, CJK14, C_RED, "退格 拒绝", LV_ALIGN_CENTER, 0, -1);
    lv_obj_t *b3 = mk_box2(g_content, 200, 105, 94, 25, armed ? C_PURPLE : 0x1B1530, 6, C_PURPLE_L, 1);
    mk_label_align(b3, CJK14, armed ? C_TEXT : C_PURPLE_L, armed ? "再按 A 确认" : "A×2 始终", LV_ALIGN_CENTER, 0, -1);
    pthread_mutex_unlock(&g_st.mu);
}

/* ================= FINDINGS ================= */

static void build_findings(void) {
    pthread_mutex_lock(&g_st.mu);
    char c1[16], c2[16], c3[16], c4[16];
    snprintf(c1, sizeof c1, "CRIT %d", g_st.st_crit);
    snprintf(c2, sizeof c2, "HIGH %d", g_st.st_high);
    snprintf(c3, sizeof c3, "MED %d", g_st.st_med);
    snprintf(c4, sizeof c4, "LOW %d", g_st.st_low);
    const char *ch[4] = { c1, c2, c3, c4 };
    uint32_t chc[4] = { C_RED, C_ORANGE, C_AMBER, C_MUTED };
    uint32_t chb[4] = { 0x3A1620, 0x38210F, 0x33290F, 0x232030 };
    for (int i = 0; i < 4; i++) mk_pill(g_content, 2 + i * 50, 0, 48, 16, chb[i], F10, chc[i], ch[i], 4);
    int tot = g_st.st_total > g_st.nfindings ? g_st.st_total : g_st.nfindings;
    char t[24];
    snprintf(t, sizeof t, "共 %d", tot);
    mk_label_align(g_content, CJK14, C_DIM, t, LV_ALIGN_TOP_RIGHT, -2, 0);
    build_findings_list(g_content, 19, 4, 28);
    pthread_mutex_unlock(&g_st.mu);
}

/* ================= RADAR ================= */

static inline void rpx(lv_obj_t *cv, int x, int y, uint32_t col) {
    if (x < 0 || y < 0 || x >= 116 || y >= 116) return;
    lv_canvas_set_px(cv, x, y, lv_color_hex(col), LV_OPA_COVER);
}

static void rline(lv_obj_t *cv, int x0, int y0, int x1, int y1, uint32_t col) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        rpx(cv, x0, y0, col);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void rcircle(lv_obj_t *cv, int cx, int cy, int r, uint32_t col) {
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        rpx(cv, cx + x, cy + y, col); rpx(cv, cx + y, cy + x, col);
        rpx(cv, cx - y, cy + x, col); rpx(cv, cx - x, cy + y, col);
        rpx(cv, cx - x, cy - y, col); rpx(cv, cx - y, cy - x, col);
        rpx(cv, cx + y, cy - x, col); rpx(cv, cx + x, cy - y, col);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

static unsigned hash_str(const char *s) {
    unsigned h = 5381;
    for (; s && *s; s++) h = h * 33u + (unsigned char)*s;
    return h;
}

static void draw_radar(lv_obj_t *cv) {
    lv_canvas_fill_bg(cv, lv_color_hex(0x100E18), LV_OPA_COVER);
    int c = 58;
    rcircle(cv, c, c, 52, 0x2A2140);
    rcircle(cv, c, c, 35, 0x221D33);
    rcircle(cv, c, c, 18, 0x221D33);
    for (int i = 0; i < 52; i++) {
        if (i % 3 != 0) {
            rpx(cv, c + i, c, 0x1E1930);
            rpx(cv, c - i, c, 0x1E1930);
            rpx(cv, c, c + i, 0x1E1930);
            rpx(cv, c, c - i, 0x1E1930);
        }
    }
    double ang = (double)((now_ms() % 4000) * 360.0 / 4000.0);
    static const uint32_t trail[4] = { 0x8F6BFF, 0x5A34B8, 0x38247A, 0x241A4A };
    for (int k = 0; k < 4; k++) {
        double a = (ang - k * 9.0) * 3.14159265 / 180.0;
        int x1 = c + (int)(52.0 * cos(a));
        int y1 = c + (int)(52.0 * sin(a));
        rline(cv, c, c, x1, y1, trail[k]);
    }
    rpx(cv, c, c, C_TEXT);
    for (int i = 0; i < g_st.nfindings && i < 12; i++) {
        unsigned h = hash_str(g_st.findings[i].id);
        double a = (double)(h % 360) * 3.14159265 / 180.0;
        int rr = 16 + (int)((h / 37) % 34);
        int x = c + (int)(rr * cos(a));
        int y = c + (int)(rr * sin(a));
        uint32_t col = sev_color(g_st.findings[i].severity);
        rpx(cv, x, y, col);
        rpx(cv, x + 1, y, col);
        rpx(cv, x, y + 1, col);
        rpx(cv, x + 1, y + 1, col);
        if (!strcmp(g_st.findings[i].severity, "critical")) {
            rpx(cv, x - 1, y, col); rpx(cv, x + 2, y, col);
            rpx(cv, x, y - 1, col); rpx(cv, x, y + 2, col);
        }
    }
    lv_obj_invalidate(cv);
}

static void build_radar(void) {
    pthread_mutex_lock(&g_st.mu);
    mk_label(g_content, F10, C_DIM, "SCOPE RADAR", 2, 0);
    lv_obj_t *cv = lv_canvas_create(g_content);
    lv_obj_remove_flag(cv, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(cv, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(cv, 0, 0);
    lv_obj_set_pos(cv, 0, 12);
    lv_canvas_set_buffer(cv, g_radar_buf, 116, 116, LV_COLOR_FORMAT_RGB565);
    draw_radar(cv);

    int x = 122;
    mk_label(g_content, CJK14, C_DIM, "覆盖率", x, 4);
    if (!g_st.cov_loaded) {
        mk_label(g_content, CJK14, C_DIM, "等待数据…", x, 30);
    } else if (!g_st.cov_enabled) {
        mk_label(g_content, CJK14, C_DIM, "覆盖率未启用", x, 30);
    } else {
        char big[24];
        if (g_st.cov_pct >= 0) snprintf(big, sizeof big, "%.0f%%", g_st.cov_pct);
        else snprintf(big, sizeof big, "--");
        mk_label(g_content, F16, C_GREEN, big, x, 22);
        lv_obj_t *bar = lv_bar_create(g_content);
        lv_obj_remove_style_all(bar);
        lv_obj_set_pos(bar, x, 46);
        lv_obj_set_size(bar, 162, 8);
        lv_bar_set_range(bar, 0, 100);
        lv_bar_set_value(bar, g_st.cov_pct > 0 ? (int)g_st.cov_pct : 0, LV_ANIM_OFF);
        lv_obj_set_style_bg_color(bar, lv_color_hex(C_LIFT), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_radius(bar, 4, LV_PART_MAIN);
        lv_obj_set_style_bg_color(bar, lv_color_hex(C_PURPLE_L), LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
        lv_obj_set_style_radius(bar, 4, LV_PART_INDICATOR);
        char s[48];
        snprintf(s, sizeof s, "测试 %d / %d", g_st.cov_tested, g_st.cov_denom);
        mk_label(g_content, CJK14, C_MUTED, s, x, 60);
        if (g_st.cov_gaps > 0) snprintf(s, sizeof s, "缺口 %d", g_st.cov_gaps);
        else snprintf(s, sizeof s, "无缺口");
        mk_label(g_content, CJK14, g_st.cov_gaps > 0 ? C_AMBER : C_GREEN, s, x, 80);
    }
    /* isolation */
    lv_obj_t *dot = mk_box(g_content, x, 112, 5, 5, C_OFF, 3);
    char iso[40] = "未知";
    if (g_st.isolation[0]) snprintf(iso, sizeof iso, "%s", g_st.isolation);
    mk_label(g_content, F10, !strcmp(g_st.isolation, "isolated") ? C_GREEN : !strcmp(g_st.isolation, "degraded") ? C_RED : C_DIM, iso, x + 9, 109);
    (void)dot;
    if (g_st.posture_loaded && g_st.posture_ungated > 0) {
        char pg[40];
        snprintf(pg, sizeof pg, "未设门禁 %d", g_st.posture_ungated);
        mk_label_align(g_content, CJK14, C_AMBER, pg, LV_ALIGN_TOP_RIGHT, -4, 4);
    }
    pthread_mutex_unlock(&g_st.mu);
}

/* ================= SETTINGS ================= */

#define SET_ROWS 8

static void build_settings(void) {
    pthread_mutex_lock(&g_st.mu);
    mk_label(g_content, CJK14, C_TEXT, "设置", 2, 0);
    mk_label_align(g_content, F10, C_DIM, "VIGIL 1.0", LV_ALIGN_TOP_RIGHT, -4, 4);

    const char *keys[SET_ROWS] = { "主机", "用户", "服务器", "审批队列", "门禁缺口", "发现统计", "关于", "切换账号" };
    char vals[SET_ROWS][128];
    str_copy(vals[0], sizeof vals[0], net_host_url());
    str_copy(vals[1], sizeof vals[1], g_st.user[0] ? g_st.user : "未登录");
    if (g_st.last_err) snprintf(vals[2], sizeof vals[2], "离线 (err %d)", g_st.last_err);
    else if (g_st.version[0]) snprintf(vals[2], sizeof vals[2], "LIVE %s | %s", g_st.version, g_st.isolation[0] ? g_st.isolation : "n/a");
    else snprintf(vals[2], sizeof vals[2], "未连接");
    snprintf(vals[3], sizeof vals[3], "%d pending", g_st.npending);
    if (g_st.posture_loaded) snprintf(vals[4], sizeof vals[4], "ungated %d", g_st.posture_ungated);
    else snprintf(vals[4], sizeof vals[4], "--");
    snprintf(vals[5], sizeof vals[5], "%d | C%d H%d M%d L%d", g_st.st_total, g_st.st_crit, g_st.st_high, g_st.st_med, g_st.st_low);
    snprintf(vals[6], sizeof vals[6], "ARTEX console");
    snprintf(vals[7], sizeof vals[7], "Enter / L");

    if (g_sel_set >= SET_ROWS) g_sel_set = SET_ROWS - 1;
    if (g_sel_set < 0) g_sel_set = 0;
    if (g_sel_set < g_scroll_set) g_scroll_set = g_sel_set;
    if (g_sel_set >= g_scroll_set + 5) g_scroll_set = g_sel_set - 4;

    for (int r = 0; r < 5; r++) {
        int i = g_scroll_set + r;
        if (i >= SET_ROWS) break;
        int sel = i == g_sel_set;
        lv_obj_t *row = mk_box2(g_content, 0, 18 + r * 23, 294, 22, sel ? C_LIFT : C_CARD, 5, C_PURPLE_L, sel ? 1 : 0);
        mk_label(row, CJK14, sel ? C_TEXT : C_MUTED, keys[i], 8, 2);
        mk_label_dots(row, F12, sel ? C_TEXT : C_DIM, vals[i], 74, 3, 212);
    }
    pthread_mutex_unlock(&g_st.mu);
}

/* ================= LOGIN ================= */

static lv_obj_t *login_field(lv_obj_t *lr, int y, int idx, const char *label, const char *value) {
    lv_obj_t *f = mk_box2(lr, 40, y, 240, 22, C_CARD, 6, g_login_field == idx ? C_PURPLE_L : C_LINE, g_login_field == idx ? 2 : 1);
    mk_label(f, CJK14, C_DIM, label, 9, 2);
    if (value && value[0]) mk_label_dots(f, F12, C_TEXT, value, 58, 4, 174);
    return f;
}

static void build_login(lv_obj_t *lr) {
    mk_label_align(lr, F16, C_TEXT, "VIGIL", LV_ALIGN_TOP_MID, 0, 2);
    mk_box(lr, 136, 22, 48, 2, C_PURPLE_L, 1);
    mk_label_align(lr, CJK14, C_DIM, "ARTEX 值班控制台", LV_ALIGN_TOP_MID, 0, 25);

    login_field(lr, 44, 0, "主机", g_login_host);
    login_field(lr, 70, 1, "用户", g_login_user);
    char mask[64] = "";
    if (g_login_pass[0]) {
        size_t n = strlen(g_login_pass);
        if (n > 30) n = 30;
        for (size_t i = 0; i < n; i++) mask[i] = '*';
        mask[n] = 0;
    }
    login_field(lr, 96, 2, "密码", mask);

    int pend = api_login_pending();
    lv_obj_t *btn = mk_box2(lr, 110, 121, 100, 23, pend ? 0x3A3150 : C_PURPLE, 6, g_login_field == 3 ? C_TEXT : C_PURPLE_L, g_login_field == 3 ? 2 : 1);
    mk_label_align(btn, CJK14, C_TEXT, pend ? "登录中…" : "登 录", LV_ALIGN_CENTER, 0, -1);

    if (g_login_err[0]) mk_label_align(lr, CJK14, C_RED, g_login_err, LV_ALIGN_TOP_MID, 0, 145);
    else mk_label_align(lr, CJK14, C_DIM, "Tab 切换 · Enter 下一项 · Esc 长按退出", LV_ALIGN_TOP_MID, 0, 145);

    for (int i = 0; i < 9; i++) {
        int h = 4 + ((i * 5) % 9);
        mk_box(lr, 268 + i * 4, 18 - h, 2, h, 0x2A2140 + (i == 4 ? 0x5544CC : 0), 1);
    }
}

/* ================= rebuild / chrome ================= */

static void rebuild(void) {
    if (g_view == V_LOGIN) {
        set_hidden(g_top, 1); set_hidden(g_rail, 1); set_hidden(g_content, 1); set_hidden(g_hint_box, 1);
        set_hidden(g_login_root, 0);
        lv_obj_clean(g_login_root);
        build_login(g_login_root);
        return;
    }
    set_hidden(g_login_root, 1);
    set_hidden(g_top, 0); set_hidden(g_rail, 0); set_hidden(g_content, 0); set_hidden(g_hint_box, 0);
    update_chrome();
    lv_obj_clean(g_content);
    switch (g_view) {
        case V_HOME: build_home(); break;
        case V_TASKS: build_tasks(); break;
        case V_DETAIL: build_detail(); break;
        case V_APPR: build_appr(); break;
        case V_FINDINGS: build_findings(); break;
        case V_RADAR: build_radar(); break;
        case V_SETTINGS: build_settings(); break;
        default: break;
    }
}

void ui_init(void) {
    lv_obj_t *scr = lv_screen_active();
    lv_obj_remove_style_all(scr);
    lv_obj_set_style_bg_color(scr, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    g_root = scr;
    build_chrome(scr);

    g_login_root = mk_box(scr, 0, 0, SCR_W, SCR_H, C_BG, 0);
    lv_obj_set_style_bg_grad_color(g_login_root, lv_color_hex(0x17102C), 0);
    lv_obj_set_style_bg_grad_dir(g_login_root, LV_GRAD_DIR_VER, 0);
    set_hidden(g_login_root, 1);

    pthread_mutex_lock(&g_st.mu);
    int logged = g_st.logged_in;
    if (g_st.user[0]) str_copy(g_login_user, sizeof g_login_user, g_st.user);
    pthread_mutex_unlock(&g_st.mu);
    str_copy(g_login_host, sizeof g_login_host, net_host_url());
    if (!logged && !api_is_demo()) g_view = V_LOGIN;
    else g_view = V_HOME;
    g_login_field = 0;
    rebuild();
    s_last_build = now_ms();
}

void ui_force_rebuild(void) { g_force = 1; }
int ui_wants_exit(void) { return g_exit_req; }
void ui_on_login_ok(void (*cb)(void)) { g_login_ok_cb = cb; }
void ui_show_view(int v) { g_view = v; g_force = 1; }
void ui_set_demo(void) { }

/* ================= login keys ================= */

static void submit_login(void) {
    if (!g_login_host[0] || !g_login_user[0] || !g_login_pass[0]) {
        str_copy(g_login_err, sizeof g_login_err, "请填写主机、用户名和密码");
        return;
    }
    g_login_err[0] = 0;
    if (strcmp(g_login_host, net_host_url()) != 0) {
        if (net_set_host(g_login_host) != 0) {
            str_copy(g_login_err, sizeof g_login_err, "主机地址无效");
            return;
        }
    }
    api_login(g_login_user, g_login_pass);
}

static void login_key(const vkey_t *k) {
    if (k->type == VK_CHAR) {
        size_t l;
        if (g_login_field == 0) {
            l = strlen(g_login_host);
            if (l + 1 < sizeof g_login_host && k->ch >= 33 && k->ch < 127) { g_login_host[l] = k->ch; g_login_host[l + 1] = 0; }
        } else if (g_login_field == 1) {
            l = strlen(g_login_user);
            if (l + 1 < sizeof g_login_user && k->ch >= 33 && k->ch < 127) { g_login_user[l] = k->ch; g_login_user[l + 1] = 0; }
        } else if (g_login_field == 2) {
            l = strlen(g_login_pass);
            if (l + 1 < sizeof g_login_pass && k->ch >= 33 && k->ch < 127) { g_login_pass[l] = k->ch; g_login_pass[l + 1] = 0; }
        }
        g_login_err[0] = 0;
    } else if (k->type == VK_BACKSPACE) {
        if (g_login_field == 0) { size_t l = strlen(g_login_host); if (l) g_login_host[l - 1] = 0; }
        else if (g_login_field == 1) { size_t l = strlen(g_login_user); if (l) g_login_user[l - 1] = 0; }
        else if (g_login_field == 2) { size_t l = strlen(g_login_pass); if (l) g_login_pass[l - 1] = 0; }
    } else if (k->type == VK_TAB || k->type == VK_DOWN) {
        g_login_field = (g_login_field + 1) % 4;
    } else if (k->type == VK_UP) {
        g_login_field = (g_login_field + 3) % 4;
    } else if (k->type == VK_ENTER) {
        if (g_login_field < 3) g_login_field++;
        else submit_login();
    }
    g_force = 1;
}

/* ================= main key handler ================= */

static void remove_pending_local(int id) {
    pthread_mutex_lock(&g_st.mu);
    for (int i = 0; i < g_st.npending; i++) {
        if (g_st.pending[i].id == id) {
            memmove(&g_st.pending[i], &g_st.pending[i + 1], sizeof(pending_t) * (size_t)(g_st.npending - i - 1));
            g_st.npending--;
            break;
        }
    }
    g_st.gen++;
    pthread_mutex_unlock(&g_st.mu);
}

static char focus_id_dup(char *out, size_t n) {
    pthread_mutex_lock(&g_st.mu);
    api_focus_id(out, n);
    pthread_mutex_unlock(&g_st.mu);
    return out[0];
}

static int focus_task_snapshot(int *paused, int *turbo) {
    pthread_mutex_lock(&g_st.mu);
    int idx = api_focus_index();
    if (idx < 0) { pthread_mutex_unlock(&g_st.mu); return 0; }
    *paused = g_st.tasks[idx].paused;
    *turbo = g_st.tasks[idx].turbo;
    pthread_mutex_unlock(&g_st.mu);
    return 1;
}

static int focus_finding_id(char *out, size_t n, int idx) {
    pthread_mutex_lock(&g_st.mu);
    if (idx < 0 || idx >= g_st.nfindings) { pthread_mutex_unlock(&g_st.mu); return 0; }
    str_copy(out, n, g_st.findings[idx].id);
    pthread_mutex_unlock(&g_st.mu);
    return 1;
}

static int pending_snapshot(int idx, int *pid, const char **unused) {
    (void)unused;
    pthread_mutex_lock(&g_st.mu);
    if (idx < 0 || idx >= g_st.npending) { pthread_mutex_unlock(&g_st.mu); return 0; }
    *pid = g_st.pending[idx].id;
    pthread_mutex_unlock(&g_st.mu);
    return 1;
}

static void do_refresh_all(void) {
    if (api_is_demo()) { toast("演示模式 · 数据自动刷新"); return; }
    char fid[48] = "";
    focus_id_dup(fid, sizeof fid);
    s_next_health = s_next_pending = s_next_activity = s_next_tasks = 0;
    s_next_find = s_next_cov = s_next_stats = s_next_posture = 0;
    api_req_health();
    api_req_tasks();
    api_req_pending();
    api_req_stats();
    api_req_posture();
    if (fid[0]) { api_req_findings(fid); api_req_coverage(fid); api_req_activity(fid, -1); }
    toast("刷新请求已发送");
}

void ui_key(const vkey_t *k) {
    if (!k || k->type == VK_NONE) return;
    if (k->type == VK_ESC_LONG) { g_exit_req = 1; return; }
    if (g_view == V_LOGIN) { login_key(k); return; }

    if (k->type == VK_CHAR && k->ch >= '1' && k->ch <= '6') {
        if (g_view == V_DETAIL) {
            if (k->ch <= '3') g_detail_tab = k->ch - '1';
            else g_view = (k->ch - '1');
        } else {
            g_view = k->ch - '1';
            if (g_view == V_APPR) g_sel_appr = 0;
        }
        g_force = 1;
        return;
    }
    if (k->type == VK_ESC) {
        if (g_view == V_DETAIL) g_view = V_TASKS;
        else if (g_view != V_HOME) g_view = V_HOME;
        g_force = 1;
        return;
    }
    /* Z/C (left/right): switch detail tabs, or cycle the main views */
    if (k->type == VK_LEFT || k->type == VK_RIGHT) {
        if (g_view == V_DETAIL) {
            g_detail_tab = (g_detail_tab + (k->type == VK_RIGHT ? 1 : 2)) % 3;
        } else if (g_view >= 0 && g_view < 6) {
            g_view = (g_view + (k->type == VK_RIGHT ? 1 : 5)) % 6;
            if (g_view == V_APPR) g_sel_appr = 0;
        }
        g_force = 1;
        return;
    }
    /* R refreshes the current view, except on the findings views where R = retest */
    if (k->type == VK_CHAR && (k->ch == 'r' || k->ch == 'R') &&
        g_view != V_FINDINGS && !(g_view == V_DETAIL && g_detail_tab == 1)) {
        switch (g_view) {
            case V_TASKS: if (api_is_demo()) toast("演示模式 · 数据自动刷新"); else { api_req_tasks(); toast("刷新任务…"); } break;
            case V_APPR: if (api_is_demo()) toast("演示模式 · 数据自动刷新"); else { api_req_pending(); toast("刷新审批…"); } break;
            case V_DETAIL: if (api_is_demo()) toast("演示模式 · 数据自动刷新"); else { do_refresh_all(); } break;
            case V_RADAR: if (!api_is_demo()) { char fid[48]; if (focus_id_dup(fid, sizeof fid)) { api_req_coverage(fid); api_req_posture(); } } toast("刷新覆盖率…"); break;
            default: do_refresh_all(); break;
        }
        g_force = 1;
        return;
    }

    switch (g_view) {
        case V_HOME:
            if (k->type == VK_ENTER) {
                pthread_mutex_lock(&g_st.mu);
                int np = g_st.npending;
                pthread_mutex_unlock(&g_st.mu);
                g_view = np > 0 ? V_APPR : V_TASKS;
                if (g_view == V_APPR) g_sel_appr = 0;
            }
            break;
        case V_TASKS: {
            int n;
            pthread_mutex_lock(&g_st.mu); n = g_st.ntasks; pthread_mutex_unlock(&g_st.mu);
            if (k->type == VK_UP && g_sel_tasks > 0) g_sel_tasks--;
            else if (k->type == VK_DOWN && g_sel_tasks < n - 1) g_sel_tasks++;
            else if (k->type == VK_ENTER && n > 0) {
                char id[48] = "";
                pthread_mutex_lock(&g_st.mu);
                if (g_sel_tasks < g_st.ntasks) str_copy(id, sizeof id, g_st.tasks[g_sel_tasks].id);
                pthread_mutex_unlock(&g_st.mu);
                if (id[0]) {
                    api_set_focus(id);
                    g_detail_tab = 0;
                    g_feed_scroll = 0;
                    g_sel_find = 0; g_scroll_find = 0;
                    g_sel_ctrl = 0;
                    g_view = V_DETAIL;
                }
            }
            break;
        }
        case V_DETAIL: {
            char fid[48] = "";
            focus_id_dup(fid, sizeof fid);
            if (g_detail_tab == 0) {
                if (k->type == VK_UP) g_feed_scroll++;
                else if (k->type == VK_DOWN && g_feed_scroll > 0) g_feed_scroll--;
                else if (k->type == VK_CHAR && (k->ch == 'p' || k->ch == 'P')) {
                    int paused, turbo;
                    if (fid[0] && focus_task_snapshot(&paused, &turbo)) {
                        api_control(fid, paused ? "resume" : "pause");
                        toast(paused ? "继续任务 · 已发送" : "暂停任务 · 已发送");
                    }
                } else if (k->type == VK_CHAR && (k->ch == 't' || k->ch == 'T')) {
                    int paused, turbo;
                    if (fid[0] && focus_task_snapshot(&paused, &turbo)) {
                        api_set_turbo(fid, !turbo);
                        toast(!turbo ? "Turbo 开 · 已发送" : "Turbo 关 · 已发送");
                    }
                } else if (k->type == VK_CHAR && (k->ch == 'e' || k->ch == 'E')) {
                    if (fid[0]) { api_extend(fid, 600); toast("延长 +10 分钟 · 已发送"); }
                }
            } else if (g_detail_tab == 1) {
                int n;
                pthread_mutex_lock(&g_st.mu); n = g_st.nfindings; pthread_mutex_unlock(&g_st.mu);
                if (k->type == VK_UP && g_sel_find > 0) g_sel_find--;
                else if (k->type == VK_DOWN && g_sel_find < n - 1) g_sel_find++;
                else if (k->type == VK_CHAR && (k->ch == 'r' || k->ch == 'R')) {
                    char fnd[48] = "";
                    if (focus_finding_id(fnd, sizeof fnd, g_sel_find)) { api_retest(fnd); toast("已请求复测 #%s", fnd); }
                }
            } else if (g_detail_tab == 2) {
                if (k->type == VK_UP && g_sel_ctrl > 0) g_sel_ctrl--;
                else if (k->type == VK_DOWN && g_sel_ctrl < 3) g_sel_ctrl++;
                else if (k->type == VK_ENTER && fid[0]) {
                    int paused = 0, turbo = 0;
                    focus_task_snapshot(&paused, &turbo);
                    if (g_sel_ctrl == 0) { api_control(fid, paused ? "resume" : "pause"); toast(paused ? "继续任务 · 已发送" : "暂停任务 · 已发送"); }
                    else if (g_sel_ctrl == 1) { api_set_turbo(fid, !turbo); toast(!turbo ? "Turbo 开 · 已发送" : "Turbo 关 · 已发送"); }
                    else if (g_sel_ctrl == 2) { api_extend(fid, 600); toast("延长 +10 分钟 · 已发送"); }
                    else if (g_sel_ctrl == 3) { api_extend(fid, 1800); toast("延长 +30 分钟 · 已发送"); }
                }
            }
            break;
        }
        case V_APPR: {
            int n;
            pthread_mutex_lock(&g_st.mu); n = g_st.npending; pthread_mutex_unlock(&g_st.mu);
            if (k->type == VK_UP && g_sel_appr > 0) g_sel_appr--;
            else if (k->type == VK_DOWN && g_sel_appr < n - 1) g_sel_appr++;
            else if (k->type == VK_ENTER || k->type == VK_BACKSPACE) {
                int pid;
                if (pending_snapshot(g_sel_appr, &pid, NULL)) {
                    if (k->type == VK_ENTER) { api_decide(pid, "allowed", NULL); toast("已允许 #%d", pid); }
                    else { api_decide(pid, "denied", NULL); toast("已拒绝 #%d", pid); }
                    remove_pending_local(pid);
                    g_always_id = -1;
                }
            } else if (k->type == VK_CHAR && (k->ch == 'a' || k->ch == 'A')) {
                int pid;
                if (pending_snapshot(g_sel_appr, &pid, NULL)) {
                    if (g_always_id == pid && (now_ms() - g_always_at) < 1600) {
                        api_always(pid, NULL);
                        toast("始终允许 #%d", pid);
                        remove_pending_local(pid);
                        g_always_id = -1;
                    } else {
                        g_always_id = pid;
                        g_always_at = now_ms();
                        toast("再按一次 A 确认始终允许 #%d", pid);
                    }
                }
            }
            break;
        }
        case V_FINDINGS: {
            int n;
            pthread_mutex_lock(&g_st.mu); n = g_st.nfindings; pthread_mutex_unlock(&g_st.mu);
            if (k->type == VK_UP && g_sel_find > 0) g_sel_find--;
            else if (k->type == VK_DOWN && g_sel_find < n - 1) g_sel_find++;
            else if (k->type == VK_CHAR && (k->ch == 'r' || k->ch == 'R')) {
                char fnd[48] = "";
                if (focus_finding_id(fnd, sizeof fnd, g_sel_find)) { api_retest(fnd); toast("已请求复测 #%s", fnd); }
            }
            break;
        }
        case V_SETTINGS:
            if (k->type == VK_UP && g_sel_set > 0) g_sel_set--;
            else if (k->type == VK_DOWN && g_sel_set < SET_ROWS - 1) g_sel_set++;
            else if ((k->type == VK_ENTER && g_sel_set == 7) || (k->type == VK_CHAR && (k->ch == 'l' || k->ch == 'L'))) {
                pthread_mutex_lock(&g_st.mu);
                if (g_st.user[0]) str_copy(g_login_user, sizeof g_login_user, g_st.user);
                pthread_mutex_unlock(&g_st.mu);
                str_copy(g_login_host, sizeof g_login_host, net_host_url());
                g_login_pass[0] = 0;
                g_login_err[0] = 0;
                g_login_field = 2;
                g_view = V_LOGIN;
            }
            break;
        default: break;
    }
    g_force = 1;
}

/* ================= pump / tick ================= */

static void schedule_requests(unsigned long long now) {
    static unsigned long long s_health = 0;
    if (api_is_demo()) return;
    if (now >= s_health) { s_health = now + 15000; api_req_health(); }
    int logged;
    char fid[48] = "";
    pthread_mutex_lock(&g_st.mu);
    logged = g_st.logged_in;
    pthread_mutex_unlock(&g_st.mu);
    if (!logged) return;
    pthread_mutex_lock(&g_st.mu); api_focus_id(fid, sizeof fid); pthread_mutex_unlock(&g_st.mu);
    if (now >= s_next_pending) { s_next_pending = now + 2000; api_req_pending(); }
    if (now >= s_next_activity) { s_next_activity = now + 3000; if (fid[0]) api_req_activity(fid, -1); }
    if (now >= s_next_tasks) { s_next_tasks = now + 8000; api_req_tasks(); }
    if (now >= s_next_find) { s_next_find = now + 12000; api_req_findings(fid); }
    if (now >= s_next_stats) { s_next_stats = now + 15000; api_req_stats(); }
    if (now >= s_next_cov) { s_next_cov = now + 12000; if (fid[0]) api_req_coverage(fid); }
    if (now >= s_next_posture) { s_next_posture = now + 15000; api_req_posture(); }
}

void ui_pump(void) {
    vkey_t k;
    input_set_text_mode(g_view == V_LOGIN);
    while (input_poll(&k)) ui_key(&k);

    unsigned long long now = now_ms();

    if (api_is_demo()) {
        if (now >= s_last_demo + 1000) { s_last_demo = now; api_demo_tick(); }
    } else {
        if (g_view != V_LOGIN) {
            int li;
            pthread_mutex_lock(&g_st.mu); li = g_st.logged_in; pthread_mutex_unlock(&g_st.mu);
            if (!li && !g_st.token[0]) {
                /* session expired (401): back to the login screen */
                str_copy(g_login_host, sizeof g_login_host, net_host_url());
                pthread_mutex_lock(&g_st.mu);
                if (g_st.user[0]) str_copy(g_login_user, sizeof g_login_user, g_st.user);
                pthread_mutex_unlock(&g_st.mu);
                g_login_pass[0] = 0;
                g_login_field = 2;
                str_copy(g_login_err, sizeof g_login_err, "会话已过期，请重新登录");
                s_prev_login_res = 1;
                g_view = V_LOGIN;
                g_force = 1;
            }
        }
        schedule_requests(now);
        if (g_view == V_LOGIN) {
            int r = api_login_result();
            if (r == 1 && s_prev_login_res != 1) {
                s_prev_login_res = 1;
                g_login_err[0] = 0;
                g_login_pass[0] = 0;
                g_view = V_HOME;
                s_next_health = s_next_pending = s_next_activity = s_next_tasks = 0;
                s_next_find = s_next_cov = s_next_stats = s_next_posture = 0;
                if (g_login_ok_cb) g_login_ok_cb();
                toast("登录成功");
                g_force = 1;
            } else if (r == -1) {
                if (s_prev_login_res != -1) {
                    s_prev_login_res = -1;
                    pthread_mutex_lock(&g_st.mu);
                    if (g_st.last_err_msg[0] && !g_login_err[0]) str_copy(g_login_err, sizeof g_login_err, g_st.last_err_msg);
                    else if (!g_login_err[0]) str_copy(g_login_err, sizeof g_login_err, "登录失败");
                    pthread_mutex_unlock(&g_st.mu);
                    g_force = 1;
                }
            } else {
                s_prev_login_res = r;
            }
        } else s_prev_login_res = 1;
    }

    if (g_force || now - s_last_build >= 180) {
        g_force = 0;
        s_last_build = now;
        rebuild();
    }
}