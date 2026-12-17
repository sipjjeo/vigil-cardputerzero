#ifndef VIGIL_API_H
#define VIGIL_API_H

#include <pthread.h>
#include <stdint.h>
#include "util.h"

#define MAX_TASKS 24
#define MAX_PENDING 16
#define MAX_FINDINGS 60
#define MAX_FEED 40
#define MAX_PULSE 60

typedef struct {
    char id[48];
    char name[96];
    char description[160];
    char status[16];
    char engine[24];
    int paused, turbo, target_gate, queued;
    int f_crit, f_high, f_med, f_low;
    int has_findings;
    long long created, last_activity;
    int goals_total, goals_met;
} task_t;

typedef struct {
    int id;
    char task_id[48];
    char task_name[64];
    char agent[40];
    char tool[40];
    char command[220];
    char target[96];
    char reason[128];
    char risk[12];
    int risk_score;
    char created[24];
} pending_t;

typedef struct {
    char id[48];
    char name[96];
    char vulnclass[48];
    char severity[12];
    char status[20];
    char target[96];
    char ts[24];
} finding_t;

typedef struct {
    long long seq;
    char time[12];
    char worker[24];
    char kind[16];
    char summary[160];
    int is_error;
} feed_t;

typedef struct {
    pthread_mutex_t mu;
    unsigned gen;               /* bumps whenever any data changed */
    /* auth / connectivity */
    int logged_in;
    char user[64];
    char token[1024];
    int health_ok;
    char version[32];
    char isolation[16];
    int last_err;               /* NET_ERR_* or HTTP code; 0 = ok */
    char last_err_msg[96];
    unsigned long long last_ok_ms;
    /* tasks */
    task_t tasks[MAX_TASKS];
    int ntasks;
    char active_id[48];
    /* pending */
    pending_t pending[MAX_PENDING];
    int npending;
    /* findings */
    finding_t findings[MAX_FINDINGS];
    int nfindings;
    int st_total, st_crit, st_high, st_med, st_low;
    /* activity (current focus task) */
    feed_t feed[MAX_FEED];
    int nfeed;
    long long cursor;
    int pulse[MAX_PULSE];       /* per-minute / per-bucket counts, ring */
    int pulse_head;
    /* coverage (current focus task) */
    int cov_enabled;
    double cov_pct;
    int cov_tested, cov_denom, cov_gaps;
    int cov_loaded;
    /* posture */
    int posture_ungated;
    int posture_loaded;
    /* detail */
    char detail_task[48];
} state_t;

extern state_t g_st;

/* lifecycle */
void api_init(const char *token, const char *user);
void api_shutdown(void);

/* login */
void api_login(const char *user, const char *pass);
void api_init_status(void);
int api_login_pending(void);
int api_login_result(void);  /* 0 none, 1 ok, -1 fail */

/* polling requests (deduped / no-op if in flight) */
void api_req_health(void);
void api_req_tasks(void);
void api_req_pending(void);
void api_req_activity(const char *task_id, long long since);
void api_req_activity_history(const char *task_id);
void api_req_findings(const char *task_id);
void api_req_stats(void);
void api_req_coverage(const char *task_id);
void api_req_posture(void);

/* commands */
void api_decide(int pending_id, const char *decision, const char *task_id);
void api_always(int pending_id, const char *task_id);
void api_control(const char *task_id, const char *action);
void api_set_turbo(const char *task_id, int on);
void api_extend(const char *task_id, int seconds);
void api_chat(const char *task_id, const char *msg);
void api_retest(const char *finding_id);

/* demo & helpers */
void api_demo_tick(void);
int api_is_demo(void);
void api_set_busy(int busy);
int api_busy(void);

/* lookup helpers (call with lock NOT held; copy out) */
void api_focus_task(char *id, size_t n);
unsigned long long now_ms(void);
void api_set_token_mem(const char *token, const char *user);
void api_set_focus(const char *task_id);
void api_pulse_reset(void);
int api_pulse_get(int age_secs);
void api_demo_init(void);
/* call with g_st.mu held */
int api_focus_index(void);
void api_focus_id(char *out, size_t n);

#endif