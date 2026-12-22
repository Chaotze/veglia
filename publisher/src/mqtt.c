// mqtt.c — 发布端 MQTT5 客户端（mongoose 内置 MQTT 客户端封装）
#include "mqtt.h"
#include "common.h"

#ifdef _WIN32
#include <ws2tcpip.h>
#else
#include <netdb.h>
#endif

mqtt_stats_t mqtt_stats;

static struct mg_mgr *s_mgr = NULL;
static mqtt_cfg_t g_cfg;
static struct mg_connection *g_conn = NULL;
static char g_region[32] = "campus-a";
static char g_device[32] = "pub-01";
static char g_client_id[96];
static char g_status_topic[160];
static uint64_t g_next_reconnect_ms = 0;
static uint64_t g_last_ping_ms = 0;
static uint32_t g_backoff_s = 1;
static bool g_shutting_down = false;

// mongoose 自带 DNS 默认查 8.8.8.8，容器/内网环境解析不了服务名；
// 连接前用系统解析器把 URL 里的主机名替换为 IP（协议部分原样保留）。
static void resolve_url_host(const char *url, char *out, size_t n) {
  const char *scheme_end = strstr(url, "://");
  size_t scheme = scheme_end ? (size_t) (scheme_end - url) + 3 : 0;
  const char *host = url + scheme;
  const char *slash = strchr(host, '/');
  size_t hp_len = slash ? (size_t) (slash - host) : strlen(host);
  char hostport[256];
  if (hp_len >= sizeof hostport) hp_len = sizeof hostport - 1;
  memcpy(hostport, host, hp_len);
  hostport[hp_len] = '\0';
  char *colon = strrchr(hostport, ':');
  char hostname[256];
  if (colon && colon != hostport) {
    size_t hn = (size_t) (colon - hostport);
    if (hn >= sizeof hostname) hn = sizeof hostname - 1;
    memcpy(hostname, hostport, hn);
    hostname[hn] = '\0';
  } else {
    snprintf(hostname, sizeof hostname, "%s", hostport);
    colon = NULL;
  }
  struct addrinfo hints, *res = NULL;
  memset(&hints, 0, sizeof hints);
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  if (getaddrinfo(hostname, colon ? colon + 1 : "1883", &hints, &res) != 0 || !res) {
    snprintf(out, n, "%s", url);  // 解析失败 → 原样交给 mongoose
    return;
  }
  char ip[INET6_ADDRSTRLEN] = {0};
  if (res->ai_family == AF_INET) {
    struct sockaddr_in *a = (struct sockaddr_in *) res->ai_addr;
    inet_ntop(AF_INET, &a->sin_addr, ip, sizeof ip);
  } else if (res->ai_family == AF_INET6) {
    struct sockaddr_in6 *a6 = (struct sockaddr_in6 *) res->ai_addr;
    inet_ntop(AF_INET6, &a6->sin6_addr, ip, sizeof ip);
  }
  freeaddrinfo(res);
  if (!ip[0]) {
    snprintf(out, n, "%s", url);
    return;
  }
  snprintf(out, n, "%.*s%s%s%s", (int) scheme, url, ip, colon ? ":" : "",
           colon ? colon + 1 : "");
}

const char *mqtt_client_id(void) { return g_client_id; }

void mqtt_set_identity(const char *region, const char *device) {
  snprintf(g_region, sizeof g_region, "%s", region);
  snprintf(g_device, sizeof g_device, "%s", device);
}

static void status_payload(char *out, size_t n, bool online, const char *mode, int metrics, double uptime_s, int tick_ms) {
  snprintf(out, n,
           "{\"schema\":1,\"online\":%s,\"ts\":%.3f,\"region\":\"%s\",\"device\":\"%s\","
           "\"mode\":\"%s\",\"tick_ms\":%d,\"metrics\":%d,\"uptime_s\":%.1f,\"version\":\"%s\"}",
           online ? "true" : "false", now_s(), g_region, g_device, mode ? mode : "idle", tick_ms,
           metrics, uptime_s, VEGLIA_VERSION);
}

static void mqtt_fn(struct mg_connection *c, int ev, void *ev_data) {
  if (ev == MG_EV_MQTT_OPEN) {
    int rc = *(uint8_t *) ev_data;
    mqtt_stats.connack_rc = rc;
    if (rc == 0) {
      mqtt_stats.connected = true;
      mqtt_stats.connected_at = now_s();
      mqtt_stats.last_error[0] = '\0';
      g_backoff_s = 1;
      fprintf(stderr, "[mqtt] 已连接 %s（MQTT 5，client_id=%s）\n", g_cfg.url, g_client_id);
      mqtt_publish_status(g_region, g_device, true, "idle", 0, 0, 1000);
    } else {
      mqtt_stats.connected = false;
      snprintf(mqtt_stats.last_error, sizeof mqtt_stats.last_error, "CONNACK 被拒绝，rc=%d", rc);
      fprintf(stderr, "[mqtt] %s\n", mqtt_stats.last_error);
    }
  } else if (ev == MG_EV_ERROR) {
    mqtt_stats.errors++;
    snprintf(mqtt_stats.last_error, sizeof mqtt_stats.last_error, "%s", (const char *) ev_data);
    fprintf(stderr, "[mqtt] 错误: %s\n", mqtt_stats.last_error);
  } else if (ev == MG_EV_CLOSE) {
    if (c != g_conn) return;  // 被替换的旧连接
    bool was_connected = mqtt_stats.connected;
    mqtt_stats.connected = false;
    g_conn = NULL;
    if (was_connected) fprintf(stderr, "[mqtt] 连接断开\n");
    if (!g_shutting_down) {
      g_next_reconnect_ms = now_ms() + (uint64_t) g_backoff_s * 1000;
      if (g_backoff_s < 10) g_backoff_s *= 2;
    }
  }
}

