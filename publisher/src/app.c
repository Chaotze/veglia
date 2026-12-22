// app.c — 发布端应用层实现
#include "app.h"
#include "embedded_web.h"
#include <ctype.h>
#include <math.h>
#include <unistd.h>

#define S(b, s) buf_append((b), (s), strlen(s))

app_cfg_t g_cfg;
metric_rt_t g_metrics[MAX_METRICS];
int g_metric_count = 0;
volatile sig_atomic_t g_stop = 0;

static struct mg_mgr *s_mgr = NULL;
static char g_root[512] = "";
static uint64_t g_start_ms = 0;
static uint64_t g_next_tick_ms = 0;
static uint64_t g_next_status_ms = 0;
static uint64_t g_next_ws_status_ms = 0;
static double g_gen_start_s = 0;  // 生成模式起点（墙钟）
static double g_gen_t = 0;        // 自起点起的秒数
static uint32_t g_seq = 0;
static double g_rate = 0;         // 消息速率 EMA（msg/s）

// ---------------------------------------------------------------- 工具
static const char *mode_str(void) {
  switch (g_cfg.mode) {
    case MODE_SAMPLE: return "sample";
    case MODE_GENERATE: return "generate";
    default: return "idle";
  }
}

static metric_rt_t *find_rt(const char *id) {
  for (int i = 0; i < g_metric_count; i++)
    if (strcmp(g_metrics[i].meta->id, id) == 0) return &g_metrics[i];
  return NULL;
}

int app_active_metric_count(void) {
  int n = 0;
  for (int i = 0; i < g_metric_count; i++)
    if (g_metrics[i].enabled) n++;
  return n;
}

static void preview_push(metric_rt_t *m, double t, double v) {
  m->preview[m->preview_head] = (pt_t){t, v};
  m->preview_head = (m->preview_head + 1) % PREVIEW_N;
  if (m->preview_count < PREVIEW_N) m->preview_count++;
  m->last_t = t;
  m->last_value = v;
}

static bool valid_ident(const char *s) {
  size_t n = strlen(s);
  if (n == 0 || n > 31) return false;
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    if (!(isalnum((unsigned char) c) || c == '_' || c == '-')) return false;
  }
  return true;
}

static double clampd(double v, double lo, double hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}

// ---------------------------------------------------------------- JSON 构建
static void params_json(buf_t *b, const gen_params_t *p) {
  S(b, "{");
  for (int k = 0; k < PK_COUNT; k++) {
    if (k) S(b, ",");
    json_escape_to(b, PARAMS[k].key);
    S(b, ":");
    fmt_num(b, p->v[k], 6);
  }
  S(b, "}");
}

static void metric_json(buf_t *b, const metric_meta_t *m) {
  S(b, "{\"id\":");
  json_escape_to(b, m->id);
  S(b, ",\"label\":");
  json_escape_to(b, m->label);
  S(b, ",\"unit\":");
  json_escape_to(b, m->unit);
  S(b, ",\"cat\":");
  json_escape_to(b, m->cat);
  buf_printf(b, ",\"type\":\"%s\",\"min\":", vtype_id(m->type));
  fmt_num(b, m->min, 6);
  S(b, ",\"max\":");
  fmt_num(b, m->max, 6);
  buf_printf(b, ",\"dec\":%d,\"default_pattern\":\"%s\",\"defaults\":", m->dec, pattern_id(m->def_pattern));
  gen_params_t dp;
  gen_params_from_meta(m, &dp);
  params_json(b, &dp);
  S(b, ",\"ranges\":{");
  for (int k = 0; k < PK_COUNT; k++) {
    if (k) S(b, ",");
    double lo, hi;
    param_range(m, (param_key_t) k, &lo, &hi);
    json_escape_to(b, PARAMS[k].key);
    S(b, ":[");
    fmt_num(b, lo, 6);
    S(b, ",");
    fmt_num(b, hi, 6);
    S(b, "]");
  }
  S(b, "}}");
}

