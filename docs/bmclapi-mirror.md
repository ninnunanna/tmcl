# BMCLAPI 镜像（v1）

状态：**已实施**（2026-11-25，分支 `feat/bmclapi-mirror`）。

## 目标

配置页的 `download_cource` 从摆设变成生效开关：**官方 URL 优先，官方失败后
自动用 BMCLAPI 镜像重试一次**。不改变任何调用点的代码，全部在 HTTP 层完成。

## 为什么需要

`maven.neoforged.net` 在国内部分网络会被 DNS 污染（实测解析到
`31.13.83.34` / `2a03:2880:f127:83:face:b00c:0:25de`），官方源不可达时
Forge/NeoForge 元数据、installer、库都下不动。BMCLAPI 提供完整镜像。

不采用「BMCLAPI 优先」的原因：镜像本身也可能慢或挂，官方能通时没必要绕路。
失败重试的代价只有一次额外的连接超时（默认 15s）。

## 实现

| 文件 | 作用 |
|------|------|
| `src/common/mirror.c,h` | 开关（`mirror_set_enabled` / `mirror_enabled`）与 URL 映射（`mirror_rewrite`），无网络 IO |
| `src/common/http.c` | `http_download_file` / `http_get_memory` 失败且开关打开时，改写 URL 重试一次 |
| `src/config/config.c` | `sync_mirror()` 在 `config_init` / `download_cource` 修改 / `reset_config` 时同步开关 |

`http_post_memory` **不**走镜像（账号/认证接口没有镜像端点）。

## URL 映射表

| 官方 | BMCLAPI |
|------|---------|
| `libraries.minecraft.net/<path>` | `bmclapi2.bangbang93.com/maven/<path>` |
| `maven.minecraftforge.net/<path>` | `/maven/<path>` |
| `maven.neoforged.net/releases/<path>` | `/maven/<path>` |
| `files.minecraftforge.net/maven/<path>` | `/maven/<path>` |
| `resources.download.minecraft.net/<2>/<hash>` | `/assets/<2>/<hash>` |
| `meta.fabricmc.net/<path>` | `/fabric-meta/<path>` |
| `piston-meta.mojang.com/mc/game/version_manifest*.json` | 同名路径 |
| `launchermeta.mojang.com/mc/game/version_manifest*.json` | 同名路径 |
| `piston-meta.mojang.com/v1/packages/<sha>/<ver>.json` | `/version/<ver>/json` |

## 已知限制

- **不映射**：账号 API（Microsoft / LittleSkin / 自定义 Yggdrasil）、Modrinth /
  CurseForge、authlib-injector、`versions.minecraftforge.net` 的
  `promotions_slim.json`（镜像无此端点）。
- **资源索引**（`piston-meta…/<digit>.json`）与版本 JSON 共用路径格式，会被
  改写成 `/version/<digit>/json` 而 404；只发生在官方已失败时，不影响正常路径。
- **client.jar**（`piston-data.mojang.com/v1/objects/<hash>/client.jar`）不映射：
  镜像端点需要版本号，而 HTTP 层拿不到。官方源当前可达，暂不需要。
- 每次失败重试会多花一次连接超时（默认 15s，见 `http.c` 的
  `HTTP_DEFAULT_CONNECT_TIMEOUT`）；调用方可传更短的 `connect_timeout_sec`。

## 验证

- `superpowers/features/2026-11-25-bmclapi/test_mirror.c`：映射表 12 组断言。
- `superpowers/features/2026-11-25-bmclapi/test_http_mirror.c`：假 curl 验证
  「关闭镜像只请求 1 次」「开启镜像依次请求官方与镜像」「不可映射 URL 不重试」。
- 真机实测：官方 `maven.neoforged.net` 失败后经镜像取回 metadata（69696 字节，
  113 个 26.3.x 版本）与 installer（3693618 字节，含 `install_profile.json`）。

## 扩展方式

往 `src/common/mirror.c` 加一条前缀匹配即可；新增映射必须同步上表与
`test_mirror.c`，并确认镜像端点真实可用（`curl -4 -sL -o /dev/null -w '%{http_code}'`）。
