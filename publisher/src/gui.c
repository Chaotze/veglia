// gui.c — 桌面版：webview 原生窗口加载本地 UI（容器版不编译此分支）
#include <stdio.h>

#ifdef VEGLIA_GUI
#include "webview/webview.h"

int gui_run(const char *url) {
  webview_t w = webview_create(0, NULL);
  if (!w) {
    fprintf(stderr, "[gui] webview 窗口创建失败（请用 --no-gui 运行并浏览器访问）\n");
    return -1;
  }
  webview_set_title(w, "Veglia · MQTT5 数据发布端");
  webview_set_size(w, 1400, 920, WEBVIEW_HINT_NONE);
  webview_navigate(w, url);
  webview_run(w);
  webview_destroy(w);
  return 0;
}

#else
int gui_run(const char *url) {
  (void) url;
  fprintf(stderr, "[gui] 此构建未启用 webview（headless 版本），请通过浏览器访问 UI\n");
  return -1;
}
#endif
