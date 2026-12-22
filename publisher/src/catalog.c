// catalog.c — 指标目录：环境 / 设备工况 / 定位运动 / 人体生物 / 水质 / 设备健康
#include "catalog.h"

// 默认参数顺序：amplitude, period_s, offset, phase, noise, rw_step, duty, spike_prob, hold_s
#define D(a, p, o, ph, n, rw, du, sp, ho) {a, p, o, ph, n, rw, du, sp, ho}
#define M(id, label, unit, cat, vt, lo, hi, dec, pat, ...) \
  {id, label, unit, cat, vt, lo, hi, dec, PAT_##pat, D(__VA_ARGS__)}
// 周期类（sine/sawtooth/triangle/diurnal/ramp）：幅值、周期、基线、噪声
#define MF(id, label, unit, cat, lo, hi, dec, pat, a, p, o, n) \
  M(id, label, unit, cat, VT_FLOAT, lo, hi, dec, pat, a, p, o, 0, n, 0, 0.5, 0, 2)
#define MI(id, label, unit, cat, lo, hi, pat, a, p, o, n) \
  M(id, label, unit, cat, VT_INT, lo, hi, 0, pat, a, p, o, 0, n, 0, 0.5, 0, 2)
// 随机游走
#define MRW(id, label, unit, cat, lo, hi, dec, o, rw, n) \
  M(id, label, unit, cat, VT_FLOAT, lo, hi, dec, RANDOM_WALK, 0, 60, o, 0, n, rw, 0.5, 0, 2)
// 常数
#define MC(id, label, unit, cat, lo, hi, dec, o, n) \
  M(id, label, unit, cat, VT_FLOAT, lo, hi, dec, CONSTANT, 0, 60, o, 0, n, 0, 0.5, 0, 2)
// 方波
#define MSQ(id, label, unit, cat, lo, hi, dec, a, p, o, duty, n) \
  M(id, label, unit, cat, VT_FLOAT, lo, hi, dec, SQUARE, a, p, o, 0, n, 0, duty, 0, 2)
// 脉冲
#define MPL(id, label, unit, cat, lo, hi, dec, a, o, sp, ho, n) \
  M(id, label, unit, cat, VT_FLOAT, lo, hi, dec, PULSE, a, 60, o, 0, n, 0, 0.5, sp, ho)
// 布尔：方波 / 脉冲
#define MB_SQ(id, label, unit, cat, p, duty) \
  M(id, label, unit, cat, VT_BOOL, 0, 1, 0, SQUARE, 0.5, p, 0.5, 0, 0, 0, duty, 0, 2)
#define MB_PL(id, label, unit, cat, sp, ho) \
  M(id, label, unit, cat, VT_BOOL, 0, 1, 0, PULSE, 1, 60, 0, 0, 0, 0, 0.5, sp, ho)

const metric_meta_t METRICS[] = {
    // ---------------- 环境类 ----------------
    MF("temperature", "温度", "°C", "env", -40, 85, 1, DIURNAL, 6, 600, 24, 0.3),
    MF("humidity", "湿度", "%RH", "env", 0, 100, 1, SINE, 15, 600, 60, 1.5),
    MF("pressure", "气压", "hPa", "env", 300, 1100, 1, SINE, 4, 1800, 1013, 0.3),
    MF("light", "光照度", "lux", "env", 0, 200000, 0, DIURNAL, 45000, 1200, 50000, 800),
    MF("uv", "紫外线指数", "UVI", "env", 0, 12, 1, SINE, 3.5, 600, 4.5, 0.2),
    MF("co2", "CO₂ 浓度", "ppm", "env", 400, 5000, 0, DIURNAL, 600, 600, 900, 15),
    MF("co", "CO 浓度", "ppm", "env", 0, 1000, 2, SINE, 5, 300, 10, 0.2),
    MF("voc", "VOC 挥发性有机物", "ppb", "env", 0, 10000, 0, SAWTOOTH, 800, 900, 1200, 30),
    MRW("pm25", "PM2.5", "µg/m³", "env", 0, 1000, 1, 45, 1.5, 2),
    MRW("pm10", "PM10", "µg/m³", "env", 0, 2000, 1, 80, 2.5, 3),
    MF("hcho", "甲醛", "mg/m³", "env", 0, 5, 3, SINE, 0.03, 400, 0.06, 0.004),
    MC("nh3", "氨气", "ppm", "env", 0, 100, 2, 1.2, 0.3),
    MPL("h2s", "硫化氢", "ppm", "env", 0, 100, 3, 2, 0.05, 0.02, 5, 0.005),
    MC("o2", "氧气浓度", "%", "env", 0, 30, 1, 20.9, 0.05),
    MRW("noise", "噪声", "dB", "env", 0, 200, 1, 55, 0.8, 2),
    MPL("rainfall", "雨量", "mm/h", "env", 0, 500, 1, 40, 0, 0.01, 20, 0.5),
    MF("wind_speed", "风速", "m/s", "env", 0, 60, 1, SINE, 4, 180, 8, 1),
    MF("wind_dir", "风向", "°", "env", 0, 360, 0, SINE, 90, 1200, 180, 8),
    MF("soil_temp", "土壤温度", "°C", "env", -20, 60, 1, DIURNAL, 4, 900, 18, 0.2),
    MF("soil_moisture", "土壤湿度", "%", "env", 0, 100, 1, TRIANGLE, 10, 1500, 35, 0.8),
    MF("soil_ec", "土壤电导率", "µS/cm", "env", 0, 5000, 0, SAWTOOTH, 150, 2000, 600, 15),
    MC("soil_ph", "土壤 PH", "", "env", 0, 14, 2, 6.8, 0.05),
    MSQ("leaf_wetness", "叶面湿度", "%", "env", 0, 100, 1, 40, 1200, 50, 0.4, 2),

    // ---------------- 设备 / 工况类 ----------------
    MC("voltage", "电压", "V", "device", 0, 400, 1, 220, 0.6),
    MF("current", "电流", "A", "device", 0, 100, 2, SINE, 6, 60, 12, 0.3),
    MF("power", "功率", "W", "device", 0, 50000, 0, SINE, 1200, 60, 2600, 40),
    MF("battery", "电量", "%", "device", 0, 100, 0, RAMP, -100, 3600, 80, 0.1),
    MF("energy", "电能", "kWh", "device", 0, 1000000, 2, RAMP, 0.1, 60, 12345, 0),
    MC("frequency", "频率", "Hz", "device", 45, 65, 2, 50, 0.02),
    MF("power_factor", "功率因数", "", "device", 0, 1, 3, SINE, 0.08, 300, 0.92, 0.005),
    MRW("vibration", "振动", "mm/s", "device", 0, 50, 2, 2.5, 0.2, 0.1),
    MC("acceleration", "加速度", "g", "device", -6, 6, 3, 0, 0.15),
    MF("tilt", "倾角", "°", "device", -90, 90, 1, SINE, 3, 240, 0, 0.1),
    MF("displacement", "位移", "mm", "device", -100, 100, 2, TRIANGLE, 5, 600, 0, 0.05),
    MI("rpm", "转速", "r/min", "device", 0, 20000, SINE, 300, 200, 1480, 20),
    MF("gauge_pressure", "压力（工况）", "kPa", "device", 0, 2500, 1, SINE, 80, 90, 800, 2),
    MF("flow", "流量", "m³/h", "device", 0, 1000, 2, SINE, 15, 120, 60, 1),
    MF("level", "液位", "m", "device", 0, 10, 2, TRIANGLE, 1.5, 1800, 4, 0.02),
    MB_SQ("switch_state", "设备开关状态", "", "device", 120, 0.6),
    MB_PL("fault_signal", "故障信号", "", "device", 0.01, 3),
    MB_SQ("door_contact", "门磁", "", "device", 600, 0.8),
    MB_PL("pir_sensor", "红外人体感应", "", "device", 0.05, 5),
    MB_PL("button_state", "按键状态", "", "device", 0.005, 1),

    // ---------------- 定位与运动类 ----------------
    MRW("gps_lat", "GPS/北斗纬度", "°", "motion", -90, 90, 6, 30.5, 0.00003, 0),
    MRW("gps_lon", "GPS/北斗经度", "°", "motion", -180, 180, 6, 114.3, 0.00003, 0),
    MRW("altitude", "高度", "m", "motion", -500, 9000, 1, 50, 0.05, 0.2),
    MF("speed", "运动速度", "km/h", "motion", 0, 300, 1, SINE, 20, 300, 40, 1.5),
    MF("heading", "航向", "°", "motion", 0, 360, 0, SINE, 120, 900, 90, 3),
    MRW("rssi", "RSSI 信号强度", "dBm", "motion", -120, 0, 0, -67, 0.6, 1.5),
    MF("pos_x", "定位 X", "m", "motion", -1000, 1000, 2, SINE, 25, 600, 120, 0.3),
    MF("pos_y", "定位 Y", "m", "motion", -1000, 1000, 2, SINE, 18, 600, -40, 0.3),

    // ---------------- 人体 / 生物感知类 ----------------
    MB_PL("body_pir", "人体红外", "", "bio", 0.03, 10),
    MRW("heart_rate", "心率", "bpm", "bio", 30, 220, 0, 72, 0.4, 1),
    MC("spo2", "血氧", "%", "bio", 0, 100, 1, 98, 0.3),
    MC("body_temp", "体温", "°C", "bio", 30, 45, 2, 36.6, 0.05),
    MF("respiration", "呼吸频率", "/min", "bio", 4, 60, 0, SINE, 1.5, 300, 15, 0.3),
    MI("people_count", "人员数量（客流）", "人", "bio", 0, 5000, DIURNAL, 120, 1800, 80, 8),
    MB_SQ("occupancy", "占用状态", "", "bio", 1800, 0.6),

    // ---------------- 水质参数 ----------------
    MF("dissolved_oxygen", "溶解氧", "mg/L", "water", 0, 20, 2, SINE, 1.2, 1800, 8, 0.1),
    MRW("turbidity", "浊度", "NTU", "water", 0, 1000, 1, 3.2, 0.1, 0.1),
    MC("residual_cl", "余氯", "mg/L", "water", 0, 10, 3, 0.4, 0.02),
    MF("conductivity", "电导率", "µS/cm", "water", 0, 5000, 0, SAWTOOTH, 200, 2400, 800, 10),

    // ---------------- 设备健康 / 其他 ----------------
    MF("battery_voltage", "电池电压", "V", "health", 0, 15, 3, RAMP, -0.1, 3600, 12.6, 0.002),
    MF("battery_soc", "剩余电量", "%", "health", 0, 100, 0, RAMP, -8, 3600, 85, 0),
    MRW("signal_4g", "4G 信号强度", "dBm", "health", -140, 0, 0, -85, 0.5, 1),
    MRW("signal_wifi", "Wi‑Fi 信号强度", "dBm", "health", -100, 0, 0, -58, 0.6, 1.5),
    MRW("signal_lora", "LoRa 信号强度", "dBm", "health", -140, 0, 0, -102, 0.4, 1),
    MF("uptime", "运行时长", "s", "health", 0, 1000000000, 0, RAMP, 1, 1, 0, 0),
    MRW("clock_drift", "时钟偏差", "ms", "health", -100, 100, 1, 0, 0.1, 0),
    MC("report_interval", "上报间隔", "s", "health", 0, 3600, 1, 1, 0),
};

const size_t METRIC_COUNT = sizeof(METRICS) / sizeof(METRICS[0]);

const pattern_meta_t PATTERNS[] = {
    {"sine", "正弦波", "平滑周期波动，模拟温度、湿度等自然周期", (1u << PK_AMPLITUDE) | (1u << PK_PERIOD) | (1u << PK_OFFSET) | (1u << PK_PHASE) | (1u << PK_NOISE)},
    {"square", "方波", "在两个水平之间切换，占空比可调", (1u << PK_AMPLITUDE) | (1u << PK_PERIOD) | (1u << PK_OFFSET) | (1u << PK_DUTY) | (1u << PK_NOISE)},
    {"sawtooth", "锯齿波", "线性上升后骤降，如累计量被重置", (1u << PK_AMPLITUDE) | (1u << PK_PERIOD) | (1u << PK_OFFSET) | (1u << PK_NOISE)},
    {"triangle", "三角波", "线性往返的对称波动", (1u << PK_AMPLITUDE) | (1u << PK_PERIOD) | (1u << PK_OFFSET) | (1u << PK_PHASE) | (1u << PK_NOISE)},
    {"diurnal", "日周期复合", "基频 + 二次谐波 + 慢漂移，最接近真实环境量的日变化", (1u << PK_AMPLITUDE) | (1u << PK_PERIOD) | (1u << PK_OFFSET) | (1u << PK_PHASE) | (1u << PK_NOISE)},
    {"noise", "高斯噪声", "围绕基线的随机抖动", (1u << PK_OFFSET) | (1u << PK_NOISE)},
    {"random_walk", "随机游走", "带弱均值回归的布朗运动", (1u << PK_OFFSET) | (1u << PK_RW_STEP) | (1u << PK_NOISE)},
    {"ramp", "线性趋势", "按固定速率上升/下降，到达量程边界后饱和", (1u << PK_AMPLITUDE) | (1u << PK_PERIOD) | (1u << PK_OFFSET) | (1u << PK_NOISE)},
    {"constant", "恒定值", "基线 + 微小噪声", (1u << PK_OFFSET) | (1u << PK_NOISE)},
    {"pulse", "脉冲/尖峰", "按概率触发、持续 hold 秒的尖峰，用于测试异常检测", (1u << PK_AMPLITUDE) | (1u << PK_OFFSET) | (1u << PK_SPIKE_PROB) | (1u << PK_HOLD) | (1u << PK_NOISE)},
};

const param_meta_t PARAMS[] = {
    {"amplitude", "幅值", "", 0, 0, 0.0, 0.5, "linear"},
    {"period_s", "周期", "s", 1, 86400, 0, 0, "log"},
    {"offset", "基线", "", 0, 0, 0.0, 1.0, "linear"},
    {"phase", "相位", "rad", 0, 6.2832, 0, 0, "linear"},
    {"noise", "噪声 σ", "", 0, 0, 0.0, 0.25, "linear"},
    {"rw_step", "游走步长 σ", "", 0, 0, 0.0, 0.05, "linear"},
    {"duty", "占空比", "", 0.02, 0.98, 0, 0, "linear"},
    {"spike_prob", "脉冲概率", "/s", 0, 1, 0, 0, "linear"},
    {"hold_s", "脉冲持续", "s", 0.5, 120, 0, 0, "linear"},
};

const char *const CATEGORY_IDS[] = {"env", "device", "motion", "bio", "water", "health"};
const char *const CATEGORY_LABELS[] = {"环境类", "设备 / 工况类", "定位与运动类", "人体 / 生物感知类", "水质参数", "设备健康 / 其他"};
const size_t CATEGORY_COUNT = 6;

const metric_meta_t *metric_find(const char *id) {
  for (size_t i = 0; i < METRIC_COUNT; i++)
    if (strcmp(METRICS[i].id, id) == 0) return &METRICS[i];
  return NULL;
}

pattern_t pattern_from_id(const char *id) {
  for (int i = 0; i < PAT_COUNT; i++)
    if (strcmp(PATTERNS[i].id, id) == 0) return (pattern_t) i;
  return PAT_COUNT;
}

const char *pattern_id(pattern_t p) {
  return (p < PAT_COUNT) ? PATTERNS[p].id : "constant";
}

const char *vtype_id(vtype_t t) {
  switch (t) {
    case VT_INT: return "int";
    case VT_BOOL: return "bool";
    default: return "float";
  }
}

void param_range(const metric_meta_t *m, param_key_t k, double *lo, double *hi) {
  const param_meta_t *pm = &PARAMS[k];
  double span = m->max - m->min;
  if (pm->lo_abs != 0 || pm->hi_abs != 0) {
    *lo = pm->lo_abs;
    *hi = pm->hi_abs;
    return;
  }
  if (k == PK_OFFSET) {
    *lo = m->min;
    *hi = m->max;
    return;
  }
  *lo = span * pm->lo_frac;
  *hi = span * pm->hi_frac;
  if (*hi <= *lo) *hi = *lo + 1e-9;
}
