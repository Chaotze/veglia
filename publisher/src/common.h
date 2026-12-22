// common.h — 发布端公共工具：时间、动态缓冲、JSON 转义
#ifndef VEGLIA_COMMON_H
#define VEGLIA_COMMON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef VEGLIA_VERSION
#define VEGLIA_VERSION "0.0.0-dev"
#endif

// 墙钟时间（epoch 秒，含小数）
double now_s(void);
// 单调时钟（毫秒），用于 tick 调度
uint64_t now_ms(void);

// ---------------- 动态字符串缓冲 ----------------
typedef struct {
  char *p;
  size_t len, cap;
} buf_t;

void buf_init(buf_t *b);
void buf_free(buf_t *b);
void buf_reset(buf_t *b);
void buf_reserve(buf_t *b, size_t extra);
void buf_append(buf_t *b, const char *s, size_t n);
void buf_printf(buf_t *b, const char *fmt, ...);
// 把 JSON 字符串（含引号）写入缓冲，做转义
void json_escape_to(buf_t *b, const char *s);
// 按 dec 位小数写数字；非有限值写 null
void fmt_num(buf_t *b, double v, int dec);

// 把毫秒间隔格式化为 "1.2s" / "3m20s"
void fmt_duration(double seconds, char *out, size_t n);

// 用系统默认浏览器打开 URL（失败静默）
void open_browser(const char *url);

#endif
