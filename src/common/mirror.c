// BMCLAPI 镜像映射（download_source=BMCLAPI 时由 http.c 在请求前调用 mirror_rewrite）
//
// 映射规则（按 mirror_rewrite() 的判定顺序，目标均以 https://bmclapi2.bangbang93.com 为前缀）：
//   https://libraries.minecraft.net/<path>                         → /maven/<path>
//   https://maven.minecraftforge.net/<path>                        → /maven/<path>
//   https://maven.neoforged.net/releases/<path>                    → /maven/<path>
//   https://files.minecraftforge.net/maven/<path>                  → /maven/<path>
//   https://piston-meta.mojang.com/mc/game/version_manifest*.json
//   https://launchermeta.mojang.com/mc/game/version_manifest*.json → 同名路径
//   https://piston-meta.mojang.com/v1/packages/<sha>/<ver>.json    → /version/<ver>/json
//   https://resources.download.minecraft.net/<2>/<hash>            → /assets/<2>/<hash>
//   https://meta.fabricmc.net/<path>                               → /fabric-meta/<path>
//
// 不映射（保持直连官方）：
//   - 账号 API（Microsoft / Yggdrasil / LittleSkin）、Modrinth / CurseForge、authlib-injector；
//   - versions.minecraftforge.net 的 promotions_slim.json；
//   - client.jar；
//   - 纯数字资源索引（如 5.json，镜像没有对应端点）；
//   - 所有 POST 请求（http_post_memory 不经过 mirror_rewrite）。
//
// 扩展方式：在 mirror_rewrite() 中按现有顺序追加 rewrite_* 分支，新增 host 用 starts_with()
// 精确匹配，避免把无关 URL 导向镜像。
//
#include "mirror.h"
#include <stdio.h>
#include <string.h>

#define BMCLAPI_BASE "https://bmclapi2.bangbang93.com"

static int g_enabled = 0;

void mirror_set_enabled(int on) { g_enabled = on ? 1 : 0; }

int mirror_enabled(void) { return g_enabled; }

static int starts_with(const char *s, const char *prefix) {
  return strncmp(s, prefix, strlen(prefix)) == 0;
}

// 拼 BMCLAPI_BASE + mid + tail；溢出返回 0
static int build(const char *mid, const char *tail, char *out, size_t out_size) {
  int len = snprintf(out, out_size, "%s%s%s", BMCLAPI_BASE, mid, tail);
  return len > 0 && (size_t)len < out_size;
}

// https://<官方 maven>/<path> → https://bmclapi2.bangbang93.com/maven/<path>
static int rewrite_maven(const char *url, char *out, size_t out_size) {
  static const char *const hosts[] = {
      "https://libraries.minecraft.net/",
      "https://maven.minecraftforge.net/",
      "https://maven.neoforged.net/releases/",
      "https://files.minecraftforge.net/maven/",
  };
  for (size_t i = 0; i < sizeof(hosts) / sizeof(hosts[0]); i++) {
    size_t len = strlen(hosts[i]);
    if (starts_with(url, hosts[i]))
      return build("/maven/", url + len, out, out_size);
  }
  return 0;
}

// piston-meta 的 version_manifest 镜像到同名路径
static int rewrite_manifest(const char *url, char *out, size_t out_size) {
  static const char *const prefixes[] = {
      "https://piston-meta.mojang.com/",
      "https://launchermeta.mojang.com/",
  };
  for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++) {
    size_t len = strlen(prefixes[i]);
    if (starts_with(url, prefixes[i]) &&
        starts_with(url + len, "mc/game/version_manifest")) {
      return build("/", url + len, out, out_size);
    }
  }
  return 0;
}

// https://piston-meta.mojang.com/v1/packages/<sha>/<version>.json
//   → https://bmclapi2.bangbang93.com/version/<version>/json
// 资源索引（<数字>.json）也走这个路径格式，但镜像没有对应端点，靠下面的
// 纯数字判断跳过，避免把索引请求导向一个必定 404 的地址。
static int rewrite_version_json(const char *url, char *out, size_t out_size) {
  const char *prefix = "https://piston-meta.mojang.com/v1/packages/";
  if (!starts_with(url, prefix))
    return 0;
  const char *rest = url + strlen(prefix);
  const char *slash = strrchr(rest, '/');
  if (slash == NULL || slash[1] == '\0')
    return 0;

  char name[160];
  snprintf(name, sizeof(name), "%s", slash + 1);
  char *dot = strrchr(name, '.');
  if (dot != NULL && strcmp(dot, ".json") == 0)
    *dot = '\0';
  if (name[0] == '\0')
    return 0;

  // 纯数字 = 资源索引（如 5.json），镜像没有这个端点，不映射
  int all_digits = 1;
  for (const char *p = name; *p; p++)
    if (*p < '0' || *p > '9')
      all_digits = 0;
  if (all_digits)
    return 0;

  int len = snprintf(out, out_size, "%s/version/%s/json", BMCLAPI_BASE, name);
  return len > 0 && (size_t)len < out_size;
}

int mirror_rewrite(const char *url, char *out, size_t out_size) {
  if (url == NULL || out == NULL || out_size == 0)
    return 0;

  if (rewrite_maven(url, out, out_size))
    return 1;
  if (rewrite_manifest(url, out, out_size))
    return 1;
  if (rewrite_version_json(url, out, out_size))
    return 1;

  // 资源对象：resources.download.minecraft.net/<前两位>/<hash>
  //   → bmclapi2.bangbang93.com/assets/<前两位>/<hash>
  const char *res = "https://resources.download.minecraft.net/";
  if (starts_with(url, res))
    return build("/assets/", url + strlen(res), out, out_size);

  // Fabric 元数据：meta.fabricmc.net/<path> → fabric-meta/<path>
  const char *fabric = "https://meta.fabricmc.net/";
  if (starts_with(url, fabric))
    return build("/fabric-meta/", url + strlen(fabric), out, out_size);

  return 0;
}
