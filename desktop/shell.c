/* shell.c — Veglia 桌面套壳（跨平台 webview 原生窗口）
 * 职责：准备临时运行目录（WebView 数据/XDG/HOME 全部重定向到 tmp，退出即删）→
 *       拉起后端 → 等待 HTTP 就绪 → 用 webview 原生窗口加载 UI。
 * 关闭窗口时结束子进程并清理临时目录。
 *
 * 平台约定：
 *   macOS / Linux：本程序是图形化程序（.app / AppImage），启动即打开原生窗口。
 *   Windows：单 exe 二合一（后端以尾部附加方式嵌入，运行时释放到临时目录）。
 *            双击（无控制台）→ 图形窗口；控制台启动 → 命令行语义（仅监听，不打开浏览器）；
 *            --gui 强制打开图形窗口。
 *
 * 用法：veglia-<end>-gui [--backend PATH] [--url URL] [--title T] [--width W] [--height H]
 *                        [--gui] [-- 后端参数...]
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <errno.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <process.h>
#include <direct.h>
#define chdir _chdir
#else
#include <unistd.h>
#include <sys/wait.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <dirent.h>
#endif

#include "webview/webview.h"

static char g_backend[1024];
static char g_url[1024] = "http://127.0.0.1:3881/";
static char g_temp[1024];
static char g_exe_dir[1024];
static char g_end[32] = "publisher";
static char g_runtime[1300];

#ifdef _WIN32
static const char EMBED_MAGIC[16] = "VEGLIAEMBEDDED!";
static const char BACKEND_DIR_MAGIC[16] = "VEGLIAENTRIES!\0\0";
#endif

/* ---------- 临时目录与清理 ---------- */
static void mkdir_p(const char *path) {
#ifdef _WIN32
  CreateDirectoryA(path, NULL);
#else
  mkdir(path, 0700);
#endif
}

static void join_path(char *out, size_t n, const char *a, const char *b) {
  snprintf(out, n, "%s%c%s", a,
#ifdef _WIN32
           '\\',
#else
           '/',
#endif
           b);
}

static int make_temp_dir(void) {
#ifdef _WIN32
  char base[MAX_PATH];
  DWORD n = GetTempPathA(sizeof base, base);
  if (n == 0 || n >= sizeof base) snprintf(base, sizeof base, "C:\\Temp\\");
  snprintf(g_temp, sizeof g_temp, "%sveglia-%lu", base, (unsigned long) GetCurrentProcessId());
  mkdir_p(g_temp);
#else
  const char *t = getenv("TMPDIR");
  if (!t || !*t) t = "/tmp";
  snprintf(g_temp, sizeof g_temp, "%s/veglia-XXXXXX", t);
  if (!mkdtemp(g_temp)) return -1;
#endif
  char sub[1200];
  const char *names[] = {"webkit", "cache", "data", "config", "home", "run", "tmp"};
  for (int i = 0; i < 7; i++) {
    join_path(sub, sizeof sub, g_temp, names[i]);
    mkdir_p(sub);
  }
  return 0;
}

#ifndef _WIN32
static int remove_tree(const char *path) {
  DIR *d = opendir(path);
  if (!d) {
    return unlink(path) == 0 ? 0 : -1;
  }
  struct dirent *e;
  int rc = 0;
  while ((e = readdir(d))) {
    if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    char p[1400];
    join_path(p, sizeof p, path, e->d_name);
    struct stat st;
    if (lstat(p, &st) == 0 && S_ISDIR(st.st_mode)) remove_tree(p);
    else unlink(p);
  }
  closedir(d);
  if (rmdir(path) != 0) rc = -1;
  return rc;
}
#else
static int remove_tree(const char *path) {
  char pat[1400];
  join_path(pat, sizeof pat, path, "*");
  WIN32_FIND_DATAA fd;
  HANDLE h = FindFirstFileA(pat, &fd);
  if (h != INVALID_HANDLE_VALUE) {
    do {
      if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
      char p[1400];
      join_path(p, sizeof p, path, fd.cFileName);
      if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) remove_tree(p);
      else DeleteFileA(p);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
  }
  if (!RemoveDirectoryA(path)) {
    SetFileAttributesA(path, FILE_ATTRIBUTE_NORMAL);
    RemoveDirectoryA(path);
  }
  return 0;
}
#endif

