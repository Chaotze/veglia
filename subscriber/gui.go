// gui.go — 服务就绪后在默认浏览器打开 UI（--no-webui / VEGLIA_WEBUI=0，兼容 VEGLIA_GUI=0 关闭）
package main

import (
	"fmt"
	"net/http"
	"os"
	"os/exec"
	"runtime"
	"strconv"
	"strings"
	"time"
)

// guiEnabled 解析 WebUI 自动打开开关：CLI > 环境变量 > 默认开启
func guiEnabled(noWebUI, forceGUI bool) bool {
	if noWebUI {
		return false
	}
	if forceGUI {
		return true
	}
	if v, ok := os.LookupEnv("VEGLIA_WEBUI"); ok {
		switch strings.ToLower(strings.TrimSpace(v)) {
		case "0", "false", "no", "off":
			return false
		}
	}
	if v, ok := os.LookupEnv("VEGLIA_GUI"); ok {
		switch strings.ToLower(strings.TrimSpace(v)) {
		case "0", "false", "no", "off":
			return false
		}
	}
	return true
}

// openBrowser 用系统默认浏览器打开 url
func openBrowser(url string) error {
	switch runtime.GOOS {
	case "darwin":
		return exec.Command("open", url).Start()
	case "windows":
		return exec.Command("cmd", "/c", "start", "", url).Start()
	default:
		return exec.Command("xdg-open", url).Start()
	}
}

// waitAndOpen 轮询 /api/health 就绪后打开浏览器
func waitAndOpen(host string, port int) {
	h := host
	if h == "" || h == "0.0.0.0" || h == "::" {
		h = "127.0.0.1"
	}
	url := "http://" + h + ":" + strconv.Itoa(port) + "/"
	client := &http.Client{Timeout: time.Second}
	for i := 0; i < 150; i++ {
		if resp, err := client.Get(url + "api/health"); err == nil {
			resp.Body.Close()
			break
		}
		time.Sleep(100 * time.Millisecond)
	}
	if err := openBrowser(url); err != nil {
		fmt.Fprintf(os.Stderr, "[gui] 打开浏览器失败：%v\n", err)
		return
	}
	fmt.Fprintf(os.Stderr, "[gui] 已在默认浏览器打开 %s\n", url)
}
