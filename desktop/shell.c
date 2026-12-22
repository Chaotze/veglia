/* shell.c — Veglia 桌面套壳（跨平台 webview 原生窗口）
 * 职责：拉起同目录后端可执行文件 → 等待 HTTP 就绪 → 用 webview 原生窗口加载 UI。
 * 关闭窗口时结束子进程。无头模式（--no-gui）直接透传给后端，不创建窗口。
 *
 * 用法：veglia-<end>-gui [--backend PATH] [--url URL] [--title T] [--width W] [--height H] [-- 后端参数...]
 *   或通过环境变量 VEGLIA_BACKEND / VEGLIA_URL / VEGLIA_GUI=0
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <errno.h>
#ifdef _WIN32
#include <windows.h>
#include <process.h>
#else
#include <unistd.h>
#include <sys/wait.h>
#include <sys/stat.h>
#endif

#include "webview/webview.h"

static char g_backend[1024];
static char g_url[1024] = "http://127.0.0.1:3881/";

/* ---------- 进程管理 ---------- */
#ifdef _WIN32
static PROCESS_INFORMATION g_proc;
static int g_spawned = 0;

static int spawn_backend(const char *exe, char *const extra[], int nextra) {
  char cmd[4096];
  snprintf(cmd, sizeof cmd, "\"%s\"", exe);
  for (int i = 0; i < nextra; i++) {
    strncat(cmd, " ", sizeof(cmd) - strlen(cmd) - 1);
    strncat(cmd, extra[i], sizeof(cmd) - strlen(cmd) - 1);
  }
  STARTUPINFOA si; ZeroMemory(&si, sizeof si); si.cb = sizeof si;
  ZeroMemory(&g_proc, sizeof g_proc);
  if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &g_proc)) return -1;
  g_spawned = 1;
  return 0;
}
static void kill_backend(void) {
  if (g_spawned) { TerminateProcess(g_proc.hProcess, 0); CloseHandle(g_proc.hProcess); CloseHandle(g_proc.hThread); g_spawned = 0; }
}
#else
static pid_t g_pid = -1;
static int spawn_backend(const char *exe, char *const extra[], int nextra) {
  g_pid = fork();
  if (g_pid < 0) return -1;
  if (g_pid == 0) {
    char *args[64]; int n = 0;
    args[n++] = (char *) exe;
    for (int i = 0; i < nextra && n < 62; i++) args[n++] = extra[i];
    args[n] = NULL;
    execv(exe, args);
    fprintf(stderr, "[shell] execv 失败 %s: %s\n", exe, strerror(errno));
    _exit(127);
  }
  return 0;
}
static void kill_backend(void) {
  if (g_pid > 0) { kill(g_pid, SIGTERM); waitpid(g_pid, NULL, 0); g_pid = -1; }
}
#endif

/* 轮询 HTTP 就绪 */
static int wait_ready(const char *url, int timeout_ms) {
  char health[1100];
  snprintf(health, sizeof health, "%sapi/health", url);
  char cmd[1400];
  for (int t = 0; t < timeout_ms; t += 100) {
#ifdef _WIN32
    Sleep(100);
    snprintf(cmd, sizeof cmd, "powershell -Command \"try{(Invoke-WebRequest -UseBasicParsing -TimeoutSec 1 %s).StatusCode}catch{exit 1}\" >/dev/null 2>&1", health);
#else
    usleep(100 * 1000);
    snprintf(cmd, sizeof cmd, "curl -s -o /dev/null -m 1 %s", health);
#endif
    if (system(cmd) == 0) return 0;
  }
  return -1;
}

static void open_in_browser(const char *url) {
#ifdef _WIN32
  ShellExecuteA(NULL, "open", url, NULL, NULL, SW_SHOWNORMAL);
#elif defined(__APPLE__)
  char c[1100]; snprintf(c, sizeof c, "open '%s' >/dev/null 2>&1 &", url); system(c);
#else
  char c[1100]; snprintf(c, sizeof c, "xdg-open '%s' >/dev/null 2>&1 &", url); system(c);
#endif
}