void app_catalog_json(buf_t *b) {
  buf_reset(b);
  S(b, "{\"schema\":1,\"version\":\"" VEGLIA_VERSION "\",\"categories\":[");
  for (size_t c = 0; c < CATEGORY_COUNT; c++) {
    if (c) S(b, ",");
    S(b, "{\"id\":");
    json_escape_to(b, CATEGORY_IDS[c]);
    S(b, ",\"label\":");
    json_escape_to(b, CATEGORY_LABELS[c]);
    S(b, ",\"metrics\":[");
    bool first = true;
    for (size_t i = 0; i < METRIC_COUNT; i++) {
      if (strcmp(METRICS[i].cat, CATEGORY_IDS[c]) != 0) continue;
      if (!first) S(b, ",");
      first = false;
      metric_json(b, &METRICS[i]);
    }
    S(b, "]}");
  }
  S(b, "],\"patterns\":[");
  for (int i = 0; i < PAT_COUNT; i++) {
    if (i) S(b, ",");
    S(b, "{\"id\":");
    json_escape_to(b, PATTERNS[i].id);
    S(b, ",\"label\":");
    json_escape_to(b, PATTERNS[i].label);
    S(b, ",\"desc\":");
    json_escape_to(b, PATTERNS[i].desc);
    S(b, ",\"params\":[");
    bool first = true;
    for (int k = 0; k < PK_COUNT; k++) {
      if (!(PATTERNS[i].mask & (1u << k))) continue;
      if (!first) S(b, ",");
      first = false;
      json_escape_to(b, PARAMS[k].key);
    }
    S(b, "]}");
  }
  S(b, "],\"params\":[");
  for (int k = 0; k < PK_COUNT; k++) {
    if (k) S(b, ",");
    S(b, "{\"key\":");
    json_escape_to(b, PARAMS[k].key);
    S(b, ",\"label\":");
    json_escape_to(b, PARAMS[k].label);
    S(b, ",\"unit\":");
    json_escape_to(b, PARAMS[k].unit);
    buf_printf(b, ",\"kind\":\"%s\"}", PARAMS[k].kind);
  }
  S(b, "]}");
}

static void rt_metric_json(buf_t *b, const metric_rt_t *m) {
  S(b, "{\"id\":");
  json_escape_to(b, m->meta->id);
  buf_printf(b, ",\"enabled\":%s,\"pattern\":\"%s\",\"published\":%u,\"params\":", m->enabled ? "true" : "false",
             pattern_id(m->pattern), m->published);
  params_json(b, &m->params);
  buf_printf(b, ",\"last_value\":");
  fmt_num(b, m->last_value, m->meta->dec);
  buf_printf(b, ",\"last_t\":");
  fmt_num(b, m->last_t, 3);
  S(b, "}");
}

void app_config_json(buf_t *b) {
  buf_reset(b);
  S(b, "{\"schema\":1,\"broker\":{\"url\":");
  json_escape_to(b, g_cfg.broker.url);
  buf_printf(b, ",\"keepalive\":%u,\"qos\":%u},\"identity\":{\"region\":", g_cfg.broker.keepalive, g_cfg.broker.qos);
  json_escape_to(b, g_cfg.region);
  S(b, ",\"device\":");
  json_escape_to(b, g_cfg.device);
  buf_printf(b, "},\"mode\":\"%s\",\"running\":%s,\"tick_ms\":%d,\"sample\":{\"dir\":", mode_str(),
             g_cfg.running ? "true" : "false", g_cfg.tick_ms);
  json_escape_to(b, g_cfg.sample.dir);
  buf_printf(b, ",\"loaded\":%s,\"rows\":%d,\"start_ts\":", g_cfg.sample.loaded ? "true" : "false", g_cfg.sample.rows);
  fmt_num(b, g_cfg.sample.start_ts, 3);
  S(b, ",\"end_ts\":");
  fmt_num(b, g_cfg.sample.end_ts, 3);
  buf_printf(b, ",\"index\":%zu,\"speed\":", g_cfg.sample.index);
  fmt_num(b, g_cfg.sample.speed, 3);
  buf_printf(b, ",\"loop\":%s,\"metrics\":[\"temperature\",\"humidity\",\"pressure\"],\"error\":", g_cfg.sample.loop ? "true" : "false");
  json_escape_to(b, g_cfg.sample.error);
  buf_printf(b, "},\"generation\":{\"seed\":%llu,\"metrics\":[", (unsigned long long) g_cfg.generation.seed);
  for (int i = 0; i < g_metric_count; i++) {
    if (i) S(b, ",");
    rt_metric_json(b, &g_metrics[i]);
  }
  S(b, "]}}");
}