static void cleanup_temp(void) {
  if (!g_temp[0]) return;
#ifdef _WIN32
  for (int i = 0; i < 25; i++) {
    if (remove_tree(g_temp) == 0) break;
    Sleep(120);
  }
  if (GetFileAttributesA(g_temp) != INVALID_FILE_ATTRIBUTES) {
    /* WebView2 子进程可能尚未释放句柄：交给隐藏的 cmd 延迟清理（ping 作延时，不依赖控制台） */
    char cmd[1500];
    snprintf(cmd, sizeof cmd,
             "cmd.exe /c ping -n 3 127.0.0.1 >nul & rmdir /s /q \"%s\"", g_temp);
    STARTUPINFOA si;
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi;
    if (CreateProcessA(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
      CloseHandle(pi.hProcess);
      CloseHandle(pi.hThread);
    }
  }
#else
  remove_tree(g_temp);
#endif
  g_temp[0] = 0;
}

#ifndef _WIN32
/* 把 HOME / XDG / WebView 数据重定向到临时目录，避免在系统里留下文件 */
static void redirect_user_dirs(void) {
  char p[1300];
#define SETENV(k, sub) do { join_path(p, sizeof p, g_temp, sub); \
  setenv(k, p, 1); } while (0)
  SETENV("HOME", "home");
#ifdef __APPLE__
  SETENV("CFFIXED_USER_HOME", "home");
#endif
  SETENV("XDG_CACHE_HOME", "cache");
  SETENV("XDG_DATA_HOME", "data");
  SETENV("XDG_CONFIG_HOME", "config");
  SETENV("XDG_RUNTIME_DIR", "run");
  SETENV("VEGLIA_WEBVIEW_DATA_DIR", "webkit");
  SETENV("TMPDIR", "tmp");
  SETENV("TMP", "tmp");
  SETENV("TEMP", "tmp");
#undef SETENV
}
#endif

/* ---------- 自身路径 / 嵌入后端 ---------- */
static void self_path(char *out, size_t n) {
#ifdef _WIN32
  GetModuleFileNameA(NULL, out, (DWORD) n);
#elif defined(__APPLE__)
  { extern int _NSGetExecutablePath(char *, unsigned *); unsigned sz = (unsigned) n; _NSGetExecutablePath(out, &sz); }
#else
  ssize_t k = readlink("/proc/self/exe", out, n - 1);
  if (k > 0) out[k] = 0; else out[0] = 0;
#endif
}

static void path_dirname(const char *path, char *dir, size_t n) {
  const char *slash = strrchr(path, '/');
  const char *bslash = strrchr(path, '\\');
  if (!slash || (bslash && bslash > slash)) slash = bslash;
  if (!slash) { snprintf(dir, n, "."); return; }
  size_t len = (size_t) (slash - path);
  if (len >= n) len = n - 1;
  memcpy(dir, path, len);
  dir[len] = 0;
  if (!dir[0]) snprintf(dir, n, "/");
}

static void detect_end(const char *path) {
  if (strstr(path, "publisher")) snprintf(g_end, sizeof g_end, "publisher");
  else if (strstr(path, "analyzer")) snprintf(g_end, sizeof g_end, "analyzer");
  else if (strstr(path, "subscriber")) snprintf(g_end, sizeof g_end, "subscriber");
}

static int default_port(const char *end) {
  if (!strcmp(end, "analyzer")) return 3882;
  if (!strcmp(end, "subscriber")) return 3883;
  return 3881;
}

/* Windows 单 exe：尾部格式 [launcher][backend][resources][magic(16)][u64 backend_len][u64 resource_len] */
#ifdef _WIN32
static int read_exact(FILE *f, void *buf, size_t n) { return fread(buf, 1, n, f) == n ? 0 : -1; }

static int extract_file_range(FILE *f, long offset, unsigned long long len, const char *out) {
  if (fseek(f, offset, SEEK_SET) != 0) return -1;
  FILE *o = fopen(out, "wb");
  if (!o) return -1;
  char buf[65536];
  unsigned long long left = len;
  while (left > 0) {
    size_t want = left > sizeof buf ? sizeof buf : (size_t) left;
    size_t got = fread(buf, 1, want, f);
    if (got == 0) break;
    fwrite(buf, 1, got, o);
    left -= got;
  }
  fclose(o);
  return left == 0 ? 0 : -1;
}

