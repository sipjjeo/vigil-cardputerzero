#include "api.h"
#include "net.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

state_t g_st;

/* ================= globals ================= */

typedef enum {
    JOB_LOGIN = 0,
    JOB_INITSTATUS,
    JOB_HEALTH,
    JOB_TASKS,
    JOB_PENDING,
    JOB_ACTIVITY,
    JOB_ACTIVITY_HIST,
    JOB_FINDINGS,
    JOB_STATS,
    JOB_COVERAGE,
    JOB_POSTURE,
    JOB_DECIDE,
    JOB_ALWAYS,
    JOB_CONTROL,
    JOB_TURBO,
    JOB_EXTEND,
    JOB_CHAT,
    JOB_RETEST,
    JOB_COUNT
} job_type_t;

typedef struct {
    job_type_t type;
    char id[48];
    char id2[48];
    char s[512];
    int n;
    int n2;
} job_t;

static job_t g_q[48];
static int q_head, q_tail, q_cnt;
static int g_inflight[JOB_COUNT];
static pthread_mutex_t q_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t q_cv = PTHREAD_COND_INITIALIZER;
static int g_quit = 0;
static int g_started = 0;
static pthread_t g_worker;
static int g_demo = 0;
static char g_focus[48] = "";
static int g_busy = 0;
static int g_login_state = 0; /* 0 idle, 1 pending, 1? use separate: 2 ok, -1 fail */
static int s_pulse[MAX_PULSE];
static long long s_pulse_ts[MAX_PULSE];
static int g_demo_secs = 0;
static int g_demo_connected = 0;

unsigned long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000ULL + (unsigned long long)(ts.tv_nsec / 1000000);
}

int api_is_demo(void) { return g_demo; }
void api_set_busy(int b) { g_busy = b; }
int api_busy(void) { return g_busy; }

/* ================= pulse ring ================= */

static int w_idx;
int api_pulse_get(int age) {
    int idx = (w_idx - 1 - age) % MAX_PULSE;
    if (idx < 0) idx += MAX_PULSE * 100;
    idx %= MAX_PULSE;
    long long now = (long long)time(NULL);
    if (now - s_pulse_ts[idx] > age + 90) return 0;
    return s_pulse[idx];
}

static void pulse_add(int n) {
    long long now = (long long)time(NULL);
    int i = w_idx % MAX_PULSE;
    if (now - s_pulse_ts[i] > 5) { s_pulse[i] = 0; }
    s_pulse[i] += n;
    s_pulse_ts[i] = now;
    w_idx++;
}

void api_pulse_reset(void) {
    memset(s_pulse, 0, sizeof s_pulse);
    memset(s_pulse_ts, 0, sizeof s_pulse_ts);
    w_idx = 0;
}

/* ================= queue ================= */

static void enqueue(job_t *j) {
    pthread_mutex_lock(&q_mu);
    if (g_demo || !g_started) { pthread_mutex_unlock(&q_mu); return; }
    if (q_cnt >= (int)(sizeof g_q / sizeof g_q[0])) { pthread_mutex_unlock(&q_mu); return; }
    if (j->type < JOB_COUNT) g_inflight[j->type] = 1;
    g_q[q_tail] = *j;
    q_tail = (q_tail + 1) % (int)(sizeof g_q / sizeof g_q[0]);
    q_cnt++;
    pthread_cond_signal(&q_cv);
    pthread_mutex_unlock(&q_mu);
}

static void enqueue_dedup(job_t *j) {
    pthread_mutex_lock(&q_mu);
    if (g_demo || !g_started || g_inflight[j->type]) { pthread_mutex_unlock(&q_mu); return; }
    if (q_cnt >= (int)(sizeof g_q / sizeof g_q[0])) { pthread_mutex_unlock(&q_mu); return; }
    g_inflight[j->type] = 1;
    g_q[q_tail] = *j;
    q_tail = (q_tail + 1) % (int)(sizeof g_q / sizeof g_q[0]);
    q_cnt++;
    pthread_cond_signal(&q_cv);
    pthread_mutex_unlock(&q_mu);
}

/* ================= helpers ================= */

static void note_ok(void) {
    g_st.last_err = 0;
    g_st.last_err_msg[0] = 0;
    g_st.last_ok_ms = now_ms();
    g_st.gen++;
}

static void note_err(int code, const char *msg) {
    g_st.last_err = code;
    str_copy(g_st.last_err_msg, sizeof g_st.last_err_msg, msg ? msg : "");
    g_st.gen++;
}

static void get_token(char *out, size_t n) {
    pthread_mutex_lock(&g_st.mu);
    str_copy(out, n, g_st.token);
    pthread_mutex_unlock(&g_st.mu);
}

/* HTTP call with auth token; returns NET_ERR code; *status gets HTTP code */
static int http_call(const char *method, const char *path, const char *body, sb_t *out, int *status) {
    char token[1100];
    get_token(token, sizeof token);
    int rc = net_request(method, path, body, token[0] ? token : NULL, out, status);
    if (rc == NET_ERR_NONE && status && *status == 401) {
        pthread_mutex_lock(&g_st.mu);
        g_st.logged_in = 0;
        g_st.token[0] = 0;
        str_copy(g_st.last_err_msg, sizeof g_st.last_err_msg, "会话已过期，请重新登录");
        g_st.gen++;
        pthread_mutex_unlock(&g_st.mu);
    }
    return rc;
}

static void urlenc(const char *src, char *dst, size_t n) {
    size_t o = 0;
    for (; src && *src && o + 4 < n; src++) {
        unsigned char c = (unsigned char)*src;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            dst[o++] = (char)c;
        } else {
            o += (size_t)snprintf(dst + o, n - o, "%%%02X", c);
        }
    }
    dst[o] = 0;
}

static void extract_target(const char *text, char *out, size_t n) {
    out[0] = 0;
    if (!text) return;
    const char *p = strstr(text, "http://");
    if (!p) p = strstr(text, "https://");
    if (p) {
        const char *s = strstr(p, "://") + 3;
        size_t i = 0;
        while (s[i] && s[i] != '/' && s[i] != '?' && s[i] != ' ' && s[i] != '"' && s[i] != '\'' && i + 1 < n) {
            out[i] = s[i];
            i++;
        }
        out[i] = 0;
        if (i) return;
    }
    str_copy(out, n, text);
}

