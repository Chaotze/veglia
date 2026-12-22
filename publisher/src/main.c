// main.c — 发布端入口：参数解析、事件循环线程、WebUI 自动打开
#include "app.h"
#include "conf.h"
#include <getopt.h>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>
#ifdef _WIN32
#include <windows.h>
#endif

static struct mg_mgr s_mgr;

static void *worker_loop(void *arg) {
  (void) arg;
  while (!g_stop) {
    app_tick(now_ms());
    mqtt_tick();
    mg_mgr_poll(&s_mgr, 20);
  }
  return NULL;
}

static void on_signal(int sig) {
  (void) sig;
  g_stop = 1;
}

// 环境变量统一 VEGLIA_ 前缀，兼容旧的无前缀写法
static const char *env_compat(const char *name) {
  char key[64];
  snprintf(key, sizeof key, "VEGLIA_%s", name);
  const char *e = getenv(key);
  if (e && *e) return e;
  e = getenv(name);
  return (e && *e) ? e : NULL;
}

// 分层解析：CLI（显式给出）> 环境变量 > INI > 默认值
static const char *resolve_str(const char *cli, const char *env_name, const char *section, const char *key,
                               const char *def) {
  if (cli && *cli) return cli;
  const char *e = env_compat(env_name);
  if (e && *e) return e;
  const char *v = conf_get(section, key);
  if (v && *v) return v;
  return def;
}

static long resolve_int(const char *cli, const char *env_name, const char *section, const char *key, long def) {
  const char *s = resolve_str(cli, env_name, section, key, NULL);
  return s && *s ? atol(s) : def;
}

// 可执行文件所在目录（末尾不含分隔符）
static int exe_dir(char *out, size_t n) {
  char self[1024];
  self[0] = 0;
#ifdef _WIN32
  if (GetModuleFileNameA(NULL, self, (DWORD) sizeof self) == 0) return -1;
#elif defined(__APPLE__)
  {
    extern int _NSGetExecutablePath(char *, unsigned *);
    unsigned sz = (unsigned) sizeof self;
    if (_NSGetExecutablePath(self, &sz) != 0) return -1;
  }
#else
  {
    ssize_t k = readlink("/proc/self/exe", self, sizeof self - 1);
    if (k <= 0) return -1;
    self[k] = 0;
  }
#endif
  char *slash = strrchr(self, '/');
  char *bslash = strrchr(self, '\\');
  if (!slash || (bslash && bslash > slash)) slash = bslash;
  if (!slash) return -1;
  *slash = 0;
  snprintf(out, n, "%s", self);
  return 0;
}

// 发布包中可执行文件旁边的 web/（源码/容器内仍以 cwd 的 web/ 为准）
static int exe_relative_web(char *out, size_t n) {
  char dir[1024], cand[1200], idx[1300];
  if (exe_dir(dir, sizeof dir) != 0) return -1;
  snprintf(cand, sizeof cand, "%s%cweb", dir,
#ifdef _WIN32
           '\\'
#else
           '/'
#endif
  );
  snprintf(idx, sizeof idx, "%s%cindex.html", cand,
#ifdef _WIN32
           '\\'
#else
           '/'
#endif
  );
  if (access(idx, R_OK) != 0) return -1;
  snprintf(out, n, "%s", cand);
  return 0;
}

