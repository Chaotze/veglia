// mqtt.go — MQTT5 客户端（paho.golang + autopaho 自动重连），订阅 veglia/# 全量消息
package main

import (
	"context"
	"fmt"
	"log"
	"net/url"
	"time"

	"github.com/eclipse/paho.golang/autopaho"
	"github.com/eclipse/paho.golang/paho"
)

// Version 由构建时 -ldflags "-X main.Version=..." 注入，默认值仅作源码回退
var Version = "0.0.0-dev"

func RunMQTT(ctx context.Context, c *Config, hub *Hub) (*autopaho.ConnectionManager, error) {
	u, err := url.Parse(fmt.Sprintf("mqtt://%s:%d", c.MQTTHost, c.MQTTPort))
	if err != nil {
		return nil, err
	}

	router := paho.NewStandardRouter()
	router.RegisterHandler("veglia/analyzer/health", func(m *paho.Publish) {
		hub.IngestHealth(m.Payload)
	})
	router.RegisterHandler("veglia/+/+/status", func(m *paho.Publish) {
		parts := splitPath(m.Topic)
		if len(parts) == 4 {
			hub.IngestStatus(parts[1]+"/"+parts[2], m.Payload)
		}
	})
	// 分析端结果：veglia/analyzer/{region}/{device}/{metric}/{model|stats|anomaly}（6 段）
	router.RegisterHandler("veglia/analyzer/+/+/+/model", func(m *paho.Publish) {
		hub.IngestAnalyzer(m.Topic, "model", m.Payload)
	})
	router.RegisterHandler("veglia/analyzer/+/+/+/stats", func(m *paho.Publish) {
		hub.IngestAnalyzer(m.Topic, "stats", m.Payload)
	})
	router.RegisterHandler("veglia/analyzer/+/+/+/anomaly", func(m *paho.Publish) {
		hub.IngestAnalyzer(m.Topic, "anomaly", m.Payload)
	})
	// 遥测：veglia/{region}/{device}/{metric}（status/analyzer 结果由上面的专用 handler 处理）
	router.RegisterHandler("veglia/#", func(m *paho.Publish) {
		parts := splitPath(m.Topic)
		if len(parts) != 4 || parts[0] != "veglia" {
			return
		}
		if parts[1] == "analyzer" || parts[3] == "status" {
			return
		}
		hub.IngestTelemetry(parts[1]+"/"+parts[2]+"/"+parts[3], m.Payload)
	})

	cfg := autopaho.ClientConfig{
		ServerUrls:            []*url.URL{u},
		KeepAlive:             uint16(c.KeepAlive),
		CleanStartOnInitialConnection: false,
		SessionExpiryInterval: 600,
		WillMessage: &paho.WillMessage{
			Topic:   "veglia/subscriber/health",
			Payload: []byte(`{"schema":1,"online":false}`),
			QoS:     1,
			Retain:  true,
		},
		WillProperties: &paho.WillProperties{WillDelayInterval: u32p(3)},
		OnConnectionUp: func(cm *autopaho.ConnectionManager, _ *paho.Connack) {
			hub.SetMqttConnected(true)
			_, err := cm.Subscribe(ctx, &paho.Subscribe{
				Subscriptions: []paho.SubscribeOptions{
					{Topic: "veglia/#", QoS: c.QoS, NoLocal: false},
				},
			})
			if err != nil {
				log.Printf("[mqtt] 订阅失败: %v", err)
			} else {
				log.Printf("[mqtt] 已连接并订阅 veglia/#（MQTT5, QoS%d）", c.QoS)
			}
		},
		OnConnectionDown: func() bool {
			hub.SetMqttConnected(false)
			return true
		},
		OnConnectError: func(err error) {
			log.Printf("[mqtt] 连接失败: %v", err)
		},
		ClientConfig: paho.ClientConfig{
			ClientID: c.ClientID,
			Router:   router,
			OnServerDisconnect: func(d *paho.Disconnect) {
				log.Printf("[mqtt] broker 断开: reason=%d", d.ReasonCode)
			},
		},
		ReconnectBackoff: func(attempt int) time.Duration {
			d := time.Duration(attempt) * time.Second
			if d > 15*time.Second {
				d = 15 * time.Second
			}
			return d
		},
	}
	cm, err := autopaho.NewConnection(ctx, cfg)
	if err != nil {
		return nil, err
	}
	return cm, nil
}

func u32p(v uint32) *uint32 { return &v }