/* ================= parsing ================= */

static void parse_task(const jv_t *t, task_t *dst) {
    memset(dst, 0, sizeof *dst);
    str_copy(dst->id, sizeof dst->id, jv_str(t, "id", ""));
    const char *nm = jv_str(t, "name", NULL);
    if (!nm || !*nm) nm = jv_str(t, "goal", NULL);
    if (!nm || !*nm) nm = jv_str(t, "description", "");
    str_copy(dst->name, sizeof dst->name, nm);
    str_copy(dst->description, sizeof dst->description, jv_str(t, "description", ""));
    str_copy(dst->status, sizeof dst->status, jv_str(t, "status", "created"));
    str_copy(dst->engine, sizeof dst->engine, jv_str(t, "engine_mode", ""));
    dst->paused = jv_bool(t, "paused", 0) || !strcmp(dst->status, "paused");
    dst->turbo = jv_bool(t, "turbo", 0);
    dst->target_gate = jv_bool(t, "target_gate", 0);
    dst->queued = jv_bool(t, "queued", 0);
    dst->created = parse_unix(t, "created_unix");
    dst->last_activity = parse_unix(t, "last_activity_unix");
    const jv_t *f = jv_get(t, "findings");
    if (f && f->type == JV_OBJ) {
        dst->has_findings = 1;
        dst->f_crit = (int)jv_num(f, "critical", 0);
        dst->f_high = (int)jv_num(f, "high", 0);
        dst->f_med = (int)jv_num(f, "medium", 0);
        dst->f_low = (int)jv_num(f, "low", 0);
    }
    dst->goals_total = (int)jv_num(t, "goals_total", 0);
    dst->goals_met = (int)jv_num(t, "goals_met", 0);
}

static void flatten_tool_input(const jv_t *ti, sb_t *b, size_t max) {
    sb_reset(b);
    if (!ti || ti->type != JV_OBJ) return;
    const char *prio[] = { "command", "cmd", "url", "path", "code", "script", "query", "target", NULL };
    for (int i = 0; prio[i]; i++) {
        const char *s = jv_str(ti, prio[i], NULL);
        if (s && *s) {
            if (i > 0 && prio[i][0] == 'u' && prio[i][1] == 'r') {
                /* url: show as-is */
            }
            sb_addn(b, s, strlen(s) > max ? max : strlen(s));
            return;
        }
    }
    for (int i = 0; i < ti->n && b->len < max; i++) {
        const jv_t *v = ti->items[i];
        if (!v) continue;
        if (v->type == JV_STR) {
            if (b->len) sb_adds(b, " ");
            sb_addf(b, "%s=%s", ti->keys[i], v->str);
        } else if (v->type == JV_NUM) {
            if (b->len) sb_adds(b, " ");
            sb_addf(b, "%s=%g", ti->keys[i], v->num);
        }
    }
    if (b->len > max) b->len = max, b->s[max] = 0;
}

static void parse_pending(const jv_t *p, pending_t *dst) {
    memset(dst, 0, sizeof *dst);
    dst->id = (int)jv_num(p, "id", 0);
    str_copy(dst->task_id, sizeof dst->task_id, jv_str(p, "task_id", ""));
    str_copy(dst->agent, sizeof dst->agent, jv_str(p, "agent_name", "agent"));
    str_copy(dst->tool, sizeof dst->tool, jv_str(p, "tool_name", "tool"));
    str_copy(dst->reason, sizeof dst->reason, jv_str(p, "reason", ""));
    sb_t b;
    sb_init(&b);
    flatten_tool_input(jv_get(p, "tool_input"), &b, 220);
    str_copy(dst->command, sizeof dst->command, sb_str(&b));
    sb_free(&b);
    const jv_t *url = jv_get(jv_get(p, "tool_input"), "url");
    if (url && url->type == JV_STR) str_copy(dst->target, sizeof dst->target, url->str);
    else if (!strncmp(dst->command, "curl", 4) || strstr(dst->command, "http")) extract_target(dst->command, dst->target, sizeof dst->target);
    const jv_t *risk = jv_get(p, "risk");
    str_copy(dst->risk, sizeof dst->risk, jv_str(risk, "level", "medium"));
    dst->risk_score = (int)jv_num(risk, "score", 0);
    char ts[24];
    ts_time_part(jv_str(p, "created_at", ""), ts, sizeof ts);
    str_copy(dst->created, sizeof dst->created, ts);
    str_copy(dst->task_name, sizeof dst->task_name, dst->task_id);
}

static void parse_finding(const jv_t *f, finding_t *dst) {
    memset(dst, 0, sizeof *dst);
    str_copy(dst->id, sizeof dst->id, jv_str(f, "id", ""));
    const char *nm = jv_str(f, "name", NULL);
    if (!nm || !*nm) nm = jv_str(f, "summary", "");
    str_copy(dst->name, sizeof dst->name, nm);
    str_copy(dst->vulnclass, sizeof dst->vulnclass, jv_str(f, "vulnclass", ""));
    str_copy(dst->severity, sizeof dst->severity, jv_str(f, "severity", "low"));
    str_copy(dst->status, sizeof dst->status, jv_str(f, "status", ""));
    const jv_t *assets = jv_get(f, "assets");
    if (assets && assets->type == JV_ARR && assets->n > 0) {
        const jv_t *a = assets->items[0];
        const char *lbl = jv_str(a, "label", NULL);
        if (!lbl || !*lbl) lbl = jv_str(a, "value", NULL);
        if (lbl) str_copy(dst->target, sizeof dst->target, lbl);
    }
    char ts[24];
    ts_time_part(jv_str(f, "ts", ""), ts, sizeof ts);
    str_copy(dst->ts, sizeof dst->ts, ts);
}