void app_status_json(buf_t *b, bool with_preview) {
  buf_reset(b);
  buf_printf(b, "{\"connected\":%s,\"connack_rc\":%d,\"running\":%s,\"mode\":\"%s\",\"uptime_s\":%.1f,"
                 "\"sent\":%u,\"errors\":%u,\"reconnects\":%u,\"msg_per_sec\":%.2f,\"seq\":%u,"
                 "\"tick_ms\":%d,\"metrics_active\":%d,\"sample_index\":%zu,\"sample_rows\":%d,\"last_error\":",
             mqtt_stats.connected ? "true" : "false", mqtt_stats.connack_rc, g_cfg.running ? "true" : "false",
             mode_str(), (double) (now_ms() - g_start_ms) / 1000.0, mqtt_stats.sent, mqtt_stats.errors,
             mqtt_stats.reconnects, g_rate, g_seq, g_cfg.tick_ms, app_active_metric_count(),
             g_cfg.sample.index, g_cfg.sample.rows);
  json_escape_to(b, mqtt_stats.last_error);
  if (with_preview) {
    S(b, ",\"preview\":{");
    bool first = true;
    for (int i = 0; i < g_metric_count; i++) {
      const metric_rt_t *m = &g_metrics[i];
      if (!m->enabled || m->preview_count == 0) continue;
      if (!first) S(b, ",");
      first = false;
      json_escape_to(b, m->meta->id);
      S(b, ":[");
      for (int k = 0; k < m->preview_count; k++) {
        int idx = (m->preview_head - m->preview_count + k + PREVIEW_N) % PREVIEW_N;
        if (k) S(b, ",");
        S(b, "[");
        fmt_num(b, m->preview[idx].t, 3);
        S(b, ",");
        fmt_num(b, m->preview[idx].v, m->meta->dec);
        S(b, "]");
      }
      S(b, "]");
    }
    S(b, "}");
  }
  S(b, "}");
}

// ---------------------------------------------------------------- MQTT 发布
static void publish_metric(const metric_meta_t *meta, double v, double ts, const char *pattern) {
  char topic[256];
  snprintf(topic, sizeof topic, "veglia/%s/%s/%s", g_cfg.region, g_cfg.device, meta->id);
  buf_t p;
  buf_init(&p);
  buf_printf(&p, "{\"schema\":1,\"ts\":%.3f,\"sent_at\":%.3f,\"seq\":%u,\"region\":", ts, now_s(), g_seq);
  json_escape_to(&p, g_cfg.region);
  S(&p, ",\"device\":");
  json_escape_to(&p, g_cfg.device);
  S(&p, ",\"metric\":");
  json_escape_to(&p, meta->id);
  S(&p, ",\"label\":");
  json_escape_to(&p, meta->label);
  S(&p, ",\"unit\":");
  json_escape_to(&p, meta->unit);
  S(&p, ",\"cat\":");
  json_escape_to(&p, meta->cat);
  buf_printf(&p, ",\"type\":\"%s\",\"pattern\":", vtype_id(meta->type));
  json_escape_to(&p, pattern);
  S(&p, ",\"value\":");
  gen_value_json(&p, meta->type, v, meta->dec);
  S(&p, "}");
  metric_rt_t *rt = find_rt(meta->id);
  if (rt) rt->published++;
  mqtt_publish_json(topic, p.p, p.len, g_cfg.broker.qos, false, "publisher");
  buf_free(&p);
}

void app_publish_status(void) {
  mqtt_publish_status(g_cfg.region, g_cfg.device, true, mode_str(), app_active_metric_count(),
                      (double) (now_ms() - g_start_ms) / 1000.0, g_cfg.tick_ms);
}

// ---------------------------------------------------------------- 模式控制
static void reset_gen_states(void) {
  for (int i = 0; i < g_metric_count; i++) {
    gen_state_init(&g_metrics[i].state, g_cfg.generation.seed + (uint64_t) i * 7919ULL + 17ULL);
  }
}

