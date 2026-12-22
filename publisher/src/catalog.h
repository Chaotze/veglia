// catalog.h — 指标目录（数据类型表）与生成算法（模式）元信息
#ifndef VEGLIA_CATALOG_H
#define VEGLIA_CATALOG_H

#include "common.h"

typedef enum { VT_FLOAT = 0, VT_INT, VT_BOOL } vtype_t;

typedef enum {
  PAT_SINE = 0,
  PAT_SQUARE,
  PAT_SAWTOOTH,
  PAT_TRIANGLE,
  PAT_DIURNAL,
  PAT_NOISE,
  PAT_RANDOM_WALK,
  PAT_RAMP,
  PAT_CONSTANT,
  PAT_PULSE,
  PAT_COUNT
} pattern_t;

// 生成参数键（固定集合，UI 据此渲染滑块）
typedef enum {
  PK_AMPLITUDE = 0,
  PK_PERIOD,
  PK_OFFSET,
  PK_PHASE,
  PK_NOISE,
  PK_RW_STEP,
  PK_DUTY,
  PK_SPIKE_PROB,
  PK_HOLD,
  PK_COUNT
} param_key_t;

typedef struct {
  const char *id;      // temperature
  const char *label;   // 温度
  const char *unit;    // °C
  const char *cat;     // env
  vtype_t type;
  double min, max;
  int dec;             // 小数位
  pattern_t def_pattern;
  double def[PK_COUNT];
} metric_meta_t;

typedef struct {
  const char *id, *label, *desc;
  uint32_t mask;  // bit(param_key_t)
} pattern_meta_t;

typedef struct {
  const char *key, *label, *unit;
  // 滑块范围相对指标量程 span = max-min 的系数；period/phase/duty 等为绝对值
  double lo_abs, hi_abs;  // 绝对范围（非零时优先）
  double lo_frac, hi_frac; // 相对 span 的范围
  const char *kind;        // linear | log
} param_meta_t;

extern const metric_meta_t METRICS[];
extern const size_t METRIC_COUNT;
extern const pattern_meta_t PATTERNS[];
extern const param_meta_t PARAMS[];
extern const char *const CATEGORY_IDS[];
extern const char *const CATEGORY_LABELS[];
extern const size_t CATEGORY_COUNT;

const metric_meta_t *metric_find(const char *id);
pattern_t pattern_from_id(const char *id);  // 未找到返回 PAT_COUNT
const char *pattern_id(pattern_t p);
const char *vtype_id(vtype_t t);
void param_range(const metric_meta_t *m, param_key_t k, double *lo, double *hi);

#endif