static void parse_activity(const jv_t *a, feed_t *dst) {
    memset(dst, 0, sizeof *dst);
    dst->seq = (long long)jv_num(a, "seq", 0);
    str_copy(dst->worker, sizeof dst->worker, jv_str(a, "worker", ""));
    str_copy(dst->kind, sizeof dst->kind, jv_str(a, "kind", ""));
    const char *sum = jv_str(a, "summary", "");
    str_copy(dst->summary, sizeof dst->summary, sum);
    dst->is_error = jv_bool(a, "is_error", 0);
    char ts[24];
    ts_time_part(jv_str(a, "ts", ""), ts, sizeof ts);
    str_copy(dst->time, sizeof dst->time, ts);
}

/* ================= jobs ================= */

static void focus_task(char *out, size_t n) {
    pthread_mutex_lock(&g_st.mu);
    str_copy(out, n, g_focus);
    pthread_mutex_unlock(&g_st.mu);
}

/* returns response string buffer holding data (caller must not free) via out */
static int call_json(const char *method, const char *path, const char *body, sb_t *out, int *status) {
    int rc = http_call(method, path, body, out, status);
    if (rc != NET_ERR_NONE) {
        pthread_mutex_lock(&g_st.mu);
        note_err(rc, rc == NET_ERR_CONNECT ? "无法连接主机" : rc == NET_ERR_TLS ? "TLS 握手失败" : rc == NET_ERR_TIMEOUT ? "请求超时" : "网络错误");
        pthread_mutex_unlock(&g_st.mu);
        return rc;
    }
    return 0;
}

static void do_login(const char *user, const char *pass) {
    sb_t body, resp;
    sb_init(&body); sb_init(&resp);
    sb_adds(&body, "{\"username\":\"");
    json_escape(&body, user);
    sb_adds(&body, "\",\"password\":\"");
    json_escape(&body, pass);
    sb_adds(&body, "\"}");
    int status = 0;
    int rc = http_call("POST", "/api/auth/login", sb_str(&body), &resp, &status);
    pthread_mutex_lock(&g_st.mu);
    if (rc == NET_ERR_NONE && status == 200) {
        jv_t *j = jv_parse(sb_str(&resp));
        const char *tok = jv_str(j, "token", NULL);
        if (tok && *tok) {
            str_copy(g_st.token, sizeof g_st.token, tok);
            str_copy(g_st.user, sizeof g_st.user, user);
            g_st.logged_in = 1;
            g_login_state = 2;
            note_ok();
        } else {
            g_login_state = -1;
            str_copy(g_st.last_err_msg, sizeof g_st.last_err_msg, "登录响应无 token");
        }
        jv_free(j);
    } else {
        g_login_state = -1;
        if (status == 401 || status == 403) str_copy(g_st.last_err_msg, sizeof g_st.last_err_msg, "用户名或密码错误");
        else if (status == 429) str_copy(g_st.last_err_msg, sizeof g_st.last_err_msg, "登录尝试过多，请稍后再试");
        else if (rc != NET_ERR_NONE) str_copy(g_st.last_err_msg, sizeof g_st.last_err_msg, rc == NET_ERR_CONNECT ? "无法连接主机" : rc == NET_ERR_TLS ? "TLS 握手失败" : "网络错误");
        else str_copy(g_st.last_err_msg, sizeof g_st.last_err_msg, "登录失败");
        g_st.last_err = rc ? rc : status;
        g_st.gen++;
    }
    pthread_mutex_unlock(&g_st.mu);
    sb_free(&body); sb_free(&resp);
}

static void do_init_status(void) {
    sb_t resp; sb_init(&resp);
    int status = 0;
    if (http_call("GET", "/api/auth/status", NULL, &resp, &status) == 0) {
        jv_t *j = jv_parse(sb_str(&resp));
        if (jv_get(j, "initialized")) {
            pthread_mutex_lock(&g_st.mu);
            g_st.last_err_msg[0] = 0;
            g_st.gen++;
            pthread_mutex_unlock(&g_st.mu);
        }
        jv_free(j);
    }
    sb_free(&resp);
}

static void do_health(void) {
    sb_t resp; sb_init(&resp);
    int status = 0;
    int rc = call_json("GET", "/api/health", NULL, &resp, &status);
    if (rc == 0 && status == 200) {
        jv_t *j = jv_parse(sb_str(&resp));
        pthread_mutex_lock(&g_st.mu);
        g_st.health_ok = jv_bool(j, "ok", 1);
        str_copy(g_st.version, sizeof g_st.version, jv_str(j, "version", ""));
        const jv_t *iso = jv_get(j, "isolation");
        str_copy(g_st.isolation, sizeof g_st.isolation, jv_str(iso, "mode", ""));
        note_ok();
        pthread_mutex_unlock(&g_st.mu);
        jv_free(j);
    } else if (rc == 0) {
        pthread_mutex_lock(&g_st.mu);
        g_st.health_ok = 0;
        note_err(status, "健康检查失败");
        pthread_mutex_unlock(&g_st.mu);
    }
    sb_free(&resp);
}

static void do_tasks(void) {
    sb_t resp; sb_init(&resp);
    int status = 0;
    int rc = call_json("GET", "/api/tasks", NULL, &resp, &status);
    if (rc == 0 && status == 200) {
        jv_t *j = jv_parse(sb_str(&resp));
        const jv_t *arr = jv_get(j, "tasks");
        pthread_mutex_lock(&g_st.mu);
        g_st.ntasks = 0;
        int n = jv_len(arr);
        for (int i = 0; i < n && g_st.ntasks < MAX_TASKS; i++) {
            const jv_t *t = jv_at(arr, i);
            if (!t) continue;
            parse_task(t, &g_st.tasks[g_st.ntasks++]);
        }
        const char *act = jv_str(j, "active", "");
        if (act && *act) str_copy(g_st.active_id, sizeof g_st.active_id, act);
        /* pick focus */
        int found = 0;
        char old_focus[48];
        str_copy(old_focus, sizeof old_focus, g_focus);
        if (g_focus[0]) {
            for (int i = 0; i < g_st.ntasks; i++) if (!strcmp(g_st.tasks[i].id, g_focus)) { found = 1; break; }
        }
        if (!found) {
            g_focus[0] = 0;
            for (int i = 0; i < g_st.ntasks; i++) {
                if (!strcmp(g_st.tasks[i].status, "running")) { str_copy(g_focus, sizeof g_focus, g_st.tasks[i].id); break; }
            }
            if (!g_focus[0] && g_st.ntasks > 0) str_copy(g_focus, sizeof g_focus, g_st.tasks[0].id);
        }
        int focus_changed = strcmp(old_focus, g_focus) != 0;
        note_ok();
        pthread_mutex_unlock(&g_st.mu);
        jv_free(j);
        if (focus_changed) {
            char fid[48]; focus_task(fid, sizeof fid);
            if (fid[0]) { api_req_findings(fid); api_req_coverage(fid); api_req_activity(fid, -1); }
        }
    } else if (rc == 0) {
        pthread_mutex_lock(&g_st.mu); note_err(status, "任务列表获取失败"); pthread_mutex_unlock(&g_st.mu);
    }
    sb_free(&resp);
}

