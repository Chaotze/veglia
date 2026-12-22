// sample.h — 样本数据模式：读取 examples/{temperature,humidity,pressure}.txt
// 文件格式：每行一个 JSON 对象 {"YYYY-MM-DDTHH:MM:SS": "值", ...}，行内乱序、允许空值。
#ifndef VEGLIA_SAMPLE_H
#define VEGLIA_SAMPLE_H

#include "common.h"

#define SAMPLE_METRIC_COUNT 3

typedef struct {
  double t;                      // epoch 秒（样本原始时间，按 UTC 解释）
  double v[SAMPLE_METRIC_COUNT]; // temperature, humidity, pressure
  uint8_t mask;                  // bit i = 第 i 个指标在该时刻有值
} sample_row_t;

extern const char *const SAMPLE_METRICS[SAMPLE_METRIC_COUNT];
extern const char *const SAMPLE_FILES[SAMPLE_METRIC_COUNT];

// 从目录加载三个文件并按时间归并排序。成功返回行数，失败返回 -1 并写 err。
int sample_load(const char *dir, char *err, size_t errlen);
size_t sample_count(void);
const sample_row_t *sample_rows(void);

#endif
