// api.go — HTTP + WebSocket API（协议 §4）
package main

import (
	"encoding/json"
	"fmt"
	"net/http"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"sync"
	"time"

	"github.com/gorilla/websocket"
)

var upgrader = websocket.Upgrader{
	ReadBufferSize:  1024,
	WriteBufferSize: 4096,
	CheckOrigin:     func(r *http.Request) bool { return true },
}

func ServeAPI(c *Config, hub *Hub) *http.Server {
	mux := http.NewServeMux()

	mux.HandleFunc("/api/health", func(w http.ResponseWriter, r *http.Request) {
		writeJSON(w, map[string]any{
			"status": "ok", "version": Version,
			"broker": fmt.Sprintf("mqtt://%s:%d", c.MQTTHost, c.MQTTPort),
			"connected": hub.MqttConnected(),
			"uptime_s": time.Since(hub.startedAt).Seconds(),
			"series": len(hub.series), "devices": len(hub.devices),
		})
	})
	mux.HandleFunc("/api/state", func(w http.ResponseWriter, r *http.Request) {
		writeJSON(w, hub.State())
	})
	mux.HandleFunc("/api/series/", func(w http.ResponseWriter, r *http.Request) {
		// /api/series/{series...}/history | /model
		rest := strings.TrimPrefix(r.URL.Path, "/api/series/")
		idx := strings.LastIndex(rest, "/")
		if idx < 0 {
			http.NotFound(w, r)
			return
		}
		series, action := rest[:idx], rest[idx+1:]
		switch action {
		case "history":
			limit, _ := strconv.Atoi(r.URL.Query().Get("limit"))
			if limit <= 0 || limit > 20000 {
				limit = 2000
			}
			writeJSON(w, map[string]any{"series": series, "points": hub.History(series, limit)})
		case "model":
			m := hub.Model(series)
			if m == nil {
				http.Error(w, `{"error":"no model yet"}`, http.StatusNotFound)
				return
			}
			w.Header().Set("Content-Type", "application/json")
			w.Write(m)
		default:
			http.NotFound(w, r)
		}
	})
	mux.HandleFunc("/api/log", func(w http.ResponseWriter, r *http.Request) {
		limit, _ := strconv.Atoi(r.URL.Query().Get("limit"))
		if limit <= 0 || limit > hub.logN {
			limit = 200
		}
		writeJSON(w, map[string]any{"log": hub.Logs(limit)})
	})

	mux.HandleFunc("/ws", func(w http.ResponseWriter, r *http.Request) {
		conn, err := upgrader.Upgrade(w, r, nil)
		if err != nil {
			return
		}
		client := &wsClient{conn: conn, send: make(chan []byte, 256)}
		hub.wsAdd(client)
		defer hub.wsRemove(client)
		// hello 快照
		hello := map[string]any{"type": "hello"}
		st := hub.State()
		hello["series"] = st["series"]
		hello["devices"] = st["devices"]
		hello["health"] = st["health"]
		if b, err := json.Marshal(hello); err == nil {
			conn.WriteMessage(websocket.TextMessage, b)
		}
		// 读端保活
		done := make(chan struct{})
		go func() {
			defer close(done)
			for {
				if _, _, err := conn.ReadMessage(); err != nil {
					return
				}
			}
		}()
		ticker := time.NewTicker(25 * time.Second)
		defer ticker.Stop()
		for {
			select {
			case body := <-client.send:
				if err := conn.WriteMessage(websocket.TextMessage, body); err != nil {
					return
				}
			case <-ticker.C:
				if err := conn.WriteMessage(websocket.PingMessage, nil); err != nil {
					return
				}
			case <-done:
				return
			}
		}
	})

	// 静态 UI：cwd/web 优先，否则使用可执行文件旁的 web/
	webRoot := "web"
	if _, err := os.Stat("web/index.html"); err != nil {
		if exe, err := os.Executable(); err == nil {
			cand := filepath.Join(filepath.Dir(exe), "web")
			if _, err := os.Stat(filepath.Join(cand, "index.html")); err == nil {
				webRoot = cand
			}
		}
	}
	fs := http.FileServer(http.Dir(webRoot))
	mux.HandleFunc("/", func(w http.ResponseWriter, r *http.Request) {
		if r.URL.Path != "/" {
			fs.ServeHTTP(w, r)
			return
		}
		b, err := readFile(filepath.Join(webRoot, "index.html"))
		if err != nil {
			http.Error(w, "web/index.html 缺失", http.StatusInternalServerError)
			return
		}
		w.Header().Set("Content-Type", "text/html; charset=utf-8")
		w.Write(b)
	})

	srv := &http.Server{Addr: fmt.Sprintf("%s:%d", c.HTTPHost, c.HTTPPort), Handler: mux,
		ReadHeaderTimeout: 10 * time.Second}
	return srv
}

var readBufPool = sync.Pool{}

func readFile(path string) ([]byte, error) {
	return os.ReadFile(path)
}

func writeJSON(w http.ResponseWriter, v any) {
	w.Header().Set("Content-Type", "application/json")
	enc := json.NewEncoder(w)
	enc.SetEscapeHTML(false)
	_ = enc.Encode(v)
}