static void do_pending(void) {
    sb_t resp; sb_init(&resp);
    int status = 0;
    int rc = call_json("GET", "/api/intercept/pending", NULL, &resp, &status);
    if (rc == 0 && status == 200) {
        jv_t *j = jv_parse(sb_str(&resp));
        const jv_t *arr = jv_get(j, "pending");
        pthread_mutex_lock(&g_st.mu);
        g_st.npending = 0;
        int n = jv_len(arr);
        for (int i = 0; i < n && g_st.npending < MAX_PENDING; i++) {
            const jv_t *p = jv_at(arr, i);
            if (!p) continue;
            pending_t *pd = &g_st.pending[g_st.npending++];
            parse_pending(p, pd);
            for (int k = 0; k < g_st.ntasks; k++) {
                if (!strcmp(g_st.tasks[k].id, pd->task_id)) { str_copy(pd->task_name, sizeof pd->task_name, g_st.tasks[k].name); break; }
            }
        }
        note_ok();
        pthread_mutex_unlock(&g_st.mu);
        jv_free(j);
    } else if (rc == 0) {
        pthread_mutex_lock(&g_st.mu); note_err(status, "审批队列获取失败"); pthread_mutex_unlock(&g_st.mu);
    }
    sb_free(&resp);
}

static void do_activity(const char *task_id, long long since) {
    char path[256];
    if (since < 0) snprintf(path, sizeof path, "/api/exploration/activity?task=%s&limit=40", task_id);
    else snprintf(path, sizeof path, "/api/exploration/activity?task=%s&since=%lld&limit=50", task_id, since);
    sb_t resp; sb_init(&resp);
    int status = 0;
    int rc = call_json("GET", path, NULL, &resp, &status);
    if (rc == 0 && status == 200) {
        jv_t *j = jv_parse(sb_str(&resp));
        const jv_t *items = jv_get(j, "items");
        int n = jv_len(items);
        pthread_mutex_lock(&g_st.mu);
        if (strcmp(g_focus, task_id) == 0) {
            if (since < 0) {
                g_st.nfeed = 0;
                g_st.cursor = 0;
            }
            int added = 0;
            for (int i = 0; i < n; i++) {
                feed_t f;
                parse_activity(jv_at(items, i), &f);
                if (f.seq) g_st.cursor = f.seq;
                if (g_st.nfeed >= MAX_FEED) {
                    memmove(&g_st.feed[0], &g_st.feed[1], sizeof(feed_t) * (MAX_FEED - 1));
                    g_st.nfeed = MAX_FEED - 1;
                }
                g_st.feed[g_st.nfeed++] = f;
                added++;
            }
            if (added) pulse_add(added);
            const jv_t *c = jv_get(j, "cursor");
            if (c && c->type == JV_NUM && (long long)c->num > g_st.cursor) g_st.cursor = (long long)c->num;
            note_ok();
        }
        pthread_mutex_unlock(&g_st.mu);
        jv_free(j);
    } else if (rc == 0) {
        pthread_mutex_lock(&g_st.mu); note_err(status, "活动流获取失败"); pthread_mutex_unlock(&g_st.mu);
    }
    sb_free(&resp);
}

static void do_findings(const char *task_id) {
    char path[256];
    if (task_id && *task_id) snprintf(path, sizeof path, "/api/exploration/findings?task=%s&limit=50", task_id);
    else snprintf(path, sizeof path, "/api/exploration/findings?limit=50");
    sb_t resp; sb_init(&resp);
    int status = 0;
    int rc = call_json("GET", path, NULL, &resp, &status);
    if (rc == 0 && status == 200) {
        jv_t *j = jv_parse(sb_str(&resp));
        const jv_t *arr = j;
        if (j && j->type == JV_OBJ) arr = jv_get(j, "items");
        if (!arr) arr = jv_get(j, "findings");
        int n = jv_len(arr);
        pthread_mutex_lock(&g_st.mu);
        g_st.nfindings = 0;
        for (int i = 0; i < n && g_st.nfindings < MAX_FINDINGS; i++) {
            parse_finding(jv_at(arr, i), &g_st.findings[g_st.nfindings++]);
        }
        note_ok();
        pthread_mutex_unlock(&g_st.mu);
        jv_free(j);
    } else if (rc == 0) {
        pthread_mutex_lock(&g_st.mu); note_err(status, "发现列表获取失败"); pthread_mutex_unlock(&g_st.mu);
    }
    sb_free(&resp);
}

static void do_stats(void) {
    sb_t resp; sb_init(&resp);
    int status = 0;
    int rc = call_json("GET", "/api/exploration/findings/stats", NULL, &resp, &status);
    if (rc == 0 && status == 200) {
        jv_t *j = jv_parse(sb_str(&resp));
        pthread_mutex_lock(&g_st.mu);
        g_st.st_total = (int)jv_num(j, "total", 0);
        g_st.st_crit = (int)jv_num(j, "critical", 0);
        g_st.st_high = (int)jv_num(j, "high", 0);
        g_st.st_med = (int)jv_num(j, "medium", 0);
        g_st.st_low = (int)jv_num(j, "low", 0);
        note_ok();
        pthread_mutex_unlock(&g_st.mu);
        jv_free(j);
    } else if (rc == 0) {
        pthread_mutex_lock(&g_st.mu); note_err(status, "统计获取失败"); pthread_mutex_unlock(&g_st.mu);
    }
    sb_free(&resp);
}

