#ifndef MIRROR_H
#define MIRROR_H

#include <stddef.h>

// BMCLAPI 镜像：默认关闭，由全局配置 download_source 打开（见 config.c）。
// 选中后，http 层对能映射的 URL 只请求镜像，不再回退原始 URL。
// 镜像只覆盖 URL 可静态映射的资源；账号 API、Modrinth/CurseForge 等不在此列。

void mirror_set_enabled(int on);
int mirror_enabled(void);

// 把官方 URL 改写成 BMCLAPI 等价地址；无法映射时返回 0，out 不改动。
int mirror_rewrite(const char *url, char *out, size_t out_size);

#endif
