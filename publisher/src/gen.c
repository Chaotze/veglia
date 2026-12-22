// gen.c — 生成模式算法实现
#include "gen.h"
#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

void gen_params_from_meta(const metric_meta_t *m, gen_params_t *out) {
  for (int i = 0; i < PK_COUNT; i++) out->v[i] = m->def[i];
}

void gen_state_init(gen_state_t *st, uint64_t seed) {
  memset(st, 0, sizeof *st);
  st->rng = seed ? seed : 0x9E3779B97F4A7C15ULL;
}

// splitmix64 → [0,1)
static double uniform(uint64_t *rng) {
  uint64_t z = (*rng += 0x9E3779B97F4A7C15ULL);
  z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
  z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
  z = z ^ (z >> 31);
  return (double) (z >> 11) * (1.0 / 9007199254740992.0);
}

double gen_normal(uint64_t *rng) {
  double u1 = uniform(rng), u2 = uniform(rng);
  if (u1 < 1e-300) u1 = 1e-300;
  return sqrt(-2.0 * log(u1)) * cos(2.0 * M_PI * u2);
}

static double frac(double x) {
  double f = fmod(x, 1.0);
  return f < 0 ? f + 1.0 : f;
}

double gen_raw(pattern_t pat, const gen_params_t *p, gen_state_t *st, double t) {
  const double A = p->v[PK_AMPLITUDE], P = p->v[PK_PERIOD], off = p->v[PK_OFFSET];
  const double ph = p->v[PK_PHASE], sd = p->v[PK_NOISE], rw = p->v[PK_RW_STEP];
  double dt = st->has_last ? (t - st->last_t) : 1.0;
  if (dt <= 0 || dt > 60) dt = 1.0;
  st->last_t = t;
  st->has_last = true;

  double v;
  switch (pat) {
    case PAT_SINE:
      v = off + A * sin(2.0 * M_PI * t / P + ph);
      break;
    case PAT_SQUARE: {
      double f = frac(t / P);
      v = (f < p->v[PK_DUTY]) ? off + A : off - A;
      break;
    }
    case PAT_SAWTOOTH:
      v = off + A * (2.0 * frac(t / P) - 1.0);
      break;
    case PAT_TRIANGLE: {
      double f = frac(t / P + ph / (2.0 * M_PI));
      v = off + A * (2.0 * fabs(2.0 * f - 1.0) - 1.0);
      break;
    }
    case PAT_DIURNAL:
      // 基频 + 二次/三次谐波 + 一个 7.3 倍周期的慢漂移，模拟真实环境日变化
      v = off + A * sin(2.0 * M_PI * t / P + ph) + 0.25 * A * sin(4.0 * M_PI * t / P + ph + 1.3) +
          0.08 * A * sin(6.0 * M_PI * t / P + ph + 0.4) + 0.15 * A * sin(2.0 * M_PI * t / (7.3 * P) + 1.7 * ph);
      break;
    case PAT_NOISE:
      v = off;
      break;
    case PAT_RANDOM_WALK: {
      // 布朗运动 + 弱均值回归（每秒 2%）
      st->rw += rw * sqrt(dt) * gen_normal(&st->rng);
      st->rw -= st->rw * 0.02 * dt;
      v = off + st->rw;
      break;
    }
    case PAT_RAMP:
      v = off + A * (t / P);
      break;
    case PAT_PULSE: {
      if (t >= st->pulse_until) {
        double prob = p->v[PK_SPIKE_PROB] * dt;
        if (prob > 1) prob = 1;
        if (uniform(&st->rng) < prob) st->pulse_until = t + p->v[PK_HOLD];
      }
      v = off + (t < st->pulse_until ? A : 0.0);
      break;
    }
    case PAT_CONSTANT:
    default:
      v = off;
      break;
  }
  if (sd > 0) v += sd * gen_normal(&st->rng);
  return v;
}

double gen_eval(pattern_t pat, const metric_meta_t *m, const gen_params_t *p, gen_state_t *st, double t) {
  double v = gen_raw(pat, p, st, t);
  if (v < m->min) v = m->min;
  if (v > m->max) v = m->max;
  switch (m->type) {
    case VT_BOOL: return v >= 0.5 ? 1.0 : 0.0;
    case VT_INT: return (double) llround(v);
    default: return v;
  }
}

void gen_value_json(buf_t *b, vtype_t t, double value, int dec) {
  if (t == VT_BOOL) {
    buf_append(b, value >= 0.5 ? "true" : "false", value >= 0.5 ? 4 : 5);
  } else {
    fmt_num(b, value, t == VT_INT ? 0 : dec);
  }
}