static int extract_resources(FILE *f, long offset, unsigned long long len, const char *dir) {
  if (fseek(f, offset, SEEK_SET) != 0) return -1;
  unsigned long long used = 0;
  while (used + 4 <= len) {
    unsigned char b4[4];
    if (read_exact(f, b4, 4) != 0) return -1;
    unsigned int name_len = (unsigned int) b4[0] | ((unsigned int) b4[1] << 8) |
                            ((unsigned int) b4[2] << 16) | ((unsigned int) b4[3] << 24);
    used += 4;
    if (name_len == 0 || name_len > 1024 || used + name_len + 8 > len) return -1;
    char name[1025];
    if (read_exact(f, name, name_len) != 0) return -1;
    name[name_len] = 0;
    used += name_len;
    if (strstr(name, "..") || name[0] == '/' || name[0] == '\\') return -1;
    unsigned char b8[8];
    if (read_exact(f, b8, 8) != 0) return -1;
    unsigned long long dlen = 0;
    for (int i = 0; i < 8; i++) dlen |= ((unsigned long long) b8[i]) << (8 * i);
    used += 8;
    if (used + dlen > len) return -1;
    char path[1600];
    snprintf(path, sizeof path, "%s%c%s", dir,
#ifdef _WIN32
             '\\',
#else
             '/',
#endif
             name);
    /* 逐级创建目录 */
    for (char *q = path + strlen(dir) + 1; *q; q++) {
      if (*q == '/' || *q == '\\') {
        char saved = *q;
        *q = 0;
        mkdir_p(path);
        *q = saved;
      }
    }
    if (dlen > 0) {
      FILE *o = fopen(path, "wb");
      if (!o) return -1;
      char buf[65536];
      unsigned long long left = dlen;
      while (left > 0) {
        size_t want = left > sizeof buf ? sizeof buf : (size_t) left;
        size_t got = fread(buf, 1, want, f);
        if (got == 0) { fclose(o); return -1; }
        fwrite(buf, 1, got, o);
        left -= got;
      }
      fclose(o);
    }
    used += dlen;
  }
  return 0;
}

static int extract_embedded(const char *self, char *backend_out, size_t backend_n,
                            const char *rt_out) {
  FILE *f = fopen(self, "rb");
  if (!f) return -1;
  if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -1; }
  long size = ftell(f);
  if (size < 32) { fclose(f); return -1; }
  unsigned char footer[32];
  if (fseek(f, size - 32, SEEK_SET) != 0) { fclose(f); return -1; }
  if (read_exact(f, footer, 32) != 0) { fclose(f); return -1; }
  if (memcmp(footer, EMBED_MAGIC, 16) != 0) { fclose(f); return -1; }
  unsigned long long blen = 0, rlen = 0;
  for (int i = 0; i < 8; i++) blen |= ((unsigned long long) footer[16 + i]) << (8 * i);
  for (int i = 0; i < 8; i++) rlen |= ((unsigned long long) footer[24 + i]) << (8 * i);
  if (blen == 0 || blen + rlen > (unsigned long long) (size - 32)) { fclose(f); return -1; }
  long rstart = (long) (size - 32 - (long) rlen);
  long bstart = rstart - (long) blen;
  unsigned char hdr[16];
  int dir_backend = 0;
  if (fseek(f, bstart, SEEK_SET) == 0 && read_exact(f, hdr, 16) == 0 &&
      memcmp(hdr, BACKEND_DIR_MAGIC, 16) == 0) {
    dir_backend = 1;
  }
  int rc;
  if (dir_backend) {
    char bdir[1600], bname[64];
    mkdir_p(rt_out);
    snprintf(bdir, sizeof bdir, "%s\\backend", rt_out);
    mkdir_p(bdir);
    rc = extract_resources(f, bstart + 16, blen - 16, bdir);
    snprintf(bname, sizeof bname, "veglia-%s.exe", g_end);
    snprintf(backend_out, backend_n, "%s\\%s", bdir, bname);
  } else {
    rc = extract_file_range(f, bstart, blen, backend_out);
  }
  if (rc == 0 && rlen > 0) {
    mkdir_p(rt_out);
    rc = extract_resources(f, rstart, rlen, rt_out);
  }
  fclose(f);
  return rc;
}
#endif /* _WIN32 */

