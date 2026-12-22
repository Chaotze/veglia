// app.h — 发布端应用层：配置、模式状态机、tick 调度、REST/WS 接口
#ifndef VEGLIA_APP_H
#define VEGLIA_APP_H

#include "catalog.h"
#include "gen.h"
#include "mqtt.h"
#include "sample.h"
#include <signal.h>

enum { MODE_IDLE = 0, MODE_SAMPLE, MODE_GENERATE };

#define MAX_METRICS 128
#define PREVIEW_N 120

typedef struct {
  double t, v;
} pt_t;

typedef struct {
  const metric_meta_t *meta;
  bool enabled;
  pattern_t pattern;
  gen_params_t params;
  gen_state_t state;
  uint32_t published;
  double last_value;
  double last_t;
  pt_t preview[PREVIEW_N];
  int preview_head, preview_count;
} metric_rt_t;

typedef struct {
  mqtt_cfg_t broker;
  char region[32], device[32];
  int tick_ms;
  bool running;
  int mode;
  struct {
    char dir[512];
    char error[256];
    bool loaded;
    int rows;
    double start_ts, end_ts;
    double speed;
    bool loop;
    double pos;  // 累积器（支持小数倍速）
    size_t index;
  } sample;
  struct {
    uint64_t seed;
  } generation;
} app_cfg_t;

extern app_cfg_t g_cfg;
extern metric_rt_t g_metrics[MAX_METRICS];
extern int g_metric_count;

void app_init(struct mg_mgr *mgr);
void app_set_enabled_metrics(const char *csv_ids);  // "temperature,humidity"
int app_active_metric_count(void);

// 模式控制
void app_start_generate(void);
void app_start_sample(char *err, size_t errlen);
void app_stop(void);
void app_restart_sample(void);
void app_publish_status(void);

// 每个事件循环调用
void app_tick(uint64_t now_ms);

// HTTP / WS
int app_start_http(const char *root, const char *port);
void app_http_event(struct mg_connection *c, int ev, void *ev_data);
void app_ws_broadcast(const char *msg, size_t len);

// JSON 构建
void app_catalog_json(buf_t *b);
void app_config_json(buf_t *b);
void app_status_json(buf_t *b, bool with_preview);

// 配置应用（返回 0 成功）
int app_apply_config(struct mg_str body, char *err, size_t errlen);
int app_apply_metrics(struct mg_str body, char *err, size_t errlen);
int app_control(struct mg_str body, char *err, size_t errlen);

extern volatile sig_atomic_t g_stop;

#endif
