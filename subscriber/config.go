// config.go — 分层配置：内置默认 < 共享 veglia.ini < 自有 subscriber.ini < 环境变量 < 命令行
package main

import (
	"bufio"
	"os"
	"path/filepath"
	"strconv"
	"strings"
)

type iniFile map[string]map[string]string // section → key → value

func loadIni(paths []string) iniFile {
	out := iniFile{}
	for _, p := range paths {
		if p == "" {
			continue
		}
		f, err := os.Open(p)
		if err != nil {
			continue
		}
		defer f.Close()
		sec := ""
		sc := bufio.NewScanner(f)
		for sc.Scan() {
			line := strings.TrimSpace(sc.Text())
			if line == "" || strings.HasPrefix(line, "#") || strings.HasPrefix(line, ";") {
				continue
			}
			if strings.HasPrefix(line, "[") && strings.HasSuffix(line, "]") {
				sec = strings.TrimSpace(line[1 : len(line)-1])
				if _, ok := out[sec]; !ok {
					out[sec] = map[string]string{}
				}
				continue
			}
			for _, c := range []string{";", "#"} {
				if i := strings.Index(line, c); i >= 0 {
					line = strings.TrimSpace(line[:i])
				}
			}
			k, v, ok := strings.Cut(line, "=")
			if !ok || sec == "" {
				continue
			}
			out[sec][strings.TrimSpace(k)] = strings.TrimSpace(v)
		}
	}
	return out
}

// envCompat: 优先 VEGLIA_<NAME>，兼容旧的无前缀写法
func envCompat(name string) string {
	if v := os.Getenv("VEGLIA_" + name); v != "" {
		return v
	}
	return os.Getenv(name)
}

// findConfig: 显式路径（$VEGLIA_<NAME>，兼容旧 $<NAME>）→ 本地路径候选
// NAME 为不含前缀的键名；shared 配置（veglia.ini）只认 VEGLIA_CONFIG
func findConfig(name string, candidates ...string) string {
	if p := os.Getenv("VEGLIA_" + name); p != "" {
		if _, err := os.Stat(p); err == nil {
			return p
		}
		return ""
	}
	if name != "CONFIG" {
		if p := os.Getenv(name); p != "" {
			if _, err := os.Stat(p); err == nil {
				return p
			}
			return ""
		}
	}
	for _, c := range candidates {
		if _, err := os.Stat(c); err == nil {
			return c
		}
	}
	return ""
}

type Config struct {
	MQTTHost  string
	MQTTPort  int
	KeepAlive uint32
	QoS       byte
	ClientID  string
	HTTPHost  string
	HTTPPort  int
	LogRingN  int
	PointCap  int
	// 记录每项来源（诊断）
	Source map[string]string
}

func DefaultConfig() *Config {
	return &Config{
		MQTTHost: "127.0.0.1", MQTTPort: 1883, KeepAlive: 30, QoS: 1,
		ClientID: "veglia-subscriber", HTTPHost: "0.0.0.0", HTTPPort: 3883,
		LogRingN: 1000, PointCap: 6000,
		Source: map[string]string{},
	}
}

func (c *Config) set(key, val, src string) {
	if val == "" {
		return
	}
	switch key {
	case "mqtt_host":
		c.MQTTHost = val
	case "mqtt_port":
		if n, err := strconv.Atoi(val); err == nil {
			c.MQTTPort = n
		}
	case "keepalive":
		if n, err := strconv.Atoi(val); err == nil {
			c.KeepAlive = uint32(n)
		}
	case "qos":
		if n, err := strconv.Atoi(val); err == nil && n >= 0 && n <= 2 {
			c.QoS = byte(n)
		}
	case "client_id":
		c.ClientID = val
	case "http_host":
		c.HTTPHost = val
	case "http_port":
		if n, err := strconv.Atoi(val); err == nil {
			c.HTTPPort = n
		}
	case "log_ring_n":
		if n, err := strconv.Atoi(val); err == nil {
			c.LogRingN = n
		}
	case "point_cap":
		if n, err := strconv.Atoi(val); err == nil {
			c.PointCap = n
		}
	default:
		return
	}
	c.Source[key] = src
}

// LoadConfig 解析全部配置层。cli 只含命令行显式给出的键。
func LoadConfig(cli map[string]string) *Config {
	c := DefaultConfig()
	var files []string
	if p := findConfig("CONFIG", "veglia.ini", filepath.Join("config", "veglia.ini"), "../veglia.ini",
		filepath.Join("..", "config", "veglia.ini"), "/etc/veglia/veglia.ini"); p != "" {
		files = append(files, p)
	}
	if p := findConfig("SUBSCRIBER_CONFIG", "subscriber.ini", filepath.Join("config", "subscriber.ini"),
		filepath.Join("..", "config", "subscriber.ini"), "/etc/veglia/subscriber.ini"); p != "" {
		files = append(files, p)
	}
	ini := loadIni(files)
	srcName := "ini"
	for _, kv := range []struct{ sec, key, attr string }{
		{"broker", "host", "mqtt_host"}, {"broker", "port", "mqtt_port"},
		{"broker", "keepalive", "keepalive"}, {"broker", "qos", "qos"}, {"broker", "client_id", "client_id"},
		{"subscriber", "http_host", "http_host"}, {"subscriber", "http_port", "http_port"},
		{"subscriber", "log_ring_n", "log_ring_n"}, {"subscriber", "point_cap", "point_cap"},
	} {
		if v, ok := ini[kv.sec][kv.key]; ok {
			c.set(kv.attr, v, srcName)
		}
	}
	// URL 形式 mqtt://host:port 覆盖 host/port
	if u, ok := ini["broker"]["url"]; ok && u != "" {
		if host, port, ok2 := parseURL(u); ok2 {
			c.set("mqtt_host", host, srcName)
			c.set("mqtt_port", strconv.Itoa(port), srcName)
		}
	}
	// 环境变量
	if u := envCompat("MQTT_URL"); u != "" {
		if host, port, ok := parseURL(u); ok {
			c.set("mqtt_host", host, "env")
			c.set("mqtt_port", strconv.Itoa(port), "env")
		}
	}
	for _, m := range [][3]string{
		{"MQTT_HOST", "mqtt_host"}, {"MQTT_PORT", "mqtt_port"}, {"HTTP_HOST", "http_host"},
		{"HTTP_PORT", "http_port"}, {"MQTT_CLIENT_ID", "client_id"}, {"LOG_RING", "log_ring_n"},
	} {
		if v := envCompat(m[0]); v != "" {
			c.set(m[1], v, "env")
		}
	}
	// 命令行
	for k, v := range cli {
		if v != "" {
			c.set(k, v, "cli")
		}
	}
	return c
}

func parseURL(u string) (string, int, bool) {
	u = strings.TrimPrefix(strings.TrimPrefix(u, "mqtt://"), "mqtts://")
	if i := strings.Index(u, "/"); i >= 0 {
		u = u[:i]
	}
	host, port, _ := strings.Cut(u, ":")
	if host == "" {
		return "", 0, false
	}
	n, err := strconv.Atoi(port)
	if err != nil {
		return host, 1883, true
	}
	return host, n, true
}