/* ---------- 进程管理 ---------- */
#ifdef _WIN32
static PROCESS_INFORMATION g_proc;
static int g_spawned = 0;

static int spawn_backend(const char *exe, char *const extra[], int nextra) {
  char cmd[4096];
  snprintf(cmd, sizeof cmd, "\"%s\"", exe);
  for (int i = 0; i < nextra; i++) {
    strncat(cmd, " ", sizeof(cmd) - strlen(cmd) - 1);
    if (strchr(extra[i], ' ') || strchr(extra[i], '\t')) {
      strncat(cmd, "\"", sizeof(cmd) - strlen(cmd) - 1);
      strncat(cmd, extra[i], sizeof(cmd) - strlen(cmd) - 1);
      strncat(cmd, "\"", sizeof(cmd) - strlen(cmd) - 1);
    } else {
      strncat(cmd, extra[i], sizeof(cmd) - strlen(cmd) - 1);
    }
  }
  STARTUPINFOA si;
  ZeroMemory(&si, sizeof si);
  si.cb = sizeof si;
  ZeroMemory(&g_proc, sizeof g_proc);
  if (!CreateProcessA(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &g_proc)) return -1;
  g_spawned = 1;
  return 0;
}
static void kill_backend(void) {
  if (g_spawned) {
    TerminateProcess(g_proc.hProcess, 0);
    WaitForSingleObject(g_proc.hProcess, 2000);
    CloseHandle(g_proc.hProcess);
    CloseHandle(g_proc.hThread);
    g_spawned = 0;
  }
}
#else
static pid_t g_pid = -1;
static int spawn_backend(const char *exe, char *const extra[], int nextra) {
  g_pid = fork();
  if (g_pid < 0) return -1;
  if (g_pid == 0) {
    char *args[64];
    int n = 0;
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
  if (g_pid > 0) {
    kill(g_pid, SIGTERM);
    waitpid(g_pid, NULL, 0);
    g_pid = -1;
  }
}
static void on_term(int sig) {
  (void) sig;
  kill_backend();
  cleanup_temp();
  _exit(0);
}
static void cleanup_atexit(void) {
  kill_backend();
  cleanup_temp();
}
#endif

static void url_host_port(const char *url, char *host, size_t hn, int *port) {
  const char *p = strstr(url, "://");
  p = p ? p + 3 : url;
  const char *slash = strchr(p, '/');
  const char *end = slash ? slash : p + strlen(p);
  const char *colon = memchr(p, ':', (size_t) (end - p));
  if (colon) {
    size_t n = (size_t) (colon - p);
    if (n >= hn) n = hn - 1;
    memcpy(host, p, n);
    host[n] = 0;
    *port = atoi(colon + 1);
  } else {
    size_t n = (size_t) (end - p);
    if (n >= hn) n = hn - 1;
    memcpy(host, p, n);
    host[n] = 0;
    *port = 80;
  }
}

static int tcp_ready(const char *host, int port) {
#ifdef _WIN32
  static int wsa_ready = 0;
  if (!wsa_ready) {
    WSADATA d;
    if (WSAStartup(MAKEWORD(2, 2), &d) != 0) return 0;
    wsa_ready = 1;
  }
#endif
  struct sockaddr_in addr;
  memset(&addr, 0, sizeof addr);
  addr.sin_family = AF_INET;
  addr.sin_port = htons((unsigned short) port);
  if (inet_pton(AF_INET, host, &addr.sin_addr) != 1) {
    if (!strcmp(host, "localhost")) addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    else return 0;
  }
  int s = (int) socket(AF_INET, SOCK_STREAM, 0);
  if (s < 0) return 0;
#ifdef _WIN32
  u_long nb = 1;
  ioctlsocket(s, FIONBIO, &nb);
#else
  int fl = fcntl(s, F_GETFL, 0);
  fcntl(s, F_SETFL, fl | O_NONBLOCK);
#endif
  int ok = 0;
  if (connect(s, (struct sockaddr *) &addr, sizeof addr) == 0) {
    ok = 1;
  } else {
    fd_set wf;
    FD_ZERO(&wf);
    FD_SET(s, &wf);
    struct timeval tv;
    tv.tv_sec = 0;
    tv.tv_usec = 150 * 1000;
    if (select(s + 1, NULL, &wf, NULL, &tv) > 0) {
      int err = 0;
#ifdef _WIN32
      int el = sizeof err;
#else
      socklen_t el = sizeof err;
#endif
      if (getsockopt(s, SOL_SOCKET, SO_ERROR, (char *) &err, &el) == 0 && err == 0) ok = 1;
    }
  }
#ifdef _WIN32
  closesocket(s);
#else
  close(s);
#endif
  return ok;
}

/* 轮询后端端口就绪（纯套接字，无外部依赖） */
static int wait_ready(const char *url, int timeout_ms) {
  char host[256];
  int port = 0;
  url_host_port(url, host, sizeof host, &port);
  for (int t = 0; t < timeout_ms; t += 100) {
    if (tcp_ready(host, port)) return 0;
#ifdef _WIN32
    Sleep(100);
#else
    usleep(100 * 1000);
#endif
  }
  return -1;
}

static void open_in_browser(const char *url) {
#ifdef _WIN32
  ShellExecuteA(NULL, "open", url, NULL, NULL, SW_SHOWNORMAL);
#elif defined(__APPLE__)
  char c[1200];
  snprintf(c, sizeof c, "open '%s' >/dev/null 2>&1 &", url);
  system(c);
#else
  char c[1200];
  snprintf(c, sizeof c, "xdg-open '%s' >/dev/null 2>&1 &", url);
  system(c);
#endif
}

/* 在 GUI 模式下运行后端：可选分析端数据目录 */
static int spawn_gui_backend(char *const passthru[], int npass) {
  char *args[80];
  int n = 0;
  for (int i = 0; i < npass && n < 70; i++) args[n++] = passthru[i];
  static char data_arg[1300];
  static char data_flag[32] = "--data-dir";
  if (!strcmp(g_end, "analyzer")) {
    join_path(data_arg, sizeof data_arg, g_temp, "data");
    args[n++] = data_flag;
    args[n++] = data_arg;
  }
  args[n] = NULL;
  return spawn_backend(g_backend, args, n);
}

static void prepare_runtime_dir(void) {
  char self[1024];
  self_path(self, sizeof self);
  path_dirname(self, g_exe_dir, sizeof g_exe_dir);
  detect_end(self);
  if (strcmp(g_end, "publisher") && strcmp(g_end, "analyzer") && strcmp(g_end, "subscriber"))
    detect_end(g_exe_dir);

  const char *rt = g_runtime[0] ? g_runtime : getenv("VEGLIA_RUNTIME_DIR");
#ifdef __APPLE__
  /* .app：工作目录切到 Contents/Resources（examples 所在处） */
  char res[1200];
  snprintf(res, sizeof res, "%s/../Resources", g_exe_dir);
  struct stat st;
  if (!rt || !*rt) {
    if (stat(res, &st) == 0 && S_ISDIR(st.st_mode)) rt = res;
  }
#endif
#if defined(__APPLE__) || defined(_WIN32)
  if (!rt || !*rt) rt = g_exe_dir;
#endif
  /* Linux：未指定运行目录时沿用启动 cwd（AppImage 的 AppRun 已切到资源目录） */
  if (rt && *rt && chdir(rt) != 0) { /* 保持原工作目录 */ }
}

#ifdef _WIN32
/* 双击启动时控制台只属于本进程；从终端启动时还包含 cmd/powershell 等父进程 */
static int launched_from_console(void) {
  DWORD pids[8];
  DWORD n = GetConsoleProcessList(pids, 8);
  return n > 1;
}
#endif

int main(int argc, char **argv) {
  const char *backend = getenv("VEGLIA_BACKEND");
  const char *title = "Veglia";
  const char *url_env = getenv("VEGLIA_URL");
  if (url_env && *url_env) snprintf(g_url, sizeof g_url, "%s", url_env);
  int width = 1280, height = 860;
  int force_gui = 0;
  int url_set = (url_env && *url_env);

  char *passthru[64];
  int npass = 0;
  int dashdash = -1;
  for (int i = 1; i < argc; i++) {
    if (!strncmp(argv[i], "-psn_", 5)) continue; /* Finder 启动参数 */
    if (!strcmp(argv[i], "--")) { dashdash = i + 1; break; }
    if (!strcmp(argv[i], "--backend") && i + 1 < argc) backend = argv[++i];
    else if (!strcmp(argv[i], "--url") && i + 1 < argc) {
      snprintf(g_url, sizeof g_url, "%s", argv[++i]);
      url_set = 1;
    }
    else if (!strcmp(argv[i], "--title") && i + 1 < argc) title = argv[++i];
    else if (!strcmp(argv[i], "--width") && i + 1 < argc) width = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--height") && i + 1 < argc) height = atoi(argv[++i]);
#ifdef _WIN32
    else if (!strcmp(argv[i], "--gui")) force_gui = 1;
#endif
    else { if (npass < 60) passthru[npass++] = argv[i]; }
  }
  if (dashdash > 0) for (int i = dashdash; i < argc && npass < 60; i++) passthru[npass++] = argv[i];

  char self[1024];
  self_path(self, sizeof self);
  path_dirname(self, g_exe_dir, sizeof g_exe_dir);
  detect_end(self);
#ifdef _WIN32
  {
    const char *cur = getenv("VEGLIA_SAMPLE_DIR");
    char exdir[1300], probe[1400];
    join_path(exdir, sizeof exdir, g_exe_dir, "examples");
    join_path(probe, sizeof probe, exdir, "temperature.txt");
    if ((!cur || !*cur) && GetFileAttributesA(probe) != INVALID_FILE_ATTRIBUTES) {
      _putenv_s("VEGLIA_SAMPLE_DIR", exdir);
    }
  }
#endif

  /* 启动决策 */
  int want_gui;
#ifdef _WIN32
  if (force_gui) want_gui = 1;
  else if (GetConsoleWindow() == NULL) want_gui = 1;       /* 无控制台 → 图形界面 */
  else if (!launched_from_console()) {                     /* 双击：独占控制台 → 隐藏并进入图形界面 */
    ShowWindow(GetConsoleWindow(), SW_HIDE);
    FreeConsole();
    want_gui = 1;
  } else want_gui = 0;                                     /* 控制台 → 命令行语义（仅监听） */
#else
  want_gui = 1;
  (void) force_gui;
#endif

  if (make_temp_dir() != 0) {
    fprintf(stderr, "[shell] 无法创建临时目录\n");
    return 1;
  }
#ifdef _WIN32
  {
    char wv[1300], tp[1300], p[1300];
    join_path(wv, sizeof wv, g_temp, "webkit");
    join_path(tp, sizeof tp, g_temp, "tmp");
    _putenv_s("VEGLIA_WEBVIEW_DATA_DIR", wv);
    _putenv_s("TMP", tp);
    _putenv_s("TEMP", tp);
#define SETWIN(k, sub) do { join_path(p, sizeof p, g_temp, sub); _putenv_s(k, p); } while (0)
    SETWIN("LOCALAPPDATA", "data");
    SETWIN("APPDATA", "config");
    SETWIN("USERPROFILE", "home");
    SETWIN("HOME", "home");
#undef SETWIN
  }
#else
  redirect_user_dirs();
  signal(SIGINT, on_term);
  signal(SIGTERM, on_term);
#endif

  /* Windows 单 exe：若自身尾部嵌入了后端，释放到临时目录 */
  if (!backend || !*backend) {
#ifdef _WIN32
    static char embedded_backend[1300];
    char ext_path[1300], rt_path[1300];
    char bname[64];
    snprintf(bname, sizeof bname, "veglia-%s.exe", g_end);
    join_path(ext_path, sizeof ext_path, g_temp, bname);
    join_path(rt_path, sizeof rt_path, g_temp, "rt");
    snprintf(embedded_backend, sizeof embedded_backend, "%s", ext_path);
    if (extract_embedded(self, embedded_backend, sizeof embedded_backend, rt_path) == 0) {
      backend = embedded_backend;
      snprintf(g_runtime, sizeof g_runtime, "%s", rt_path);
    }
#endif
  }
  if (!backend || !*backend) {
    /* 自动推断：同目录的 veglia-<end>（目录型后端优先 veglia-<end>/veglia-<end>） */
    static char guessed[1024];
    const char *ends[] = {"publisher", "analyzer", "subscriber"};
    for (int i = 0; i < 3 && (!backend || !*backend); i++) {
      for (int k = 0; k < 3 && (!backend || !*backend); k++) {
        char cand[1200];
#ifdef _WIN32
        if (k == 2) snprintf(cand, sizeof cand, "%s\\veglia-%s-server.exe", g_exe_dir, ends[i]);
        else if (k == 1) snprintf(cand, sizeof cand, "%s\\veglia-%s.exe", g_exe_dir, ends[i]);
        else snprintf(cand, sizeof cand, "%s\\veglia-%s\\veglia-%s.exe", g_exe_dir, ends[i], ends[i]);
        if (GetFileAttributesA(cand) == INVALID_FILE_ATTRIBUTES) continue;
#else
        if (k == 2) snprintf(cand, sizeof cand, "%s/veglia-%s-server", g_exe_dir, ends[i]);
        else if (k == 1) snprintf(cand, sizeof cand, "%s/veglia-%s", g_exe_dir, ends[i]);
        else snprintf(cand, sizeof cand, "%s/veglia-%s/veglia-%s", g_exe_dir, ends[i], ends[i]);
        struct stat st;
        if (stat(cand, &st) != 0 || !S_ISREG(st.st_mode)) continue;
#endif
        if (!strcmp(cand, self)) continue;
        snprintf(guessed, sizeof guessed, "%s", cand);
        backend = guessed;
      }
    }
  }
  if (!backend || !*backend) {
    fprintf(stderr, "[shell] 需要 --backend 或 VEGLIA_BACKEND\n");
    cleanup_temp();
    return 2;
  }
  snprintf(g_backend, sizeof g_backend, "%s", backend);
  detect_end(g_backend);
  if (!strcmp(title, "Veglia")) {
    if (!strcmp(g_end, "publisher")) title = "Veglia Publisher";
    else if (!strcmp(g_end, "analyzer")) title = "Veglia Analyzer";
    else if (!strcmp(g_end, "subscriber")) title = "Veglia Subscriber";
  }
  if (!url_set) {
    int port = default_port(g_end);
    const char *ep = getenv("VEGLIA_HTTP_PORT");
    if (!ep || !*ep) ep = getenv("HTTP_PORT");
    for (int i = 0; i + 1 < npass; i++) {
      if (!strcmp(passthru[i], "--port")) ep = passthru[i + 1];
    }
    if (ep && atoi(ep) > 0) port = atoi(ep);
    snprintf(g_url, sizeof g_url, "http://127.0.0.1:%d/", port);
  }

  prepare_runtime_dir();

#ifdef _WIN32
  /* 控制台形态：直接运行后端（透传参数），结束后清理临时目录 */
  if (!want_gui) {
    char cmd[4096];
    snprintf(cmd, sizeof cmd, "\"%s\"", g_backend);
    for (int i = 0; i < npass; i++) {
      strncat(cmd, " ", sizeof(cmd) - strlen(cmd) - 1);
      if (strchr(passthru[i], ' ') || strchr(passthru[i], '\t')) {
        strncat(cmd, "\"", sizeof(cmd) - strlen(cmd) - 1);
        strncat(cmd, passthru[i], sizeof(cmd) - strlen(cmd) - 1);
        strncat(cmd, "\"", sizeof(cmd) - strlen(cmd) - 1);
      } else {
        strncat(cmd, passthru[i], sizeof(cmd) - strlen(cmd) - 1);
      }
    }
    STARTUPINFOA si;
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    PROCESS_INFORMATION pi;
    if (!CreateProcessA(NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
      cleanup_temp();
      return 1;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    cleanup_temp();
    return (int) code;
  }
#endif

#ifndef _WIN32
  atexit(cleanup_atexit);
#endif
  if (spawn_gui_backend(passthru, npass) != 0) {
    fprintf(stderr, "[shell] 无法启动后端 %s\n", g_backend);
    cleanup_temp();
    return 1;
  }
  if (wait_ready(g_url, 60000) != 0) {
    fprintf(stderr, "[shell] 后端未就绪，改为用默认浏览器打开\n");
    open_in_browser(g_url);
    kill_backend();
    cleanup_temp();
    return 1;
  }

  webview_t w = webview_create(0, NULL);
  if (!w) {
    fprintf(stderr, "[shell] webview 创建失败，改用默认浏览器\n");
    open_in_browser(g_url);
    kill_backend();
    cleanup_temp();
    return 0;
  }
  webview_set_title(w, title);
  webview_set_size(w, width, height, WEBVIEW_HINT_NONE);
  webview_navigate(w, g_url);
  webview_run(w);
  webview_destroy(w);
  kill_backend();
  cleanup_temp();
  return 0;
}
