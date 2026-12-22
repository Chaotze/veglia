// conf.h — 分层配置：内置默认 < 共享 veglia.ini < 自有 publisher.ini < 环境变量 < 命令行
#ifndef VEGLIA_CONF_H
#define VEGLIA_CONF_H

#include "common.h"

// 在 INI 表中查找 [section] key。files 为按优先级排列的文件路径（后面的覆盖前面的）。
// 最多读取 8 个文件，每个文件 ≤ 64KB。
void conf_load_files(const char *const *files, int nfiles);

// 取 [section] key；找不到返回 NULL。返回值指向内部静态表，
// 在下一次 conf_load_files 之前有效。
const char *conf_get(const char *section, const char *key);

// 配置文件定位：优先显式路径（环境变量或 --config），否则在常见位置探测
// shared: VEGLIA_CONFIG → veglia.ini → config/veglia.ini → /etc/veglia/veglia.ini
// own:    VEGLIA_PUBLISHER_CONFIG（兼容 PUBLISHER_CONFIG）→ publisher.ini → config/publisher.ini
// 返回 0 成功
int conf_discover(char *shared, size_t n_shared, char *own, size_t n_own);

#endif
