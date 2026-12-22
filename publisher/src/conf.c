// conf.c — 极简 INI 解析（section → key → value，覆盖式合并），供分层配置使用
#include "conf.h"

#include <ctype.h>

#define CONF_MAX_ENTRIES 128

typedef struct {
  char section[32];
  char key[32];
  char value[192];
} conf_entry_t;

static conf_entry_t s_entries[CONF_MAX_ENTRIES];
static int s_count = 0;

static char *trim(char *s) {
  while (isspace((unsigned char) *s)) s++;
  char *end = s + strlen(s);
  while (end > s && isspace((unsigned char) end[-1])) end--;
  *end = '\0';
  return s;
}

// 去掉行内注释（; 或 # 之后的内容，忽略引号内的 —— 简化：不支持值内注释符）
static void strip_comment(char *s) {
  for (char *p = s; *p; p++) {
    if (*p == ';' || *p == '#') {
      *p = '\0';
      return;
    }
  }
}

static void add_entry(const char *section, const char *key, const char *value) {
  if (!section[0] || !key[0]) return;
  // 后加载的文件覆盖同名条目
  for (int i = 0; i < s_count; i++) {
    if (strcmp(s_entries[i].section, section) == 0 && strcmp(s_entries[i].key, key) == 0) {
      snprintf(s_entries[i].value, sizeof s_entries[i].value, "%s", value);
      return;
    }
  }
  if (s_count >= CONF_MAX_ENTRIES) return;
  conf_entry_t *e = &s_entries[s_count++];
  snprintf(e->section, sizeof e->section, "%s", section);
  snprintf(e->key, sizeof e->key, "%s", key);
  snprintf(e->value, sizeof e->value, "%s", value);
}

void conf_load_files(const char *const *files, int nfiles) {
  s_count = 0;
  for (int fi = 0; fi < nfiles; fi++) {
    FILE *f = fopen(files[fi], "r");
    if (!f) continue;
    char line[512];
    char section[32] = {0};
    while (fgets(line, sizeof line, f)) {
      char *p = trim(line);
      strip_comment(p);
      p = trim(p);
      if (!*p) continue;
      if (*p == '[') {
        char *end = strchr(p, ']');
        if (end) {
          *end = '\0';
          snprintf(section, sizeof section, "%s", trim(p + 1));
        }
        continue;
      }
      char *eq = strchr(p, '=');
      if (!eq) continue;
      *eq = '\0';
      add_entry(section, trim(p), trim(eq + 1));
    }
    fclose(f);
  }
}

const char *conf_get(const char *section, const char *key) {
  const char *out = NULL;
  for (int i = 0; i < s_count; i++) {
    if (strcmp(s_entries[i].section, section) == 0 && strcmp(s_entries[i].key, key) == 0) {
      out = s_entries[i].value;  // 后加载的文件覆盖前面的
    }
  }
  return out;
}

static bool file_exists(const char *path) {
  FILE *f = fopen(path, "r");
  if (f) {
    fclose(f);
    return true;
  }
  return false;
}

int conf_discover(char *shared, size_t n_shared, char *own, size_t n_own) {
  shared[0] = own[0] = '\0';
  int found = 0;
  const char *e = getenv("VEGLIA_CONFIG");
  if (e && *e && file_exists(e)) {
    snprintf(shared, n_shared, "%s", e);
    found = 1;
  } else {
    // 相对 cwd 与仓库根（子目录中运行时）两种布局
    static const char *cands[] = {"veglia.ini", "config/veglia.ini", "../veglia.ini", "../config/veglia.ini",
                                  "/etc/veglia/veglia.ini"};
    for (size_t i = 0; i < 5; i++)
      if (file_exists(cands[i])) {
        snprintf(shared, n_shared, "%s", cands[i]);
        found = 1;
        break;
      }
  }
  e = getenv("VEGLIA_PUBLISHER_CONFIG");
  if (!e || !*e) e = getenv("PUBLISHER_CONFIG");
  if (e && *e && file_exists(e)) {
    snprintf(own, n_own, "%s", e);
    found |= 2;
  } else {
    static const char *cands[] = {"publisher.ini", "config/publisher.ini", "../config/publisher.ini",
                                  "/etc/veglia/publisher.ini"};
    for (size_t i = 0; i < 4; i++)
      if (file_exists(cands[i])) {
        snprintf(own, n_own, "%s", cands[i]);
        found |= 2;
        break;
      }
  }
  return found;
}