int main(int argc, char **argv) {
  const char *backend = getenv("VEGLIA_BACKEND");
  const char *title = "Veglia";
  const char *url_env = getenv("VEGLIA_URL");
  if (url_env && *url_env) snprintf(g_url, sizeof g_url, "%s", url_env);
  int width = 1280, height = 860;
  int gui_mode = -1;  /* -1 未指定；1 强制 GUI；0 强制无头 */
  if (getenv("VEGLIA_GUI")) { if (!strcmp(getenv("VEGLIA_GUI"), "0")) gui_mode = 0; else gui_mode = 1; }

  /* 后端参数（透传） */
  char *passthru[64]; int npass = 0;
  int dashdash = -1;
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--")) { dashdash = i + 1; break; }
    if (!strcmp(argv[i], "--backend") && i + 1 < argc) backend = argv[++i];
    else if (!strcmp(argv[i], "--url") && i + 1 < argc) snprintf(g_url, sizeof g_url, "%s", argv[++i]);
    else if (!strcmp(argv[i], "--title") && i + 1 < argc) title = argv[++i];
    else if (!strcmp(argv[i], "--width") && i + 1 < argc) width = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--height") && i + 1 < argc) height = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--no-gui")) gui_mode = 0;
    else if (!strcmp(argv[i], "--gui")) gui_mode = 1;
    else { if (npass < 60) passthru[npass++] = argv[i]; }
  }
  if (dashdash > 0) for (int i = dashdash; i < argc && npass < 60; i++) passthru[npass++] = argv[i];

  if (!backend || !*backend) {
    /* 自动推断：同目录的 veglia-<end>（把本程序名末尾的 -shell/-gui 去掉） */
    static char guessed[1024];
#ifdef _WIN32
    GetModuleFileNameA(NULL, guessed, sizeof guessed);
#elif defined(__APPLE__)
    { extern int _NSGetExecutablePath(char *, unsigned *); unsigned sz = sizeof guessed; _NSGetExecutablePath(guessed, &sz); }
#else
    { ssize_t n = readlink("/proc/self/exe", guessed, sizeof guessed - 1); if (n > 0) guessed[n] = 0; }
#endif
    char *slash = strrchr(guessed, '/');
    char *bslash = strrchr(guessed, '\\');
    if (!slash || (bslash && bslash > slash)) slash = bslash;
    if (slash) {
      char dir[1024]; size_t dl = (size_t)(slash - guessed) + 1;
      memcpy(dir, guessed, dl); dir[dl] = 0;
      /* 优先 veglia-<end>-server（二合一后端），其次 veglia-<end>；跳过自身避免递归 */
      const char *ends[] = {"publisher", "analyzer", "subscriber"};
      for (int i = 0; i < 3 && !backend; i++) {
        const char *suffixes[] = {"-server", ""};
        for (int k = 0; k < 2 && !backend; k++) {
          char cand[1100];
#ifdef _WIN32
          snprintf(cand, sizeof cand, "%sveglia-%s%s.exe", dir, ends[i], suffixes[k]);
          if (GetFileAttributesA(cand) == INVALID_FILE_ATTRIBUTES) continue;
#else
          snprintf(cand, sizeof cand, "%sveglia-%s%s", dir, ends[i], suffixes[k]);
          struct stat st; if (stat(cand, &st) != 0) continue;
#endif
          if (!strcmp(cand, guessed)) continue;  /* 自身，跳过 */
          backend = cand;
        }
      }
    }
  }
  if (!backend || !*backend) { fprintf(stderr, "[shell] 需要 --backend 或 VEGLIA_BACKEND\n"); return 2; }
  snprintf(g_backend, sizeof g_backend, "%s", backend);

  /* 二合一启动决策：显式 --gui/--no-gui 优先；
   * Windows 下“有无控制台”决定（双击无控制台→GUI 窗口；终端有控制台→无头）；
   * 其他平台默认 GUI。终端里想强开桌面窗口：加 --gui。 */
  int want_gui;
  if (gui_mode >= 0) {
    want_gui = (gui_mode == 1);
  } else {
#ifdef _WIN32
    want_gui = (GetConsoleWindow() == NULL);
#else
    want_gui = 1;
#endif
  }

  /* 无头：直接 exec 后端（透传参数） */
  if (!want_gui) {
#ifdef _WIN32
    char cmd[4096]; snprintf(cmd, sizeof cmd, "\"%s\"", g_backend);
    for (int i = 0; i < npass; i++) { strncat(cmd, " ", sizeof(cmd)-strlen(cmd)-1); strncat(cmd, passthru[i], sizeof(cmd)-strlen(cmd)-1); }
    STARTUPINFOA si; ZeroMemory(&si, sizeof si); si.cb = sizeof si; PROCESS_INFORMATION pi;
    if (!CreateProcessA(NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) return 1;
    WaitForSingleObject(pi.hProcess, INFINITE); return 0;
#else
    char *args[66]; int n = 0; args[n++] = (char *) g_backend;
    for (int i = 0; i < npass && n < 64; i++) args[n++] = passthru[i];
    args[n] = NULL; execv(g_backend, args); perror("execv"); return 1;
#endif
  }

  if (spawn_backend(g_backend, passthru, npass) != 0) { fprintf(stderr, "[shell] 无法启动后端 %s\n", g_backend); return 1; }
  if (wait_ready(g_url, 20000) != 0) {
    fprintf(stderr, "[shell] 后端未就绪，改为用默认浏览器打开\n");
    open_in_browser(g_url);
    kill_backend();
    return 1;
  }

  webview_t w = webview_create(0, NULL);
  if (!w) { fprintf(stderr, "[shell] webview 创建失败，改用默认浏览器\n"); open_in_browser(g_url); kill_backend(); return 0; }
  webview_set_title(w, title);
  webview_set_size(w, width, height, WEBVIEW_HINT_NONE);
  webview_navigate(w, g_url);
  webview_run(w);
  webview_destroy(w);
  kill_backend();
  return 0;
}
