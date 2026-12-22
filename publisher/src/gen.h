// gen.h — 生成模式的算法引擎（10 种模式，可按指标任意组合）
#ifndef VEGLIA_GEN_H
#define VEGLIA_GEN_H

#include "catalog.h"

typedef struct {
  double v[PK_COUNT];
} gen_params_t;

typedef struct {
  uint64_t rng;
  double rw;          // 随机游走状态
  double pulse_until; // 脉冲结束时刻（秒）
  double last_t;
  bool has_last;
} gen_state_t;

void gen_params_from_meta(const metric_meta_t *m, gen_params_t *out);
void gen_state_init(gen_state_t *st, uint64_t seed);
double gen_normal(uint64_t *rng);

// 计算时刻 t（自生成开始起的秒数）的原始值（未做量程裁剪与类型转换）
double gen_raw(pattern_t pat, const gen_params_t *p, gen_state_t *st, double t);

// 完整求值：原始值 → 裁剪到 [min,max] → 按 type 取整/布尔（bool 输出 1.0/0.0）
double gen_eval(pattern_t pat, const metric_meta_t *m, const gen_params_t *p, gen_state_t *st, double t);

// 把 value 按 vtype 序列化为 JSON 片段（true/false 或数字）
void gen_value_json(buf_t *b, vtype_t t, double value, int dec);

#endif
