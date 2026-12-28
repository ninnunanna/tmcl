# 依赖、外部命令与 HTTP 层

> 状态：**已实施**（2026-11-28 随 docs 目录拆分；2026-12-28 迁移 libcurl）。

## 构建依赖

`gcc`、ncursesw、cjson、libcurl、pthread。Makefile 链接
`-lncursesw -lcjson -lcurl -lpthread`。

```bash
sudo apt install gcc libncurses-dev libcjson-dev libcurl4-openssl-dev unzip
sudo pacman -S gcc ncurses cjson curl unzip
```

## 运行时外部命令

由 `popen` / `system` / `fork+exec` 调用：

| 命令 | 用途 |
|------|------|
| `unzip` | 解 Forge 安装包（`install_profile.json` 等） |
| `java` | 跑 Forge/NeoForge processors |

## HTTP 与 JSON 层

网络请求统一走 `src/common/http.h`（libcurl 实现），调用点不要直接调用 libcurl：

- `http_get_memory()` / `http_post_memory()` 读取响应体，`http_download_file()` 落盘。
- 内存请求传输失败返回 NULL；`status_out` 非 NULL 时写入 HTTP 状态码（0 表示网络层失败）。
- 下载失败或取消会删除目标半成品；取消由写回调与进度回调检查 `cancel`，无数据流动时最迟约 1 秒响应。
- JSON 文件读写走 `src/common/json.h`：`json_read_file()` / `json_write_file()`。
- 未显式指定时 connect timeout 默认 15s（`src/common/http.h:16`）。
- 每个线程复用一个 easy handle（`curl_easy_reset()` 保留连接/DNS/TLS 缓存），进程内再用 `CURLSH` 共享 DNS 与 TLS session；若以后安装下载线程数成为瓶颈，library/assets 批量下载再改用 libcurl multi。

## BMCLAPI 镜像

`download_source=BMCLAPI` 时，HTTP 层对能映射的 URL 只请求镜像，失败直接按失败返回，
不再回退官方；调用点无需关心当前用的是哪个源。

- 开关与 URL 映射：`src/common/mirror.c` 的 `mirror_set_enabled()` / `mirror_enabled()` /
  `mirror_rewrite()`。`mirror_rewrite()` 是纯字符串映射，不联网。
- 调用：`src/common/http.c` 在请求前调用 `mirror_rewrite()`，命中映射的 URL 只走镜像，
  失败即返回；映射不到的 URL 直连官方。
- 配置同步：`src/config/config.c` 的 `sync_mirror()`，在启动读配置、切换
  `download_source`、重置配置时调用。
- 例外：`http_post_memory()` 不走镜像；账号 API、Modrinth/CurseForge、
  authlib-injector 始终直连官方。
- 结果：镜像缺文件或不可达时，安装与 check & complete 会直接失败，不会改走官方。
- 映射表（host → 路径规则）与「不映射」清单写在 `src/common/mirror.c` 顶部注释里，
  加新规则时同步那里。