static void do_coverage(const char *task_id) {
    char path[128];
    snprintf(path, sizeof path, "/api/tasks/%s/coverage", task_id);
    sb_t resp; sb_init(&resp);
    int status = 0;
    int rc = call_json("GET", path, NULL, &resp, &status);
    if (rc == 0 && status == 200) {
        jv_t *j = jv_parse(sb_str(&resp));
        pthread_mutex_lock(&g_st.mu);
        if (!strcmp(g_focus, task_id)) {
            g_st.cov_enabled = jv_bool(j, "enabled", 0);
            const jv_t *pct = jv_get(j, "pct");
            if (pct && pct->type == JV_NUM) g_st.cov_pct = pct->num;
            else g_st.cov_pct = -1;
            g_st.cov_tested = (int)jv_num(j, "tested", 0);
            g_st.cov_denom = (int)jv_num(j, "denominator", 0);
            g_st.cov_gaps = jv_len(jv_get(j, "gaps"));
            g_st.cov_loaded = 1;
            note_ok();
        }
        pthread_mutex_unlock(&g_st.mu);
        jv_free(j);
    } else if (rc == 0) {
        pthread_mutex_lock(&g_st.mu); note_err(status, "覆盖率获取失败"); pthread_mutex_unlock(&g_st.mu);
    }
    sb_free(&resp);
}

static void do_posture(void) {
    sb_t resp; sb_init(&resp);
    int status = 0;
    int rc = call_json("GET", "/api/target-gate/posture", NULL, &resp, &status);
    if (rc == 0 && status == 200) {
        jv_t *j = jv_parse(sb_str(&resp));
        pthread_mutex_lock(&g_st.mu);
        g_st.posture_ungated = (int)jv_num(j, "ungated_unfinished_tasks", 0);
        g_st.posture_loaded = 1;
        note_ok();
        pthread_mutex_unlock(&g_st.mu);
        jv_free(j);
    }
    sb_free(&resp);
}

static const char *status_err(int status) {
    switch (status) {
        case 400: return "请求无效 (400)";
        case 401: return "未授权 (401)";
        case 403: return "被拒绝 (403)";
        case 404: return "未找到 (404)";
        case 409: return "状态冲突 (409)";
        case 500: return "服务端错误 (500)";
        default: return "操作失败";
    }
}

static void do_command(job_t *jb) {
    sb_t body, resp;
    sb_init(&body); sb_init(&resp);
    char path[256];
    const char *method = "POST";
    int status = 0;
    int rc = 0;
    switch (jb->type) {
        case JOB_DECIDE:
            snprintf(path, sizeof path, "/api/intercept/pending/%d/decide", jb->n);
            sb_addf(&body, "{\"decision\":\"%s\"}", jb->s[0] ? jb->s : "allowed");
            rc = http_call(method, path, sb_str(&body), &resp, &status);
            break;
        case JOB_ALWAYS:
            snprintf(path, sizeof path, "/api/intercept/pending/%d/always-allow", jb->n);
            rc = http_call(method, path, NULL, &resp, &status);
            break;
        case JOB_CONTROL:
            snprintf(path, sizeof path, "/api/tasks/%s/control", jb->id2);
            sb_addf(&body, "{\"action\":\"%s\"}", jb->s);
            rc = http_call(method, path, sb_str(&body), &resp, &status);
            break;
        case JOB_TURBO:
            snprintf(path, sizeof path, "/api/tasks/%s", jb->id2);
            sb_addf(&body, "{\"turbo\":%s}", jb->n ? "true" : "false");
            rc = http_call("PATCH", path, sb_str(&body), &resp, &status);
            break;
        case JOB_EXTEND:
            snprintf(path, sizeof path, "/api/tasks/%s/extend", jb->id2);
            sb_addf(&body, "{\"seconds\":%d}", jb->n);
            rc = http_call(method, path, sb_str(&body), &resp, &status);
            break;
        case JOB_CHAT:
            snprintf(path, sizeof path, "/api/chat?task=%s", jb->id2);
            sb_adds(&body, "{\"message\":\"");
            json_escape(&body, jb->s);
            sb_adds(&body, "\"}");
            rc = http_call(method, path, sb_str(&body), &resp, &status);
            break;
        case JOB_RETEST:
            snprintf(path, sizeof path, "/api/exploration/findings/%s/retests", jb->id2);
            sb_adds(&body, "{\"notes\":\"Requested from VIGIL\"}");
            rc = http_call(method, path, sb_str(&body), &resp, &status);
            break;
        default: break;
    }
    pthread_mutex_lock(&g_st.mu);
    if (rc != 0) {
        note_err(rc, rc == NET_ERR_CONNECT ? "无法连接主机" : "网络错误");
        if (jb->type == JOB_DECIDE || jb->type == JOB_ALWAYS) str_copy(g_st.last_err_msg, sizeof g_st.last_err_msg, "决定未送达 · 请重试");
    } else if (status >= 200 && status < 300) {
        note_ok();
    } else {
        note_err(status, status_err(status));
    }
    pthread_mutex_unlock(&g_st.mu);
    sb_free(&body); sb_free(&resp);
}

static void process(job_t *jb) {
    switch (jb->type) {
        case JOB_LOGIN: do_login(jb->s, jb->id); break;
        case JOB_INITSTATUS: do_init_status(); break;
        case JOB_HEALTH: do_health(); break;
        case JOB_TASKS: do_tasks(); break;
        case JOB_PENDING: do_pending(); break;
        case JOB_ACTIVITY: do_activity(jb->id, (long long)jb->n); break;
        case JOB_ACTIVITY_HIST: do_activity(jb->id, -1); break;
        case JOB_FINDINGS: do_findings(jb->id); break;
        case JOB_STATS: do_stats(); break;
        case JOB_COVERAGE: do_coverage(jb->id); break;
        case JOB_POSTURE: do_posture(); break;
        case JOB_DECIDE: case JOB_ALWAYS: case JOB_CONTROL: case JOB_TURBO: case JOB_EXTEND: case JOB_CHAT: case JOB_RETEST:
            do_command(jb);
            break;
        default: break;
    }
}