void app_start_generate(void) {
  g_cfg.mode = MODE_GENERATE;
  g_cfg.running = true;
  g_gen_start_s = now_s();
  reset_gen_states();
  g_next_tick_ms = now_ms() + 50;
  app_publish_status();
  buf_t b;
  buf_init(&b);
  app_config_json(&b);
  app_ws_broadcast(b.p, b.len);
  buf_free(&b);
}

void app_start_sample(char *err, size_t errlen) {
  if (!g_cfg.sample.loaded) {
    snprintf(err, errlen, "样本数据未加载：%s", g_cfg.sample.error);
    return;
  }
  g_cfg.mode = MODE_SAMPLE;
  g_cfg.running = true;
  for (int k = 0; k < SAMPLE_METRIC_COUNT; k++) {
    metric_rt_t *rt = find_rt(SAMPLE_METRICS[k]);
    if (rt) rt->enabled = true;
  }
  g_next_tick_ms = now_ms() + 50;
  app_publish_status();
  buf_t b;
  buf_init(&b);
  app_config_json(&b);
  app_ws_broadcast(b.p, b.len);
  buf_free(&b);
}

void app_stop(void) {
  g_cfg.running = false;
  app_publish_status();
  buf_t b;
  buf_init(&b);
  app_config_json(&b);
  app_ws_broadcast(b.p, b.len);
  buf_free(&b);
}

void app_restart_sample(void) {
  g_cfg.sample.index = 0;
  g_cfg.sample.pos = 0;
}

// ---------------------------------------------------------------- tick
static void tick_generate(void) {
  g_gen_t = now_s() - g_gen_start_s;
  double ts = now_s();
  g_seq++;
  int active = 0;
  buf_t tick;
  buf_init(&tick);
  buf_printf(&tick, "{\"type\":\"tick\",\"t\":%.3f,\"seq\":%u,\"values\":{", ts, g_seq);
  bool first = true;
  for (int i = 0; i < g_metric_count; i++) {
    metric_rt_t *m = &g_metrics[i];
    if (!m->enabled) continue;
    active++;
    double v = gen_eval(m->pattern, m->meta, &m->params, &m->state, g_gen_t);
    preview_push(m, ts, v);
    publish_metric(m->meta, v, ts, pattern_id(m->pattern));
    if (!first) S(&tick, ",");
    first = false;
    json_escape_to(&tick, m->meta->id);
    S(&tick, ":");
    gen_value_json(&tick, m->meta->type, v, m->meta->dec);
  }
  S(&tick, "}}");
  app_ws_broadcast(tick.p, tick.len);
  buf_free(&tick);
  g_rate = g_rate * 0.85 + 0.15 * ((double) active * 1000.0 / (double) g_cfg.tick_ms);
}

static void tick_sample(void) {
  if (!g_cfg.sample.loaded || g_cfg.sample.rows <= 0) return;
  const sample_row_t *rows = sample_rows();
  g_cfg.sample.pos += g_cfg.sample.speed;
  int emitted = 0;
  const sample_row_t *last = NULL;
  uint32_t last_seq = 0;
  while (g_cfg.sample.pos >= 1.0) {
    g_cfg.sample.pos -= 1.0;
    if (g_cfg.sample.index >= (size_t) g_cfg.sample.rows) {
      if (!g_cfg.sample.loop) {
        app_stop();
        return;
      }
      g_cfg.sample.index = 0;
    }
    const sample_row_t *row = &rows[g_cfg.sample.index++];
    g_seq++;
    last = row;
    last_seq = g_seq;
    for (int k = 0; k < SAMPLE_METRIC_COUNT; k++) {
      if (!(row->mask & (1u << k))) continue;
      metric_rt_t *rt = find_rt(SAMPLE_METRICS[k]);
      if (!rt) continue;
      preview_push(rt, row->t, row->v[k]);
      publish_metric(rt->meta, row->v[k], row->t, "sample");
      rt->enabled = true;
      emitted++;
    }
  }
  // WS 只携带本 tick 最后一行的值（高倍速时避免刷屏）
  if (last) {
    buf_t tick;
    buf_init(&tick);
    buf_printf(&tick, "{\"type\":\"tick\",\"t\":%.3f,\"seq\":%u,\"sample\":true,\"index\":%zu,\"rows\":%d,\"values\":{",
               last->t, last_seq, g_cfg.sample.index, g_cfg.sample.rows);
    bool first = true;
    for (int k = 0; k < SAMPLE_METRIC_COUNT; k++) {
      if (!(last->mask & (1u << k))) continue;
      if (!first) S(&tick, ",");
      first = false;
      json_escape_to(&tick, SAMPLE_METRICS[k]);
      S(&tick, ":");
      fmt_num(&tick, last->v[k], metric_find(SAMPLE_METRICS[k])->dec);
    }
    S(&tick, "}}");
    app_ws_broadcast(tick.p, tick.len);
    buf_free(&tick);
    g_rate = g_rate * 0.85 + 0.15 * ((double) emitted * 1000.0 / (double) g_cfg.tick_ms);
  }
}