void mqtt_connect(struct mg_mgr *mgr, const mqtt_cfg_t *cfg) {
  s_mgr = mgr;
  g_cfg = *cfg;
  if (g_conn) {
    g_conn->is_closing = 1;
    g_conn = NULL;
  }
  mqtt_stats.connected = false;
  snprintf(g_client_id, sizeof g_client_id, "pub-%s-%s", g_region, g_device);
  snprintf(g_status_topic, sizeof g_status_topic, "veglia/%s/%s/status", g_region, g_device);

  char resolved[512];
  resolve_url_host(cfg->url, resolved, sizeof resolved);
  snprintf(g_cfg.url, sizeof g_cfg.url, "%s", resolved);

  char will[256];
  snprintf(will, sizeof will,
           "{\"schema\":1,\"online\":false,\"ts\":%.3f,\"region\":\"%s\",\"device\":\"%s\","
           "\"note\":\"LWT\"}",
           now_s(), g_region, g_device);

  struct mg_mqtt_prop props[1];
  memset(props, 0, sizeof props);
  props[0].id = MQTT_PROP_SESSION_EXPIRY_INTERVAL;
  props[0].iv = 600;
  struct mg_mqtt_prop will_props[1];
  memset(will_props, 0, sizeof will_props);
  will_props[0].id = MQTT_PROP_WILL_DELAY_INTERVAL;
  will_props[0].iv = 3;

  struct mg_mqtt_opts o;
  memset(&o, 0, sizeof o);
  o.client_id = mg_str(g_client_id);
  o.topic = mg_str(g_status_topic);
  o.message = mg_str(will);
  o.qos = 1;
  o.retain = true;
  o.version = 5;
  o.keepalive = cfg->keepalive;
  o.clean = false;
  o.props = props;
  o.num_props = 1;
  o.will_props = will_props;
  o.num_will_props = 1;

  g_conn = mg_mqtt_connect(mgr, cfg->url, &o, mqtt_fn, NULL);
  if (!g_conn) {
    snprintf(mqtt_stats.last_error, sizeof mqtt_stats.last_error, "无法创建到 %s 的连接", cfg->url);
    mqtt_stats.errors++;
    g_next_reconnect_ms = now_ms() + 2000;
    return;
  }
  g_last_ping_ms = now_ms();
  fprintf(stderr, "[mqtt] 正在连接 %s …\n", cfg->url);
}

void mqtt_tick(void) {
  uint64_t now = now_ms();
  if (!g_conn || !mqtt_stats.connected) {
    if (!g_shutting_down && g_next_reconnect_ms && now >= g_next_reconnect_ms) {
      g_next_reconnect_ms = 0;
      mqtt_stats.reconnects++;
      mqtt_connect(s_mgr, &g_cfg);
    }
    return;
  }
  if (g_cfg.keepalive > 0 && now - g_last_ping_ms >= (uint64_t) g_cfg.keepalive * 500) {
    mg_mqtt_ping(g_conn);
    g_last_ping_ms = now;
  }
}

void mqtt_publish_json(const char *topic, const char *payload, size_t len, int qos, bool retain,
                       const char *src) {
  if (!g_conn || !mqtt_stats.connected) {
    mqtt_stats.errors++;
    return;
  }
  struct mg_mqtt_prop props[5];
  memset(props, 0, sizeof props);
  size_t n = 0;
  props[n].id = MQTT_PROP_PAYLOAD_FORMAT_INDICATOR;
  props[n++].iv = 1;
  props[n].id = MQTT_PROP_CONTENT_TYPE;
  props[n++].val = mg_str("application/json");
  props[n].id = MQTT_PROP_MESSAGE_EXPIRY_INTERVAL;
  props[n++].iv = 300;
  props[n].id = MQTT_PROP_USER_PROPERTY;
  props[n].key = mg_str("schema");
  props[n++].val = mg_str("1");
  props[n].id = MQTT_PROP_USER_PROPERTY;
  props[n].key = mg_str("src");
  props[n++].val = mg_str(src ? src : "publisher");

  struct mg_mqtt_opts o;
  memset(&o, 0, sizeof o);
  o.topic = mg_str(topic);
  o.message = mg_str_n(payload, len);
  o.qos = (uint8_t) qos;
  o.retain = retain;
  o.props = props;
  o.num_props = n;
  mg_mqtt_pub(g_conn, &o);
  mqtt_stats.sent++;
}

void mqtt_publish_status(const char *region, const char *device, bool online, const char *mode,
                         int metrics, double uptime_s, int tick_ms) {
  (void) region;
  (void) device;
  char payload[512];
  status_payload(payload, sizeof payload, online, mode, metrics, uptime_s, tick_ms);
  mqtt_publish_json(g_status_topic, payload, strlen(payload), 1, true, "publisher");
}

void mqtt_shutdown(void) {
  g_shutting_down = true;
  if (g_conn && mqtt_stats.connected) {
    char payload[512];
    status_payload(payload, sizeof payload, false, "offline", 0, 0, 0);
    mqtt_publish_json(g_status_topic, payload, strlen(payload), 1, true, "publisher");
    struct mg_mqtt_opts o;
    memset(&o, 0, sizeof o);
    mg_mqtt_disconnect(g_conn, &o);
  }
}
