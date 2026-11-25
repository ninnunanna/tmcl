# BMCLAPI 镜像（v2）

状态：**已实施**（2026-11-25，分支 `feat/bmclapi-mirror`）。

## 目标

配置页的 `download_source` 决定下载源：

- `Official`：只请求官方地址；
- `BMCLAPI`：优先请求 BMCLAPI 镜像，镜像没有对应端点或请求失败时回退官方。

不改变任何调用点的代码，全部在 HTTP 层完成。

## 为什么需要

`maven.neoforged.net` 在国内部分网络会被 DNS 污染（实测解析到
`31.13.83.34` / `2a03:2880:f127:83:face:b00c:0:25de`），官方源不可达时
Forge/NeoForge 元数据、installer、库都下不动。BMCLAPI 提供完整镜像。

## 为什么镜像优先（v1 是官方优先）

v1 的做法是「官方优先、失败重试镜像」，理由是官方能通时不必绕路。实际用起来
有两个问题：

- 选了 BMCLAPI 却仍然先连官方：官方不通时，每个文件都要先等满一次连接超时
  （默认 15s）。装 NeoForge 时有几十个库文件，白白多花几十秒到几分钟。
- `curl --show-error` 把每次失败都打到终端，日志里满屏 `curl: (28)`，看起来
  像安装失败，实际镜像已经下载成功。

现在配置项直接决定首选源，语义与名字一致；镜像缺端点或失败时再回退官方，
不会比 v1 更难用。

## 实现

| 文件 | 作用 |
|------|------|
| `src/common/mirror.c,h` | 开关（`mirror_set_enabled` / `mirror_enabled`）与 URL 映射（`mirror_rewrite`），无网络 IO |
| `src/common/http.c` | 开关打开时先改写为镜像地址请求，失败再请求官方地址 |
| `src/config/config.c` | `sync_mirror()` 在 `config_init` / `download_source` 修改 / `reset_config` 时同步开关 |

`http_post_memory` **不**走镜像（账号/认证接口没有镜像端点）。并行下载
（`dl_one`）不再传 `--show-error`，curl 的 stderr 不会和多线程日志交错，失败
统一由 `log_item` 打 `FAIL`。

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
- **资源索引**（`piston-meta…/<digit>.json`）与版本 JSON 共用路径格式。镜像没有
  该端点，`mirror_rewrite` 用「纯数字文件名」判断跳过，直接走官方。
- **client.jar**（`piston-data.mojang.com/v1/objects/<hash>/client.jar`）不映射：
  镜像端点需要版本号，而 HTTP 层拿不到。官方源当前可达，暂不需要。
- 镜像失败回退官方时会多花一次镜像请求的时间；`connect_timeout_sec` 由调用方
  控制，默认 15s（见 `http.c` 的 `HTTP_DEFAULT_CONNECT_TIMEOUT`）。

## 验证

- `superpowers/features/2026-11-25-bmclapi/test_mirror.c`：映射表 13 组断言
  （含资源索引不映射）。
- `superpowers/features/2026-11-25-bmclapi/test_http_mirror.c`：假 curl 验证
  「关闭镜像只请求官方 1 次」「开启镜像直接请求镜像 1 次」「镜像失败后回退
  官方」「不可映射 URL 不重试」。
- 真机实测：`maven.neoforged.net` 被污染时，镜像直接取回 metadata（69696 字节，
  113 个 26.3.x 版本）与 installer（3693618 字节，含 `install_profile.json`）。

## 扩展方式

往 `src/common/mirror.c` 加一条前缀匹配即可；新增映射必须同步上表与
`test_mirror.c`，并确认镜像端点真实可用（`curl -4 -sL -o /dev/null -w '%{http_code}'`）。