static void *worker_main(void *arg) {
    (void)arg;
    for (;;) {
        job_t jb;
        pthread_mutex_lock(&q_mu);
        while (q_cnt == 0 && !g_quit) pthread_cond_wait(&q_cv, &q_mu);
        if (g_quit) { pthread_mutex_unlock(&q_mu); break; }
        jb = g_q[q_head];
        q_head = (q_head + 1) % (int)(sizeof g_q / sizeof g_q[0]);
        q_cnt--;
        pthread_mutex_unlock(&q_mu);
        process(&jb);
        pthread_mutex_lock(&q_mu);
        if (jb.type < JOB_COUNT) g_inflight[jb.type] = 0;
        pthread_mutex_unlock(&q_mu);
    }
    return NULL;
}

/* ================= public API ================= */

void api_init(const char *token, const char *user) {
    memset(&g_st, 0, sizeof g_st);
    pthread_mutex_init(&g_st.mu, NULL);
    if (token && *token) {
        str_copy(g_st.token, sizeof g_st.token, token);
        str_copy(g_st.user, sizeof g_st.user, user ? user : "");
        g_st.logged_in = 1;
    }
    g_demo = !strcmp(net_host_url(), "demo");
    if (g_demo) {
        api_demo_init();
        return;
    }
    g_started = 1;
    pthread_create(&g_worker, NULL, worker_main, NULL);
}

void api_shutdown(void) {
    if (!g_started) return;
    pthread_mutex_lock(&q_mu);
    g_quit = 1;
    pthread_cond_broadcast(&q_cv);
    pthread_mutex_unlock(&q_mu);
    pthread_join(g_worker, NULL);
    g_started = 0;
}

void api_login(const char *user, const char *pass) {
    pthread_mutex_lock(&g_st.mu);
    g_login_state = 1;
    g_st.last_err_msg[0] = 0;
    g_st.gen++;
    pthread_mutex_unlock(&g_st.mu);
    job_t jb;
    memset(&jb, 0, sizeof jb);
    jb.type = JOB_LOGIN;
    str_copy(jb.id, sizeof jb.id, pass);
    str_copy(jb.s, sizeof jb.s, user);
    enqueue(&jb);
}

int api_login_pending(void) {
    pthread_mutex_lock(&g_st.mu);
    int p = g_login_state == 1;
    pthread_mutex_unlock(&g_st.mu);
    return p;
}

int api_login_result(void) {
    pthread_mutex_lock(&g_st.mu);
    int r = g_login_state;
    pthread_mutex_unlock(&g_st.mu);
    return r == 2 ? 1 : (r < 0 ? -1 : (r == 1 ? 2 : 0));
}

void api_init_status(void) {
    job_t jb; memset(&jb, 0, sizeof jb); jb.type = JOB_INITSTATUS; enqueue(&jb);
}

int api_focus_index(void) {
    for (int i = 0; i < g_st.ntasks; i++) {
        if (!strcmp(g_st.tasks[i].id, g_focus)) return i;
    }
    return -1;
}

void api_focus_id(char *out, size_t n) {
    str_copy(out, n, g_focus);
}

void api_set_focus(const char *id) {
    pthread_mutex_lock(&g_st.mu);
    str_copy(g_focus, sizeof g_focus, id);
    if (!g_demo) {
        g_st.nfeed = 0;
        g_st.cursor = 0;
        g_st.cov_loaded = 0;
    }
    g_st.gen++;
    pthread_mutex_unlock(&g_st.mu);
    api_req_findings(id);
    api_req_coverage(id);
    api_req_activity(id, -1);
}

void api_req_health(void) { job_t j; memset(&j, 0, sizeof j); j.type = JOB_HEALTH; enqueue_dedup(&j); }
void api_req_tasks(void) { job_t j; memset(&j, 0, sizeof j); j.type = JOB_TASKS; enqueue_dedup(&j); }
void api_req_pending(void) { job_t j; memset(&j, 0, sizeof j); j.type = JOB_PENDING; enqueue_dedup(&j); }
void api_req_stats(void) { job_t j; memset(&j, 0, sizeof j); j.type = JOB_STATS; enqueue_dedup(&j); }
void api_req_posture(void) { job_t j; memset(&j, 0, sizeof j); j.type = JOB_POSTURE; enqueue_dedup(&j); }

void api_req_activity(const char *task_id, long long since) {
    if (!task_id || !*task_id) return;
    job_t j; memset(&j, 0, sizeof j);
    j.type = JOB_ACTIVITY;
    str_copy(j.id, sizeof j.id, task_id);
    if (since < 0) {
        long long cur;
        pthread_mutex_lock(&g_st.mu); cur = g_st.cursor ? g_st.cursor : -1; pthread_mutex_unlock(&g_st.mu);
        j.n = (int)cur;
    } else j.n = (int)since;
    enqueue_dedup(&j);
}

void api_req_activity_history(const char *task_id) {
    if (!task_id || !*task_id) return;
    job_t j; memset(&j, 0, sizeof j);
    j.type = JOB_ACTIVITY;
    str_copy(j.id, sizeof j.id, task_id);
    j.n = -1;
    enqueue_dedup(&j);
}

void api_req_findings(const char *task_id) {
    job_t j; memset(&j, 0, sizeof j);
    j.type = JOB_FINDINGS;
    if (task_id) str_copy(j.id, sizeof j.id, task_id);
    enqueue_dedup(&j);
}

void api_req_coverage(const char *task_id) {
    if (!task_id || !*task_id) return;
    job_t j; memset(&j, 0, sizeof j);
    j.type = JOB_COVERAGE;
    str_copy(j.id, sizeof j.id, task_id);
    enqueue_dedup(&j);
}

void api_decide(int pending_id, const char *decision, const char *task_id) {
    (void)task_id;
    job_t j; memset(&j, 0, sizeof j);
    j.type = JOB_DECIDE; j.n = pending_id;
    str_copy(j.s, sizeof j.s, decision);
    enqueue(&j);
}

void api_always(int pending_id, const char *task_id) {
    (void)task_id;
    job_t j; memset(&j, 0, sizeof j);
    j.type = JOB_ALWAYS; j.n = pending_id;
    enqueue(&j);
}

