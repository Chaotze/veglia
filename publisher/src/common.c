// common.c — 发布端公共工具实现
#include "common.h"
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#else
#include <unistd.h>
#include <sys/wait.h>
#endif
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <sys/time.h>

double now_s(void) {
  struct timeval tv;
  gettimeofday(&tv, NULL);
  return (double) tv.tv_sec + (double) tv.tv_usec / 1e6;
}

uint64_t now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t) ts.tv_sec * 1000ULL + (uint64_t) ts.tv_nsec / 1000000ULL;
}

// ---------------- buf_t ----------------
void buf_init(buf_t *b) {
  b->p = NULL;
  b->len = b->cap = 0;
}

void buf_free(buf_t *b) {
  free(b->p);
  buf_init(b);
}

void buf_reset(buf_t *b) {
  b->len = 0;
  if (b->p) b->p[0] = '\0';
}

void buf_reserve(buf_t *b, size_t extra) {
  if (b->len + extra + 1 > b->cap) {
    size_t ncap = b->cap ? b->cap : 256;
    while (ncap < b->len + extra + 1) ncap *= 2;
    char *np = (char *) realloc(b->p, ncap);
    if (!np) {
      fprintf(stderr, "[publisher] out of memory\n");
      abort();
    }
    b->p = np;
    b->cap = ncap;
  }
}

void buf_append(buf_t *b, const char *s, size_t n) {
  buf_reserve(b, n);
  memcpy(b->p + b->len, s, n);
  b->len += n;
  b->p[b->len] = '\0';
}

void buf_printf(buf_t *b, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  va_list ap2;
  va_copy(ap2, ap);
  int n = vsnprintf(NULL, 0, fmt, ap);
  va_end(ap);
  if (n < 0) {
    va_end(ap2);
    return;
  }
  buf_reserve(b, (size_t) n);
  vsnprintf(b->p + b->len, (size_t) n + 1, fmt, ap2);
  va_end(ap2);
  b->len += (size_t) n;
}

void json_escape_to(buf_t *b, const char *s) {
  buf_append(b, "\"", 1);
  for (const unsigned char *p = (const unsigned char *) s; *p; p++) {
    unsigned char c = *p;
    switch (c) {
      case '"': buf_append(b, "\\\"", 2); break;
      case '\\': buf_append(b, "\\\\", 2); break;
      case '\n': buf_append(b, "\\n", 2); break;
      case '\r': buf_append(b, "\\r", 2); break;
      case '\t': buf_append(b, "\\t", 2); break;
      default:
        if (c < 0x20) {
          char tmp[8];
          snprintf(tmp, sizeof tmp, "\\u%04x", c);
          buf_append(b, tmp, strlen(tmp));
        } else {
          buf_append(b, (const char *) &c, 1);  // UTF-8 直通
        }
    }
  }
  buf_append(b, "\"", 1);
}

void fmt_num(buf_t *b, double v, int dec) {
  if (!isfinite(v)) {
    buf_append(b, "null", 4);
    return;
  }
  char tmp[64];
  if (dec <= 0) {
    long long r = (long long) llround(v);
    if (r == 0) r = 0;  // 避免输出 "-0"
    snprintf(tmp, sizeof tmp, "%lld", r);
  } else {
    snprintf(tmp, sizeof tmp, "%.*f", dec, v == 0 ? 0 : v);
  }
  buf_append(b, tmp, strlen(tmp));
}

void fmt_duration(double seconds, char *out, size_t n) {
  if (seconds < 60) snprintf(out, n, "%.1fs", seconds);
  else if (seconds < 3600) snprintf(out, n, "%.0fm%02.0fs", floor(seconds / 60), fmod(seconds, 60));
  else snprintf(out, n, "%.0fh%02.0fm", floor(seconds / 3600), fmod(seconds / 60, 60));
}


void open_browser(const char *url) {
#ifdef _WIN32
  ShellExecuteA(NULL, "open", url, NULL, NULL, SW_SHOWNORMAL);
#else
  pid_t pid = fork();
  if (pid == 0) {
#ifdef __APPLE__
    execlp("open", "open", url, (char *) NULL);
#else
    execlp("xdg-open", "xdg-open", url, (char *) NULL);
#endif
    _exit(127);
  } else if (pid > 0) {
    waitpid(pid, NULL, 0);
  }
#endif
}