void app_tick(uint64_t now) {
  if (g_cfg.running && (int) g_cfg.mode != MODE_IDLE && now >= g_next_tick_ms) {
    g_next_tick_ms = now + (uint64_t) g_cfg.tick_ms;
    if (g_cfg.mode == MODE_GENERATE)
      tick_generate();
    else if (g_cfg.mode == MODE_SAMPLE)
      tick_sample();
  }
  if (now >= g_next_status_ms) {
    g_next_status_ms = now + 10000;
    if (mqtt_stats.connected) app_publish_status();
  }
  if (now >= g_next_ws_status_ms) {
    g_next_ws_status_ms = now + 2000;
    buf_t b, st;
    buf_init(&b);
    buf_init(&st);
    app_status_json(&st, false);
    S(&b, "{\"type\":\"status\",\"status\":");
    buf_append(&b, st.p, st.len);
    S(&b, "}");
    buf_free(&st);
    app_ws_broadcast(b.p, b.len);
    buf_free(&b);
  }
}

// ---------------------------------------------------------------- 初始化
void app_init(struct mg_mgr *mgr) {
  s_mgr = mgr;
  g_start_ms = now_ms();
  memset(&g_cfg, 0, sizeof g_cfg);
  snprintf(g_cfg.broker.url, sizeof g_cfg.broker.url, "mqtt://127.0.0.1:1883");
  g_cfg.broker.keepalive = 30;
  g_cfg.broker.qos = 1;
  snprintf(g_cfg.region, sizeof g_cfg.region, "campus-a");
  snprintf(g_cfg.device, sizeof g_cfg.device, "pub-01");
  g_cfg.tick_ms = 1000;
  g_cfg.mode = MODE_IDLE;
  g_cfg.sample.speed = 1.0;
  g_cfg.sample.loop = true;
  g_cfg.generation.seed = (uint64_t) time(NULL) ^ ((uint64_t) getpid() << 32) ^ 0x5EEDULL;
  g_metric_count = 0;
  for (size_t i = 0; i < METRIC_COUNT && g_metric_count < MAX_METRICS; i++) {
    metric_rt_t *m = &g_metrics[g_metric_count++];
    memset(m, 0, sizeof *m);
    m->meta = &METRICS[i];
    m->enabled = false;
    m->pattern = METRICS[i].def_pattern;
    gen_params_from_meta(&METRICS[i], &m->params);
    gen_state_init(&m->state, g_cfg.generation.seed + (uint64_t) i * 7919ULL + 17ULL);
  }
  app_set_enabled_metrics("temperature,humidity,pressure,light,co2,pm25");
  g_next_status_ms = now_ms() + 10000;
  g_next_ws_status_ms = now_ms() + 2000;
}

void app_set_enabled_metrics(const char *csv_ids) {
  for (int i = 0; i < g_metric_count; i++) g_metrics[i].enabled = false;
  char tmp[2048];
  snprintf(tmp, sizeof tmp, "%s", csv_ids);
  for (char *tok = strtok(tmp, ","); tok; tok = strtok(NULL, ",")) {
    metric_rt_t *m = find_rt(tok);
    if (m) m->enabled = true;
  }
}

