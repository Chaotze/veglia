// embedded_web.h — 内嵌 Web 资源表（由 scripts/embed-web.py 生成 C 源）
#ifndef VEGLIA_EMBEDDED_WEB_H
#define VEGLIA_EMBEDDED_WEB_H

#include <stddef.h>

typedef struct {
  const char *path;
  const char *data;
  size_t len;
  const char *type;
} veglia_web_entry_t;

extern const veglia_web_entry_t veglia_web_entries[];
extern const size_t veglia_web_count;

#endif