void api_control(const char *task_id, const char *action) {
    job_t j; memset(&j, 0, sizeof j);
    j.type = JOB_CONTROL;
    str_copy(j.id2, sizeof j.id2, task_id);
    str_copy(j.s, sizeof j.s, action);
    enqueue(&j);
}

void api_set_turbo(const char *task_id, int on) {
    job_t j; memset(&j, 0, sizeof j);
    j.type = JOB_TURBO;
    str_copy(j.id2, sizeof j.id2, task_id);
    j.n = on;
    enqueue(&j);
}

void api_extend(const char *task_id, int seconds) {
    job_t j; memset(&j, 0, sizeof j);
    j.type = JOB_EXTEND;
    str_copy(j.id2, sizeof j.id2, task_id);
    j.n = seconds;
    enqueue(&j);
}

void api_chat(const char *task_id, const char *msg) {
    job_t j; memset(&j, 0, sizeof j);
    j.type = JOB_CHAT;
    str_copy(j.id2, sizeof j.id2, task_id);
    str_copy(j.s, sizeof j.s, msg);
    enqueue(&j);
}

void api_retest(const char *finding_id) {
    job_t j; memset(&j, 0, sizeof j);
    j.type = JOB_RETEST;
    str_copy(j.id2, sizeof j.id2, finding_id);
    enqueue(&j);
}

void api_set_token_mem(const char *token, const char *user) {
    pthread_mutex_lock(&g_st.mu);
    if (token) str_copy(g_st.token, sizeof g_st.token, token);
    if (user) str_copy(g_st.user, sizeof g_st.user, user);
    if (token && *token) g_st.logged_in = 1;
    g_st.gen++;
    pthread_mutex_unlock(&g_st.mu);
}

/* ================= demo mode ================= */

static const char *DEMO_FEED_KINDS[] = {
    "tool_use", "tool_result", "thinking", "text", "intent", "tool_use", "result", "tool_result"
};
static const char *DEMO_FEED_TEXT[] = {
    "GET /api/cart · cookies: session, cart_id",
    "200 OK · 1,482 bytes · 12 ms",
    "Analyzing cart mutation parameters for IDOR",
    "Cart endpoint accepts quantity=-1 — testing coupon stacking",
    "Intent: probe checkout price trust boundary",
    "POST /api/checkout · {\"coupon\":\"SAVE10\"}",
    "Order created at discounted total: $0.00",
    "200 OK · order_id=8842 · 19 ms"
};

