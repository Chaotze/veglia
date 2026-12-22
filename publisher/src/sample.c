// sample.c — 样本数据加载：解析 JSON 行、按时间归并
#include "sample.h"
#include <math.h>
#include <time.h>

#ifdef _WIN32
// MinGW 缺 timegm / getline，提供可移植实现
static time_t portable_timegm(struct tm *tm) { return _mkgmtime(tm); }

static ssize_t portable_getline(char **line, size_t *cap, FILE *fp) {
  if (!*line) {
    *cap = 256;
    *line = (char *) malloc(*cap);
    if (!*line) return -1;
  }
  size_t len = 0;
  for (;;) {
    int c = fgetc(fp);
    if (c == EOF) return len > 0 ? (ssize_t) len : -1;
    if (len + 1 >= *cap) {
      *cap *= 2;
      char *nl = (char *) realloc(*line, *cap);
      if (!nl) return -1;
      *line = nl;
    }
    (*line)[len++] = (char) c;
    if (c == '\n') return (ssize_t) len;
  }
}
#define timegm portable_timegm
#define getline portable_getline
#endif

const char *const SAMPLE_METRICS[SAMPLE_METRIC_COUNT] = {"temperature", "humidity", "pressure"};
const char *const SAMPLE_FILES[SAMPLE_METRIC_COUNT] = {"temperature.txt", "humidity.txt", "pressure.txt"};

typedef struct {
  double t;
  int idx;
  double v;
} entry_t;

static sample_row_t *g_rows = NULL;
static size_t g_count = 0;

size_t sample_count(void) { return g_count; }
const sample_row_t *sample_rows(void) { return g_rows; }

static int cmp_entry(const void *a, const void *b) {
  const entry_t *x = (const entry_t *) a, *y = (const entry_t *) b;
  if (x->t < y->t) return -1;
  if (x->t > y->t) return 1;
  return x->idx - y->idx;
}

static int parse_iso(const char *s, size_t n, double *out) {
  char tmp[40];
  if (n == 0 || n >= sizeof tmp) return -1;
  memcpy(tmp, s, n);
  tmp[n] = '\0';
  int Y, M, D, h, m;
  double sec = 0;
  if (sscanf(tmp, "%4d-%2d-%2dT%2d:%2d:%lf", &Y, &M, &D, &h, &m, &sec) < 5) return -1;
  struct tm tm;
  memset(&tm, 0, sizeof tm);
  tm.tm_year = Y - 1900;
  tm.tm_mon = M - 1;
  tm.tm_mday = D;
  tm.tm_hour = h;
  tm.tm_min = m;
  tm.tm_sec = (int) sec;
  *out = (double) timegm(&tm) + (sec - floor(sec));
  return 0;
}

static int parse_file(const char *path, int idx, entry_t **entries, size_t *n, size_t *cap) {
  FILE *fp = fopen(path, "r");
  if (!fp) return -1;
  char *line = NULL;
  size_t linecap = 0;
  ssize_t len;
  while ((len = getline(&line, &linecap, fp)) > 0) {
    const char *p = line, *end = line + len;
    while (p < end) {
      // 找 key
      while (p < end && *p != '"') p++;
      if (p >= end) break;
      const char *ks = ++p;
      while (p < end && *p != '"') p++;
      size_t kn = (size_t) (p - ks);
      if (p >= end) break;
      p++;  // 跳过结尾引号
      while (p < end && *p != ':' && *p != '"') p++;  // 到冒号
      if (p < end && *p == ':') p++;
      while (p < end && (*p == ' ' || *p == '\t')) p++;
      if (p >= end || *p != '"') continue;
      const char *vs = ++p;
      while (p < end && *p != '"') p++;
      size_t vn = (size_t) (p - vs);
      if (p < end) p++;
      if (vn == 0) continue;  // 空值：缺失样本
      char vbuf[32];
      if (vn >= sizeof vbuf) continue;
      memcpy(vbuf, vs, vn);
      vbuf[vn] = '\0';
      char *endp = NULL;
      double v = strtod(vbuf, &endp);
      if (endp == vbuf) continue;
      double t;
      if (parse_iso(ks, kn, &t) != 0) continue;
      if (*n == *cap) {
        *cap = *cap ? *cap * 2 : 1024;
        entry_t *ne = (entry_t *) realloc(*entries, *cap * sizeof(entry_t));
        if (!ne) {
          free(line);
          fclose(fp);
          return -1;
        }
        *entries = ne;
      }
      (*entries)[(*n)++] = (entry_t){t, idx, v};
    }
  }
  free(line);
  fclose(fp);
  return 0;
}

int sample_load(const char *dir, char *err, size_t errlen) {
  entry_t *entries = NULL;
  size_t n = 0, cap = 0;
  for (int i = 0; i < SAMPLE_METRIC_COUNT; i++) {
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", dir, SAMPLE_FILES[i]);
    if (parse_file(path, i, &entries, &n, &cap) != 0) {
      snprintf(err, errlen, "无法打开样本文件 %s", path);
      free(entries);
      return -1;
    }
  }
  if (n == 0) {
    snprintf(err, errlen, "样本目录 %s 中没有可用数据点", dir);
    free(entries);
    return -1;
  }
  qsort(entries, n, sizeof(entry_t), cmp_entry);
  // 归并同一时间戳的三个指标
  sample_row_t *rows = (sample_row_t *) calloc(n, sizeof(sample_row_t));
  if (!rows) {
    free(entries);
    snprintf(err, errlen, "内存不足");
    return -1;
  }
  size_t r = 0;
  for (size_t i = 0; i < n; i++) {
    if (r == 0 || entries[i].t > rows[r - 1].t + 1e-6) {
      r++;
    }
    sample_row_t *row = &rows[r - 1];
    row->t = entries[i].t;
    row->v[entries[i].idx] = entries[i].v;
    row->mask |= (uint8_t) (1u << entries[i].idx);
  }
  free(entries);
  free(g_rows);
  g_rows = rows;
  g_count = r;
  return (int) r;
}