// ---------------------------------------------------------------- 配置应用
int app_apply_config(struct mg_str body, char *err, size_t errlen) {
  bool reconnect = false, identity_changed = false;
  char *s;
  double d;
  bool bv;
  if ((s = mg_json_get_str(body, "$.broker.url")) != NULL) {
    if (strncmp(s, "mqtt://", 7) != 0 || strlen(s) >= sizeof g_cfg.broker.url) {
      snprintf(err, errlen, "broker.url 必须形如 mqtt://host:1883");
      free(s);
      return -1;
    }
    if (strcmp(s, g_cfg.broker.url) != 0) {
      snprintf(g_cfg.broker.url, sizeof g_cfg.broker.url, "%s", s);
      reconnect = true;
    }
    free(s);
  }
  if (mg_json_get_num(body, "$.broker.keepalive", &d)) {
    if (d < 10 || d > 600) {
      snprintf(err, errlen, "keepalive 取值范围 10~600");
      return -1;
    }
    if ((uint16_t) d != g_cfg.broker.keepalive) reconnect = true;
    g_cfg.broker.keepalive = (uint16_t) d;
  }
  if (mg_json_get_num(body, "$.broker.qos", &d)) {
    if (d < 0 || d > 2) {
      snprintf(err, errlen, "qos 取值 0/1/2");
      return -1;
    }
    g_cfg.broker.qos = (uint8_t) d;
  }
  if ((s = mg_json_get_str(body, "$.identity.region")) != NULL) {
    if (!valid_ident(s)) {
      snprintf(err, errlen, "region 只能包含字母、数字、下划线、中划线（≤31）");
      free(s);
      return -1;
    }
    if (strcmp(s, g_cfg.region) != 0) {
      snprintf(g_cfg.region, sizeof g_cfg.region, "%s", s);
      identity_changed = true;
    }
    free(s);
  }
  if ((s = mg_json_get_str(body, "$.identity.device")) != NULL) {
    if (!valid_ident(s)) {
      snprintf(err, errlen, "device 只能包含字母、数字、下划线、中划线（≤31）");
      free(s);
      return -1;
    }
    if (strcmp(s, g_cfg.device) != 0) {
      snprintf(g_cfg.device, sizeof g_cfg.device, "%s", s);
      identity_changed = true;
    }
    free(s);
  }
  if (mg_json_get_num(body, "$.tick_ms", &d)) {
    if (d < 100 || d > 60000) {
      snprintf(err, errlen, "tick_ms 取值范围 100~60000");
      return -1;
    }
    g_cfg.tick_ms = (int) d;
  }
  if (mg_json_get_num(body, "$.sample.speed", &d)) g_cfg.sample.speed = clampd(d, 0.05, 200);
  if (mg_json_get_bool(body, "$.sample.loop", &bv)) g_cfg.sample.loop = bv;
  if (mg_json_get_num(body, "$.generation.seed", &d)) {
    g_cfg.generation.seed = (uint64_t) d;
    reset_gen_states();
  }
  if (identity_changed) {
    mqtt_publish_status(g_cfg.region, g_cfg.device, false, "reidentified", 0, 0, 0);  // 旧 retained 下线
    mqtt_set_identity(g_cfg.region, g_cfg.device);
  }
  if (reconnect || identity_changed) mqtt_connect(s_mgr, &g_cfg.broker);
  if (mqtt_stats.connected) app_publish_status();
  return 0;
}

int app_apply_metrics(struct mg_str body, char *err, size_t errlen) {
  static metric_rt_t tmp[MAX_METRICS];
  int n = 0;
  char path[64];
  for (int i = 0; i < MAX_METRICS; i++) {
    snprintf(path, sizeof path, "$.metrics[%d].id", i);
    char *id = mg_json_get_str(body, path);
    if (!id) break;
    const metric_meta_t *meta = metric_find(id);
    if (!meta) {
      snprintf(err, errlen, "未知指标：%s", id);
      free(id);
      return -1;
    }
    free(id);
    metric_rt_t *m = &tmp[n++];
    memset(m, 0, sizeof *m);
    m->meta = meta;
    m->enabled = true;
    m->pattern = meta->def_pattern;
    gen_params_from_meta(meta, &m->params);
    bool bv;
    snprintf(path, sizeof path, "$.metrics[%d].enabled", i);
    if (mg_json_get_bool(body, path, &bv)) m->enabled = bv;
    snprintf(path, sizeof path, "$.metrics[%d].pattern", i);
    char *ps = mg_json_get_str(body, path);
    if (ps) {
      pattern_t p = pattern_from_id(ps);
      if (p == PAT_COUNT) {
        snprintf(err, errlen, "未知算法：%s", ps);
        free(ps);
        return -1;
      }
      m->pattern = p;
      free(ps);
    }
    for (int k = 0; k < PK_COUNT; k++) {
      snprintf(path, sizeof path, "$.metrics[%d].params.%s", i, PARAMS[k].key);
      double v;
      if (mg_json_get_num(body, path, &v)) {
        double lo, hi;
        param_range(meta, (param_key_t) k, &lo, &hi);
        m->params.v[k] = clampd(v, lo, hi);
      }
    }
    gen_state_init(&m->state, g_cfg.generation.seed + (uint64_t) n * 7919ULL + 17ULL);
  }
  if (n == 0) {
    snprintf(err, errlen, "metrics 不能为空");
    return -1;
  }
  memcpy(g_metrics, tmp, (size_t) n * sizeof(metric_rt_t));
  g_metric_count = n;
  if (mqtt_stats.connected) app_publish_status();
  buf_t b;
  buf_init(&b);
  app_config_json(&b);
  app_ws_broadcast(b.p, b.len);
  buf_free(&b);
  return 0;
}