void api_demo_init(void) {
    pthread_mutex_lock(&g_st.mu);
    g_demo_connected = 1;
    g_st.logged_in = 1;
    str_copy(g_st.user, sizeof g_st.user, "analyst");
    g_st.health_ok = 1;
    str_copy(g_st.version, sizeof g_st.version, "0.9.4-demo");
    str_copy(g_st.isolation, sizeof g_st.isolation, "isolated");
    g_st.ntasks = 4;
    task_t *t = &g_st.tasks[0];
    str_copy(t->id, sizeof t->id, "12"); str_copy(t->name, sizeof t->name, "Acme Storefront");
    str_copy(t->status, sizeof t->status, "running"); t->turbo = 1; t->target_gate = 1;
    t->f_crit = 1; t->f_high = 2; t->f_med = 2; t->f_low = 1; t->has_findings = 1;
    t->goals_total = 8; t->goals_met = 5;
    t = &g_st.tasks[1];
    str_copy(t->id, sizeof t->id, "11"); str_copy(t->name, sizeof t->name, "Billing API");
    str_copy(t->status, sizeof t->status, "running"); t->paused = 1;
    t->f_crit = 0; t->f_high = 1; t->f_med = 1; t->f_low = 0; t->has_findings = 1;
    t->goals_total = 5; t->goals_met = 2;
    t = &g_st.tasks[2];
    str_copy(t->id, sizeof t->id, "9"); str_copy(t->name, sizeof t->name, "Legacy VPN Gateway");
    str_copy(t->status, sizeof t->status, "done");
    t->f_crit = 0; t->f_high = 1; t->f_med = 0; t->f_low = 2; t->has_findings = 1;
    t->goals_total = 4; t->goals_met = 4;
    t = &g_st.tasks[3];
    str_copy(t->id, sizeof t->id, "7"); str_copy(t->name, sizeof t->name, "Staging vHost");
    str_copy(t->status, sizeof t->status, "paused");
    t->has_findings = 1; t->f_med = 1;
    str_copy(g_st.active_id, sizeof g_st.active_id, "12");
    str_copy(g_focus, sizeof g_focus, "12");
    g_st.npending = 3;
    pending_t *p = &g_st.pending[0];
    p->id = 101;
    str_copy(p->task_id, sizeof p->task_id, "12"); str_copy(p->task_name, sizeof p->task_name, "Acme Storefront");
    str_copy(p->agent, sizeof p->agent, "worker-1"); str_copy(p->tool, sizeof p->tool, "bash");
    str_copy(p->command, sizeof p->command, "curl -s -X POST https://shop.acme.test/api/checkout -d '{coupon:SAVE10,qty:-1}'");
    str_copy(p->target, sizeof p->target, "shop.acme.test");
    str_copy(p->reason, sizeof p->reason, "Outbound HTTP request to target with mutated body (price tampering probe).");
    str_copy(p->risk, sizeof p->risk, "high"); p->risk_score = 78;
    str_copy(p->created, sizeof p->created, "14:22:18");
    p = &g_st.pending[1];
    p->id = 102;
    str_copy(p->task_id, sizeof p->task_id, "12"); str_copy(p->task_name, sizeof p->task_name, "Acme Storefront");
    str_copy(p->agent, sizeof p->agent, "worker-2"); str_copy(p->tool, sizeof p->tool, "http_request");
    str_copy(p->command, sizeof p->command, "POST https://shop.acme.test/api/coupons/grant");
    str_copy(p->target, sizeof p->target, "shop.acme.test");
    str_copy(p->reason, sizeof p->reason, "Privileged coupon grant endpoint; testing authorization bypass.");
    str_copy(p->risk, sizeof p->risk, "high"); p->risk_score = 86;
    str_copy(p->created, sizeof p->created, "14:23:05");
    p = &g_st.pending[2];
    p->id = 103;
    str_copy(p->task_id, sizeof p->task_id, "12"); str_copy(p->task_name, sizeof p->task_name, "Acme Storefront");
    str_copy(p->agent, sizeof p->agent, "worker-1"); str_copy(p->tool, sizeof p->tool, "bash");
    str_copy(p->command, sizeof p->command, "nmap -sV -p 80,443,8080 -T3 shop.acme.test");
    str_copy(p->target, sizeof p->target, "shop.acme.test");
    str_copy(p->reason, sizeof p->reason, "Service version discovery for staging host.");
    str_copy(p->risk, sizeof p->risk, "low"); p->risk_score = 34;
    str_copy(p->created, sizeof p->created, "14:19:40");

    g_st.nfindings = 6;
    const char *fid[] = { "f1", "f2", "f3", "f4", "f5", "f6" };
    const char *fnm[] = { "Negative quantity price tampering", "Coupon stacking on checkout", "IDOR on order invoice", "Reflected XSS in search", "Missing HSTS header", "Verbose error disclosure" };
    const char *fvuln[] = { "business_logic", "business_logic", "idor", "xss", "misconfig", "info_disclosure" };
    const char *fsev[] = { "critical", "high", "high", "medium", "low", "low" };
    const char *fst[] = { "pending", "accepted", "submitted", "pending", "pending", "submitted" };
    const char *ftgt[] = { "shop.acme.test/api/checkout", "shop.acme.test/api/checkout", "shop.acme.test/orders/8842", "shop.acme.test/search", "shop.acme.test", "shop.acme.test/api" };
    for (int i = 0; i < 6; i++) {
        str_copy(g_st.findings[i].id, sizeof g_st.findings[i].id, fid[i]);
        str_copy(g_st.findings[i].name, sizeof g_st.findings[i].name, fnm[i]);
        str_copy(g_st.findings[i].vulnclass, sizeof g_st.findings[i].vulnclass, fvuln[i]);
        str_copy(g_st.findings[i].severity, sizeof g_st.findings[i].severity, fsev[i]);
        str_copy(g_st.findings[i].status, sizeof g_st.findings[i].status, fst[i]);
        str_copy(g_st.findings[i].target, sizeof g_st.findings[i].target, ftgt[i]);
        snprintf(g_st.findings[i].ts, sizeof g_st.findings[i].ts, "14:%02d:%02d", 20 + i, 10 + i * 5);
    }
    g_st.st_total = 7; g_st.st_crit = 1; g_st.st_high = 2; g_st.st_med = 2; g_st.st_low = 2;
    g_st.cov_enabled = 1; g_st.cov_pct = 64.0; g_st.cov_tested = 32; g_st.cov_denom = 50;
    g_st.cov_gaps = 3; g_st.cov_loaded = 1;
    g_st.posture_ungated = 1; g_st.posture_loaded = 1;
    g_st.nfeed = 12;
    for (int i = 0; i < 12; i++) {
        feed_t *f = &g_st.feed[i];
        f->seq = i + 1;
        snprintf(f->time, sizeof f->time, "14:%02d:%02d", 18 + i / 4, 10 + i * 4);
        snprintf(f->worker, sizeof f->worker, "worker-%d", 1 + (i % 2));
        str_copy(f->kind, sizeof f->kind, DEMO_FEED_KINDS[i % 8]);
        str_copy(f->summary, sizeof f->summary, DEMO_FEED_TEXT[i % 8]);
        f->is_error = 0;
    }
    g_st.cursor = 12;
    /* populate pulse ring for last 60 seconds */
    memset(s_pulse, 0, sizeof s_pulse);
    memset(s_pulse_ts, 0, sizeof s_pulse_ts);
    long long now = (long long)time(NULL);
    for (int i = 0; i < MAX_PULSE; i++) {
        s_pulse[i] = (i % 7 < 2) ? 3 + (i % 3) : (i % 5 == 0 ? 1 : 0);
        s_pulse_ts[i] = now;
    }
    w_idx = MAX_PULSE;
    g_st.last_ok_ms = now_ms();
    g_st.gen++;
    pthread_mutex_unlock(&g_st.mu);
}

void api_demo_tick(void) {
    if (!g_demo) return;
    g_demo_secs++;
    pthread_mutex_lock(&g_st.mu);
    long long now = (long long)time(NULL);
    int idx = w_idx % MAX_PULSE;
    s_pulse[idx] = (g_demo_secs % 5 == 0) ? 4 : ((g_demo_secs % 2) ? 2 : 1);
    s_pulse_ts[idx] = now;
    w_idx++;
    if (g_demo_secs % 4 == 0 && g_st.nfeed > 0) {
        /* rotate the last feed entry's timestamp to look alive */
        g_st.feed[g_st.nfeed - 1].seq++;
    }
    if (g_demo_secs % 12 == 0 && g_st.nfeed > 0) {
        if (g_st.nfeed >= MAX_FEED) {
            memmove(&g_st.feed[0], &g_st.feed[1], sizeof(feed_t) * (MAX_FEED - 1));
            g_st.nfeed = MAX_FEED - 1;
        }
        feed_t *f = &g_st.feed[g_st.nfeed++];
        memset(f, 0, sizeof *f);
        int k = g_st.cursor % 8;
        f->seq = ++g_st.cursor;
        time_t tt = time(NULL);
        struct tm tmv;
        localtime_r(&tt, &tmv);
        snprintf(f->time, sizeof f->time, "%02d:%02d:%02d", tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
        snprintf(f->worker, sizeof f->worker, "worker-%d", 1 + k % 2);
        str_copy(f->kind, sizeof f->kind, DEMO_FEED_KINDS[k]);
        str_copy(f->summary, sizeof f->summary, DEMO_FEED_TEXT[k]);
    }
    if (g_demo_secs == 45) {
        /* simulate resolved pending item 103 */
        if (g_st.npending > 2) {
            memmove(&g_st.pending[2], &g_st.pending[3], 0);
            g_st.npending = 2;
        }
    }
    g_st.last_ok_ms = now_ms();
    g_st.gen++;
    pthread_mutex_unlock(&g_st.mu);
}