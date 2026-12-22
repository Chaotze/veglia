// main.go — Veglia 订阅端：订阅 broker 全量消息，展示原始数据与分析结果
//
// 用法：veglia-subscriber [--port N] [--mqtt-url mqtt://host:port] [--mqtt-host H] [--mqtt-port N]
// 配置优先级：命令行 > 环境变量 > subscriber.ini > veglia.ini > 默认值
package main

import (
	"context"
	"flag"
	"fmt"
	"log"
	"os"
	"os/signal"
	"syscall"
	"time"
)

func main() {
	port := flag.Int("port", 0, "HTTP 端口（VEGLIA_HTTP_PORT）")
	host := flag.String("host", "", "HTTP 监听地址（VEGLIA_HTTP_HOST）")
	mqttURL := flag.String("mqtt-url", "", "MQTT 地址 mqtt://host:port（VEGLIA_MQTT_URL）")
	mqttHost := flag.String("mqtt-host", "", "MQTT 地址（VEGLIA_MQTT_HOST）")
	mqttPort := flag.Int("mqtt-port", 0, "MQTT 端口（VEGLIA_MQTT_PORT）")
	clientID := flag.String("client-id", "", "MQTT client id（VEGLIA_MQTT_CLIENT_ID）")
	noWebUI := flag.Bool("no-webui", false, "不自动打开浏览器（无头/服务端）")
	flag.BoolVar(noWebUI, "no-gui", false, "同 --no-webui（兼容旧参数）")
	forceGUI := flag.Bool("gui", false, "启动后自动打开浏览器（默认）")
	flag.Parse()

	cli := map[string]string{}
	if *host != "" {
		cli["http_host"] = *host
	}
	if *port > 0 {
		cli["http_port"] = fmt.Sprint(*port)
	}
	if *mqttHost != "" {
		cli["mqtt_host"] = *mqttHost
	}
	if *mqttPort > 0 {
		cli["mqtt_port"] = fmt.Sprint(*mqttPort)
	}
	if *clientID != "" {
		cli["client_id"] = *clientID
	}
	cfg := LoadConfig(cli)
	if *mqttURL != "" {
		if h, p, ok := parseURL(*mqttURL); ok {
			cfg.set("mqtt_host", h, "cli")
			cfg.set("mqtt_port", fmt.Sprint(p), "cli")
		}
	}

	log.Printf("Veglia 订阅端 v%s 启动：HTTP %s:%d · MQTT %s:%d", Version, cfg.HTTPHost, cfg.HTTPPort, cfg.MQTTHost, cfg.MQTTPort)

	hub := NewHub(cfg.PointCap, cfg.LogRingN)
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()

	cm, err := RunMQTT(ctx, cfg, hub)
	if err != nil {
		log.Fatalf("MQTT 初始化失败: %v", err)
	}
	go func() {
		if err := cm.AwaitConnection(ctx); err != nil {
			log.Printf("[mqtt] 连接等待中止: %v", err)
		}
	}()

	srv := ServeAPI(cfg, hub)
	errCh := make(chan error, 1)
	go func() {
		errCh <- srv.ListenAndServe()
	}()
	log.Printf("[http] UI 与 API 已就绪: http://%s:%d/", cfg.HTTPHost, cfg.HTTPPort)
	if guiEnabled(*noWebUI, *forceGUI) {
		go waitAndOpen(cfg.HTTPHost, cfg.HTTPPort)
	}

	select {
	case <-ctx.Done():
	case err := <-errCh:
		if err != nil {
			log.Fatalf("HTTP 服务失败: %v", err)
		}
	}
	log.Println("正在退出…")
	shCtx, cancel := context.WithTimeout(context.Background(), 3*time.Second)
	defer cancel()
	_ = srv.Shutdown(shCtx)
	_ = cm.Disconnect(shCtx)
	log.Println("[veglia-subscriber] 已退出")
}