int app_control(struct mg_str body, char *err, size_t errlen) {
  char *action = mg_json_get_str(body, "$.action");
  if (!action) {
    snprintf(err, errlen, "缺少 action 字段");
    return -1;
  }
  if (strcmp(action, "start_generate") == 0)
    app_start_generate();
  else if (strcmp(action, "start_sample") == 0)
    app_start_sample(err, errlen);
  else if (strcmp(action, "stop") == 0)
    app_stop();
  else if (strcmp(action, "restart_sample") == 0)
    app_restart_sample();
  else {
    snprintf(err, errlen, "未知 action：%s", action);
    free(action);
    return -1;
  }
  free(action);
  return err[0] ? -1 : 0;
}

// ---------------------------------------------------------------- WebSocket 广播
void app_ws_broadcast(const char *msg, size_t len) {
  if (!s_mgr) return;
  for (struct mg_connection *c = s_mgr->conns; c; c = c->next) {
    if (c->is_websocket) mg_ws_send(c, msg, len, WEBSOCKET_OP_TEXT);
  }
}

// ---------------------------------------------------------------- HTTP 路由
static bool uri_is(const struct mg_http_message *hm, const char *path) {
  size_t n = strlen(path);
  return hm->uri.len == n && memcmp(hm->uri.buf, path, n) == 0;
}

static bool method_is(const struct mg_http_message *hm, const char *m) {
  return hm->method.len == strlen(m) && memcmp(hm->method.buf, m, hm->method.len) == 0;
}

static void send_json(struct mg_connection *c, int code, const buf_t *b) {
  mg_http_reply(c, code, "Content-Type: application/json\r\nCache-Control: no-store\r\n", "%.*s", (int) b->len,
                b->p);
}

static void send_error(struct mg_connection *c, int code, const char *msg) {
  buf_t b;
  buf_init(&b);
  S(&b, "{\"error\":");
  json_escape_to(&b, msg);
  S(&b, "}");
  send_json(c, code, &b);
  buf_free(&b);
}

static const veglia_web_entry_t *find_web_entry(const char *path) {
  for (size_t i = 0; i < veglia_web_count; i++) {
    if (strcmp(veglia_web_entries[i].path, path) == 0) return &veglia_web_entries[i];
  }
  return NULL;
}

static void serve_embedded(struct mg_connection *c, const struct mg_http_message *hm) {
  char path[512];
  size_t n = 0;
  size_t i = 0;
  if (hm->uri.len > 0 && hm->uri.buf[0] == '/') i = 1;
  if (i >= hm->uri.len) {
    snprintf(path, sizeof path, "index.html");
  } else {
    for (; i < hm->uri.len && hm->uri.buf[i] != '?' && n + 1 < sizeof path; i++) {
      path[n++] = hm->uri.buf[i];
    }
    path[n] = 0;
  }
  const veglia_web_entry_t *e = find_web_entry(path);
  if (!e) {
    mg_http_reply(c, 404, "Content-Type: text/plain\r\n", "not found");
    return;
  }
  mg_printf(c,
            "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
            "Cache-Control: no-cache\r\nConnection: close\r\n\r\n",
            e->type, e->len);
  mg_send(c, e->data, e->len);
}

