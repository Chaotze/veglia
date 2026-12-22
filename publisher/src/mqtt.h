// mqtt.h — 发布端 MQTT5 客户端封装（基于 mongoose）
#ifndef VEGLIA_MQTT_H
#define VEGLIA_MQTT_H

#include "mongoose.h"

typedef struct {
  char url[128];  // mqtt://host:1883
  uint16_t keepalive;
  uint8_t qos;
} mqtt_cfg_t;

typedef struct {
  bool connected;
  int connack_rc;
  uint32_t sent, errors, reconnects;
  double connected_at;
  char last_error[128];
} mqtt_stats_t;

extern mqtt_stats_t mqtt_stats;

void mqtt_set_identity(const char *region, const char *device);  // 必须在 connect 前调用
void mqtt_connect(struct mg_mgr *mgr, const mqtt_cfg_t *cfg);
void mqtt_tick(void);              // 每个事件循环调用：保活 PINGREQ、断线重连
void mqtt_shutdown(void);          // 发 retained offline 状态并 DISCONNECT

// 发布 JSON 消息（带 MQTT5 属性）
void mqtt_publish_json(const char *topic, const char *payload, size_t len, int qos, bool retain,
                       const char *src);
// 发布设备状态 retained 消息
void mqtt_publish_status(const char *region, const char *device, bool online, const char *mode,
                         int metrics, double uptime_s, int tick_ms);

const char *mqtt_client_id(void);

#endif