// 源码布局：可执行文件在 publisher/build*/ 下，web 位于 ../../publisher/web（或 ../web）
static int exe_relative_web2(char *out, size_t n) {
  char dir[1024], cand[1200], idx[1300];
  if (exe_dir(dir, sizeof dir) != 0) return -1;
  const char *ups[] = {"../../publisher/web", "../web", "../../web"};
  for (int i = 0; i < 3; i++) {
    snprintf(cand, sizeof cand, "%s%c%s", dir,
#ifdef _WIN32
             '\\',
#else
             '/',
#endif
             ups[i]);
    snprintf(idx, sizeof idx, "%s%cindex.html", cand,
#ifdef _WIN32
             '\\'
#else
             '/'
#endif
    );
    if (access(idx, R_OK) == 0) {
      // 解析 ".."：mongoose 的静态服务会拒绝含 ".." 的根路径
      char resolved[2048];
#ifdef _WIN32
      if (_fullpath(resolved, cand, sizeof resolved)) {
#else
      if (realpath(cand, resolved)) {
#endif
        snprintf(out, n, "%s", resolved);
      } else {
        snprintf(out, n, "%s", cand);
      }
      return 0;
    }
  }
  return -1;
}

static int find_sample_dir(const char *explicit_dir, char *out, size_t n) {
  const char *cands[6];
  int nc = 0;
  if (explicit_dir && *explicit_dir) {
    cands[nc++] = explicit_dir;
  } else {
    const char *e = env_compat("SAMPLE_DIR");
    if (e && *e) cands[nc++] = e;
    cands[nc++] = "examples";
    cands[nc++] = "../examples";
    cands[nc++] = "../../examples";
    cands[nc++] = "/app/examples";
    static char exdir[1200];
    char dir[1024];
    if (exe_dir(dir, sizeof dir) == 0) {
      snprintf(exdir, sizeof exdir, "%s%cexamples", dir,
#ifdef _WIN32
               '\\'
#else
               '/'
#endif
      );
      cands[nc++] = exdir;
    }
  }
  for (int i = 0; i < nc; i++) {
    char p[1024];
    snprintf(p, sizeof p, "%s/temperature.txt", cands[i]);
    if (access(p, R_OK) == 0) {
      snprintf(out, n, "%s", cands[i]);
      return 0;
    }
  }
  return -1;
}

static void usage(void) {
  fprintf(stderr,
          "Veglia 发布端（MQTT 5）v%s\n"
          "用法: publisher [选项]\n"
          "  --port N          HTTP/WS 端口（默认 3881，或 VEGLIA_HTTP_PORT）\n"
          "  --broker URL      MQTT 地址（默认 mqtt://127.0.0.1:1883，或 VEGLIA_MQTT_URL）\n"
          "  --region R        区域（默认 campus-a，或 VEGLIA_REGION）\n"
          "  --device D        设备（默认 pub-01，或 VEGLIA_DEVICE）\n"
          "  --mode M          启动模式 generate|sample|idle（默认 generate，或 VEGLIA_PUB_MODE）\n"
          "  --tick-ms N       采样周期（默认 1000）\n"
          "  --metrics CSV     启用的指标 id 列表（逗号分隔）\n"
          "  --seed N          生成器随机种子\n"
          "  --root DIR        Web 静态目录（默认 web）\n"
          "  --sample-dir DIR  样本数据目录（默认自动查找 examples/）\n"
          "  --no-webui        不自动打开浏览器（Web 服务仍监听）\n"
          "  --no-autostart    启动后不自动开始发布\n"
          "配置优先级：命令行 > 环境变量 > publisher.ini > veglia.ini > 默认值\n",
          VEGLIA_VERSION);
}

int main(int argc, char **argv) {
  const char *port = NULL, *broker = NULL, *region = NULL, *device = NULL, *mode = NULL;
  const char *metrics_csv = NULL, *root = "web", *sample_dir = NULL;
  const char *tick_arg = NULL, *seed_arg = NULL;
  int webui_mode = -1;  // -1 未指定；1 启用 WebUI；0 关闭
  bool autostart = true;

  static struct option longopts[] = {
      {"port", 1, NULL, 'p'},        {"broker", 1, NULL, 'b'},     {"region", 1, NULL, 'r'},
      {"device", 1, NULL, 'd'},      {"mode", 1, NULL, 'm'},       {"tick-ms", 1, NULL, 't'},
      {"metrics", 1, NULL, 'M'},     {"seed", 1, NULL, 's'},       {"root", 1, NULL, 'R'},
      {"sample-dir", 1, NULL, 'S'},  {"gui", 0, NULL, 'g'},        {"no-webui", 0, NULL, 'G'},
      {"no-gui", 0, NULL, 'G'},      {"no-autostart", 0, NULL, 'N'}, {"help", 0, NULL, 'h'}, {NULL, 0, NULL, 0}};
  int ch;
  while ((ch = getopt_long(argc, argv, "", longopts, NULL)) != -1) {
    switch (ch) {
      case 'p': port = optarg; break;
      case 'b': broker = optarg; break;
      case 'r': region = optarg; break;
      case 'd': device = optarg; break;
      case 'm': mode = optarg; break;
      case 't': tick_arg = optarg; break;
      case 'M': metrics_csv = optarg; break;
      case 's': seed_arg = optarg; break;
      case 'R': root = optarg; break;
      case 'S': sample_dir = optarg; break;
      case 'g': webui_mode = 1; break;
      case 'G': webui_mode = 0; break;
      case 'N': autostart = false; break;
      default: usage();
        return ch == 'h' ? 0 : 2;
    }
  }

  // INI（共享 + 自有；自有覆盖共享中的同名键）
  char shared_path[512], own_path[512];
  int nconf = conf_discover(shared_path, sizeof shared_path, own_path, sizeof own_path);
  const char *files[2];
  int nf = 0;
  if (nconf & 1) files[nf++] = shared_path;
  if (nconf & 2) files[nf++] = own_path;
  conf_load_files(files, nf);
  if (nf) fprintf(stderr, "[config] 已加载配置：%s%s%s\n", (nconf & 1) ? shared_path : "",
                  ((nconf & 3) == 3) ? " + " : "", (nconf & 2) ? own_path : "");

  // broker：--broker > MQTT_URL > [broker] url > host+port > 默认
  broker = resolve_str(broker, "MQTT_URL", "broker", "url", NULL);
  if (!broker || !*broker) {
    const char *host = conf_get("broker", "host"), *p = conf_get("broker", "port");
    if (host && *host) {
      static char urlbuf[256];
      snprintf(urlbuf, sizeof urlbuf, "mqtt://%s:%s", host, (p && *p) ? p : "1883");
      broker = urlbuf;
    } else {
      broker = "mqtt://127.0.0.1:1883";
    }
  }
  port = resolve_str(port, "HTTP_PORT", "publisher", "http_port", "3881");
  region = resolve_str(region, "REGION", "publisher", "region", "campus-a");
  device = resolve_str(device, "DEVICE", "publisher", "device", "pub-01");
  mode = resolve_str(mode, "PUB_MODE", "publisher", "mode", "generate");
  metrics_csv = resolve_str(metrics_csv, "PUB_METRICS", "publisher", "metrics", NULL);
  long tick_ms = resolve_int(tick_arg, "TICK_MS", "publisher", "tick_ms", 1000);
  long seed = resolve_int(seed_arg, "GEN_SEED", "publisher", "seed", 0);
  sample_dir = resolve_str(sample_dir, "SAMPLE_DIR", "publisher", "sample_dir", NULL);

  signal(SIGINT, on_signal);
  signal(SIGTERM, on_signal);
  signal(SIGPIPE, SIG_IGN);

  mg_log_set(MG_LL_ERROR);
  mg_mgr_init(&s_mgr);
  app_init(&s_mgr);
  snprintf(g_cfg.broker.url, sizeof g_cfg.broker.url, "%s", broker);
  snprintf(g_cfg.region, sizeof g_cfg.region, "%s", region);
  snprintf(g_cfg.device, sizeof g_cfg.device, "%s", device);
  if (tick_ms >= 100 && tick_ms <= 60000) g_cfg.tick_ms = (int) tick_ms;
  if (seed > 0) g_cfg.generation.seed = (uint64_t) seed;
  mqtt_set_identity(g_cfg.region, g_cfg.device);

  // 样本数据（examples/）
  char dir[512];
  if (find_sample_dir(sample_dir, dir, sizeof dir) == 0) {
    char err[256];
    int rows = sample_load(dir, err, sizeof err);
    if (rows > 0) {
      snprintf(g_cfg.sample.dir, sizeof g_cfg.sample.dir, "%s", dir);
      g_cfg.sample.loaded = true;
      g_cfg.sample.rows = rows;
      if (rows > 0) {
        g_cfg.sample.start_ts = sample_rows()[0].t;
        g_cfg.sample.end_ts = sample_rows()[rows - 1].t;
      }
      fprintf(stderr, "[sample] 已加载 %s：%d 个时间点，%.0f ~ %.0f\n", dir, rows, g_cfg.sample.start_ts,
              g_cfg.sample.end_ts);
    } else {
      snprintf(g_cfg.sample.error, sizeof g_cfg.sample.error, "%s", err);
      fprintf(stderr, "[sample] %s（样本模式不可用，生成模式不受影响）\n", err);
    }
  } else {
    snprintf(g_cfg.sample.error, sizeof g_cfg.sample.error, "未找到 examples/ 目录");
    fprintf(stderr, "[sample] 未找到 examples/ 目录（样本模式不可用）\n");
  }

  if (metrics_csv && *metrics_csv) app_set_enabled_metrics(metrics_csv);

  // WebUI 自动打开决策：--no-webui > --gui > VEGLIA_WEBUI > VEGLIA_GUI > 默认开启
  bool webui;
  if (webui_mode >= 0) {
    webui = webui_mode == 1;
  } else {
    const char *e = getenv("VEGLIA_WEBUI");
    if (!e || !*e) e = getenv("VEGLIA_GUI");
    bool off = false;
    if (e && *e) {
      off = !strcmp(e, "0") || !strcasecmp(e, "false") || !strcasecmp(e, "no") || !strcasecmp(e, "off");
    }
    webui = !off;
  }

  // 未显式指定 --root 时：先看 cwd/web，再找可执行文件旁的 web/ 或源码布局的 ../web
  static char web_fallback[1200];
  if (!strcmp(root, "web")) {
    char idx[1024];
    snprintf(idx, sizeof idx, "web%cindex.html",
#ifdef _WIN32
             '\\'
#else
             '/'
#endif
    );
    if (access(idx, R_OK) != 0) {
      if (exe_relative_web(web_fallback, sizeof web_fallback) == 0) {
        root = web_fallback;
      } else if (exe_relative_web2(web_fallback, sizeof web_fallback) == 0) {
        root = web_fallback;
      }
    }
  }

  if (app_start_http(root, port) != 0) return 1;

  mqtt_connect(&s_mgr, &g_cfg.broker);

  if (autostart) {
    char err[256] = {0};
    if (strcmp(mode, "sample") == 0)
      app_start_sample(err, sizeof err);
    else if (strcmp(mode, "generate") == 0)
      app_start_generate();
    if (err[0]) fprintf(stderr, "[publisher] %s\n", err);
  }

  if (webui) {
    char url[128];
    snprintf(url, sizeof url, "http://127.0.0.1:%s/", port);
#ifdef _WIN32
    Sleep(400);
    open_browser(url);
#else
    pid_t opener = fork();
    if (opener == 0) {
      usleep(400 * 1000);
      open_browser(url);
      _exit(0);
    }
#endif
  }
  worker_loop(NULL);

  mqtt_shutdown();
  for (int i = 0; i < 8; i++) mg_mgr_poll(&s_mgr, 30);  // 冲刷断开报文
  mg_mgr_free(&s_mgr);
  fprintf(stderr, "[publisher] 已退出\n");
  return 0;
}
