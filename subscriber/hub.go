// hub.go — 订阅端状态中心：原始遥测环、分析结果、设备、消息日志、WebSocket 广播
package main

import (
	"encoding/json"
	"log"
	"sync"
	"time"
)

type Point struct {
	T float64 `json:"t"`
	V float64 `json:"v"`
}

type SeriesState struct {
	Series  string          `json:"series"`
	Label   string          `json:"label"`
	Unit    string          `json:"unit"`
	Type    string          `json:"type"`
	Count   int64           `json:"count"`
	Last    float64         `json:"last"`
	LastT   float64         `json:"last_t"`
	Points  []Point         `json:"-"` // 环形缓冲（最近 N 点）
	Model   json.RawMessage `json:"-"`
	Stats   json.RawMessage `json:"-"`
	Head    int             `json:"-"`
	Full    bool            `json:"-"`
	maxN    int
	rateWin []float64 // 到达时刻（单调），用于速率估算
}

func (s *SeriesState) push(t, v float64) {
	if s.maxN <= 0 {
		return
	}
	if s.Full {
		s.Points[s.Head] = Point{t, v}
		s.Head = (s.Head + 1) % s.maxN
	} else {
		s.Points = append(s.Points, Point{t, v})
		if len(s.Points) == s.maxN {
			s.Full = true
		}
	}
	s.Count++
	s.Last, s.LastT = v, t
	now := float64(time.Now().UnixNano()) / 1e9
	s.rateWin = append(s.rateWin, now)
	if len(s.rateWin) > 1200 {
		s.rateWin = s.rateWin[len(s.rateWin)-1200:]
	}
}

// history 返回时间升序的最近 limit 点。
func (s *SeriesState) history(limit int) []Point {
	var out []Point
	if s.Full {
		n := len(s.Points)
		if limit > n {
			limit = n
		}
		out = make([]Point, 0, limit)
		start := (s.Head - limit + n) % n
		for i := 0; i < limit; i++ {
			out = append(out, s.Points[(start+i)%n])
		}
	} else {
		if limit > len(s.Points) {
			limit = len(s.Points)
		}
		out = append(out, s.Points[len(s.Points)-limit:]...)
	}
	return out
}

func (s *SeriesState) ratePerMin() float64 {
	if len(s.rateWin) < 2 {
		return 0
	}
	span := s.rateWin[len(s.rateWin)-1] - s.rateWin[0]
	if span <= 0 {
		return 0
	}
	return float64(len(s.rateWin)-1) / span * 60.0
}

type LogEntry struct {
	T     float64 `json:"t"`
	Dir   string  `json:"dir"` // in
	Topic string  `json:"topic"`
	Bytes int     `json:"bytes"`
	Value float64 `json:"value,omitempty"`
}

type Hub struct {
	mu        sync.RWMutex
	series    map[string]*SeriesState
	order     []string
	devices   map[string]json.RawMessage
	health    json.RawMessage
	mqttOK    bool
	logs      []LogEntry
	logN      int
	maxPoints int
	startedAt time.Time
	wsMu      sync.Mutex
	ws        map[*wsClient]struct{}
	totalIn   int64
}

func NewHub(maxPoints, logN int) *Hub {
	return &Hub{
		series: map[string]*SeriesState{}, devices: map[string]json.RawMessage{},
		logs: make([]LogEntry, 0, logN), logN: logN, maxPoints: maxPoints,
		startedAt: time.Now(), ws: map[*wsClient]struct{}{},
	}
}

func (h *Hub) seriesFor(series string) *SeriesState {
	if s, ok := h.series[series]; ok {
		return s
	}
	s := &SeriesState{Series: series, Points: make([]Point, 0, 256), maxN: h.maxPoints, Type: "float"}
	h.series[series] = s
	h.order = append(h.order, series)
	return s
}

func (h *Hub) IngestTelemetry(series string, payload []byte) {
	var m struct {
		Ts    float64 `json:"ts"`
		Value any     `json:"value"`
		Label string  `json:"label"`
		Unit  string  `json:"unit"`
		Type  string  `json:"type"`
	}
	if err := json.Unmarshal(payload, &m); err != nil || m.Ts == 0 {
		return
	}
	v := 0.0
	switch x := m.Value.(type) {
	case float64:
		v = x
	case bool:
		if x {
			v = 1
		}
	case string:
		return
	}
	h.mu.Lock()
	s := h.seriesFor(series)
	if s.Label == "" {
		s.Label, s.Unit, s.Type = m.Label, m.Unit, m.Type
	}
	s.push(m.Ts, v)
	h.totalIn++
	logEntry := LogEntry{T: float64(time.Now().UnixNano()) / 1e9, Dir: "in", Topic: "veglia/" + series, Bytes: len(payload), Value: v}
	h.logs = append(h.logs, logEntry)
	if len(h.logs) > h.logN {
		h.logs = h.logs[len(h.logs)-h.logN:]
	}
	h.mu.Unlock()
	h.broadcast(map[string]any{"type": "sample", "points": map[string][]Point{series: {{m.Ts, v}}}})
	h.broadcast(map[string]any{"type": "log", "entry": logEntry})
}

func (h *Hub) IngestStatus(key string, payload []byte) {
	h.mu.Lock()
	h.devices[key] = json.RawMessage(payload)
	h.mu.Unlock()
	h.broadcast(map[string]any{"type": "device", "key": key, "status": json.RawMessage(payload)})
}