void app_http_event(struct mg_connection *c, int ev, void *ev_data) {
  if (ev == MG_EV_HTTP_MSG) {
    struct mg_http_message *hm = (struct mg_http_message *) ev_data;
    if (uri_is(hm, "/ws")) {
      mg_ws_upgrade(c, hm, NULL);
      return;
    }
    buf_t out;
    buf_init(&out);
    char err[256] = {0};
    bool handled = true;
    int code = 200;
    if (uri_is(hm, "/api/health")) {
      S(&out, "{\"ok\":true,\"version\":\"" VEGLIA_VERSION "\",\"component\":\"publisher\"}");
    } else if (uri_is(hm, "/api/catalog")) {
      app_catalog_json(&out);
    } else if (uri_is(hm, "/api/config")) {
      if (method_is(hm, "GET")) {
        app_config_json(&out);
      } else if (method_is(hm, "PUT") || method_is(hm, "PATCH") || method_is(hm, "POST")) {
        if (app_apply_config(hm->body, err, sizeof err) == 0) {
          app_config_json(&out);
          buf_t b;
          buf_init(&b);
          S(&b, "{\"type\":\"config\",\"config\":");
          buf_append(&b, out.p, out.len);
          S(&b, "}");
          app_ws_broadcast(b.p, b.len);
          buf_free(&b);
        } else {
          code = 400;
          send_error(c, code, err);
          handled = false;
        }
      } else {
        code = 405;
        send_error(c, code, "method not allowed");
        handled = false;
      }
    } else if (uri_is(hm, "/api/generation/metrics")) {
      if (method_is(hm, "PUT") || method_is(hm, "POST")) {
        if (app_apply_metrics(hm->body, err, sizeof err) == 0) {
          app_config_json(&out);
        } else {
          send_error(c, 400, err);
          handled = false;
        }
      } else {
        send_error(c, 405, "method not allowed");
        handled = false;
      }
    } else if (uri_is(hm, "/api/control")) {
      if (method_is(hm, "POST")) {
        if (app_control(hm->body, err, sizeof err) == 0) {
          app_config_json(&out);
        } else {
          send_error(c, 400, err);
          handled = false;
        }
      } else {
        send_error(c, 405, "method not allowed");
        handled = false;
      }
    } else if (uri_is(hm, "/api/status") || uri_is(hm, "/api/preview")) {
      app_status_json(&out, true);
    } else {
      handled = false;
    }
    if (handled) {
      send_json(c, code, &out);
    }
    buf_free(&out);
    if (handled) return;
    if (g_root[0]) {
      struct mg_http_serve_opts opts;
      memset(&opts, 0, sizeof opts);
      opts.root_dir = g_root;
      opts.extra_headers = "Cache-Control: no-cache\r\n";
      mg_http_serve_dir(c, hm, &opts);
    } else {
      serve_embedded(c, hm);
    }
  } else if (ev == MG_EV_WS_OPEN) {
    buf_t cfg, st, msg;
    buf_init(&cfg);
    buf_init(&st);
    buf_init(&msg);
    app_config_json(&cfg);
    app_status_json(&st, true);
    S(&msg, "{\"type\":\"hello\",\"config\":");
    buf_append(&msg, cfg.p, cfg.len);
    S(&msg, ",\"status\":");
    buf_append(&msg, st.p, st.len);
    S(&msg, "}");
    mg_ws_send(c, msg.p, msg.len, WEBSOCKET_OP_TEXT);
    buf_free(&cfg);
    buf_free(&st);
    buf_free(&msg);
  }
}

int app_start_http(const char *root, const char *port) {
  if (root && *root) snprintf(g_root, sizeof g_root, "%s", root);
  else g_root[0] = 0;
  char url[64];
  snprintf(url, sizeof url, "http://0.0.0.0:%s", port);
  struct mg_connection *c = mg_http_listen(s_mgr, url, app_http_event, NULL);
  if (!c) {
    fprintf(stderr, "[http] 无法监听 %s\n", url);
    return -1;
  }
  fprintf(stderr, "[http] UI 与 API 已就绪: http://127.0.0.1:%s/\n", port);
  return 0;
}