func (h *Hub) IngestAnalyzer(topic, kind string, payload []byte) {
	// topic: veglia/analyzer/{region}/{device}/{metric}/{kind}（6 段）
	series := ""
	parts := splitPath(topic)
	if len(parts) >= 6 {
		series = parts[2] + "/" + parts[3] + "/" + parts[4]
	}
	h.mu.Lock()
	s := h.seriesFor(series)
	if kind == "model" {
		s.Model = json.RawMessage(payload)
	} else if kind == "stats" {
		s.Stats = json.RawMessage(payload)
	} else if kind == "anomaly" {
		var a map[string]any
		_ = json.Unmarshal(payload, &a)
		a["series"] = series
		b, _ := json.Marshal(a)
		payload = b
	}
	h.mu.Unlock()
	h.broadcast(map[string]any{"type": kind, "series": series, "data": json.RawMessage(payload)})
}

func (h *Hub) IngestHealth(payload []byte) {
	h.mu.Lock()
	h.health = json.RawMessage(payload)
	h.mu.Unlock()
	h.broadcast(map[string]any{"type": "analyzer_health", "health": json.RawMessage(payload)})
}

func (h *Hub) SetMqttConnected(ok bool) {
	h.mu.Lock()
	h.mqttOK = ok
	h.mu.Unlock()
}

func (h *Hub) MqttConnected() bool {
	h.mu.RLock()
	defer h.mu.RUnlock()
	return h.mqttOK
}

func splitPath(topic string) []string {
	out := []string{}
	start := 0
	for i := 0; i < len(topic); i++ {
		if topic[i] == '/' {
			out = append(out, topic[start:i])
			start = i + 1
		}
	}
	out = append(out, topic[start:])
	return out
}

// ---------- 查询 ----------
func (h *Hub) State() map[string]any {
	h.mu.RLock()
	defer h.mu.RUnlock()
	series := make([]map[string]any, 0, len(h.order))
	for _, name := range h.order {
		s := h.series[name]
		summary := map[string]any{
			"series": s.Series, "label": s.Label, "unit": s.Unit, "type": s.Type,
			"count": s.Count, "last": s.Last, "last_t": s.LastT, "rate_per_min": round1(s.ratePerMin()),
		}
		if s.Model != nil {
			summary["model"] = json.RawMessage(s.Model)
		}
		if s.Stats != nil {
			summary["stats"] = json.RawMessage(s.Stats)
		}
		series = append(series, summary)
	}
	devices := make([]map[string]any, 0, len(h.devices))
	for k, v := range h.devices {
		devices = append(devices, map[string]any{"key": k, "status": json.RawMessage(v)})
	}
	return map[string]any{
		"series": series, "devices": devices, "health": jsonOrNull(h.health),
		"counters": map[string]any{"ingest_total": h.totalIn, "uptime_s": time.Since(h.startedAt).Seconds()},
	}
}

func (h *Hub) History(series string, limit int) []Point {
	h.mu.RLock()
	s, ok := h.series[series]
	h.mu.RUnlock()
	if !ok {
		return []Point{}
	}
	return s.history(limit)
}

func (h *Hub) Model(series string) json.RawMessage {
	h.mu.RLock()
	defer h.mu.RUnlock()
	if s, ok := h.series[series]; ok && s.Model != nil {
		return s.Model
	}
	return nil
}

func (h *Hub) Logs(limit int) []LogEntry {
	h.mu.RLock()
	defer h.mu.RUnlock()
	if limit > len(h.logs) {
		limit = len(h.logs)
	}
	out := make([]LogEntry, limit)
	copy(out, h.logs[len(h.logs)-limit:])
	// 最新在前
	for i, j := 0, len(out)-1; i < j; i, j = i+1, j-1 {
		out[i], out[j] = out[j], out[i]
	}
	return out
}

func (h *Hub) Snapshot() (series []map[string]any, devices []map[string]any, health json.RawMessage, counters map[string]any) {
	st := h.State()
	return toSeriesList(st["series"]), toDevList(st["devices"]), h.healthOrNil(), st["counters"].(map[string]any)
}

func (h *Hub) healthOrNil() json.RawMessage {
	if h.health == nil {
		return nil
	}
	return h.health
}

func toSeriesList(v any) []map[string]any { return v.([]map[string]any) }
func toDevList(v any) []map[string]any   { return v.([]map[string]any) }

func jsonOrNull(r json.RawMessage) any {
	if r == nil {
		return nil
	}
	return json.RawMessage(r)
}

func round1(v float64) float64 { return float64(int(v*10+0.5)) / 10 }

// ---------- WebSocket 广播 ----------
func (h *Hub) broadcast(msg map[string]any) {
	h.wsMu.Lock()
	clients := make([]*wsClient, 0, len(h.ws))
	for c := range h.ws {
		clients = append(clients, c)
	}
	h.wsMu.Unlock()
	if len(clients) == 0 {
		return
	}
	body, err := json.Marshal(msg)
	if err != nil {
		return
	}
	for _, c := range clients {
		select {
		case c.send <- body:
		default: // 慢客户端丢帧
		}
	}
}

func (h *Hub) wsAdd(c *wsClient)    { h.wsMu.Lock(); h.ws[c] = struct{}{}; h.wsMu.Unlock() }
func (h *Hub) wsRemove(c *wsClient) { h.wsMu.Lock(); delete(h.ws, c); close(c.send); h.wsMu.Unlock() }

type wsClient struct {
	conn interface {
		WriteMessage(int, []byte) error
		Close() error
	}
	send chan []byte
}

var wsLogger = log.New(log.Writer(), "[ws] ", log.LstdFlags)
