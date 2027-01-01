# TODO — 开发待办

## wiki 已知问题逐一修复（2027-01-01，进行中）

- [x] 1. 全局 `jvm_args` 启动时不生效：`src/version/version.c` 新增
      `append_jvm_args_text()`，现代 `arguments` 与旧版 `minecraftArguments`
      两条分支都按「全局先、版本级后」追加到 `-cp` 之前，逐 token 检查
      `args[300]` 上限（预留 16 槽）。验证：`make clean && make` 0 warning；
      tmux + 假 java 记录 argv，两分支均确认全局参数在版本级之前且都在
- [x] 2. `isolate=no` 时 Mods 页仍读 `<game_dir>/versions/<name>/mods`：
      `src/version/version.c` 的 `init_versions()` 原先把每个版本的 `isolate`
      硬编码为 1；改为每次扫描时从全局 `isolate` 同步（`no` → false）。验证：
      `make clean && make` 0 warning；tmux 实测 `isolate=no` 显示
      `<game_dir>/mods/sharedmod.jar`，`isolate=yes` 显示版本目录的
      `isolatedmod.jar`
- [x] 3. 模组版本页 Version/Loader/As 为空操作，只有 Install 生效：
      `src/mod/mod_version_page.c` 顶栏在模组加载器前显示目标 MC 版本，
      去掉空操作的 Version/Loader 操作与 `&download` 行，底栏改为
      `[i]nstall [a]s`，最后一行顶格显示下载路径；`a` 预填当前路径进入
      行内编辑（Enter 确认 / Esc 取消，长路径水平滚动），安装时使用编辑后
      的路径保存主文件，CLI 输出 `Target path: <dest>` 显示实际路径。
      `src/mod/mod_deps.{h,c}` 的 `mod_deps_run()` /
      `download_all()` 增加主文件目标路径参数，依赖仍下载到 mods 目录。
      验证：`make clean && make` 0 warning；tmux 实测布局、`a` 预填/取消/
      改名，以及默认与自定义路径均完整下载 1578370 字节。
- [x] 4. 版本重命名用 gameVersion 作旧目录名；rename 后可能写出空 tmcl.json：
      `src/version/version.c` 的 `rename_version()` 先保存旧 `name`，再用它
      重命名版本目录及内部 `.jar`/`.json`；删除 rename 后无条件调用的
      `save_version_config()`，避免生成空 `{}` 的 `tmcl.json`；目标版本名
      已存在（或为空）时拒绝重命名，避免 `mv` 把旧目录移进目标目录。验证：
      `make clean && make` 0 warning；tmux 实测自定义名称版本 `my-121` 重命名
      成功且不生成 `tmcl.json`，同名 `1.21.1` 目录不受影响，原有 `tmcl.json`
      随目录保留；重命名为已存在的版本被拒绝，两个版本目录保持不变。
- [ ] 5. 无下载进度条与 SHA1 校验；check & complete 只检查存在性
- [x] 6. 缺 MemAvailable 时 MemTotal 回退算出约 49%：
      `src/config/config.c` 新增 `auto_memory_mb()` 分段算法，`detect_memory_mb()`
      完整读取 `/proc/meminfo`（先记 MemTotal 再读 MemAvailable，不再提前 break），
      有 MemAvailable 时扣 256 MiB 后按五段斜率分配，缺 MemAvailable 时用
      `(MemTotal - 1 GiB) × 0.5` 估算后走同一分段；结果夹 512–16384 MiB、
      按 64 MiB 向下对齐，无有效数据回退 2048。同步更新 `AGENTS.md`、
      `docs/features/version-config.md`。验证：`make clean && make` 0 warning；
      19 个模拟 `/proc/meminfo` 场景全部通过，真实环境启动假 Java 得到
      `-Xmx5952m`（8 GiB MemAvailable）与配置页 `auto(6848)`（10 GiB）。
- [x] 7. 离线皮肤弹窗写着可清空，留空却保持当前路径；路径不校验：
      `src/account/account.c` 的 `set_skin_popup()` 留空回车清空 `skin_path`，
      Esc/Ctrl-C 取消并保持原值；新增 `valid_skin_file()` 校验存在、普通文件、
      PNG 签名/IHDR 与 64x64 尺寸，失败时显示错误并留在弹窗重新输入。
      同步更新 `AGENTS.md` 与 `docs/specs/account-system.md`。验证：
      `make clean && make` 0 warning；tmux 实测 Esc 保持、不存在/非 PNG/32x32
      均报错且不写入，64x64 PNG 保存成功，空回车清空为 `""`。
- [x] 8. authlib-injector 下载失败不报错，启动时不注入：
      `src/version/version.c` 新增 `valid_jar_file()` 校验 PK 头与 ZIP 中央目录
      结束标记；`begin_version()` 在 littleskin/third_party 启动前检查缓存，
      缺失/无效时用带 15s 连接 / 60s 总超时与 HTTP 错误检查的 `HttpOpts`
      下载 latest.json 与 JAR，并校验下载结果；任一步失败打印具体 `ERROR:`
      并用 `Launch failed` 闭合任务、等待回车返回，不再启动 Java；成功时
      继续注入 `-javaagent:...` 与 `-Dauthlibinjector.side=client`。
      同步更新 `AGENTS.md` 与 `docs/specs/account-system.md`。验证：
      `make clean && make` 0 warning；tmux 实测元数据失败报错且未启动 Java，
      无效缓存被删除后重下失败不启动，有效缓存与真实下载均正确注入。
- [ ] 9. check & complete 不补下缺失的 asset index

## 安装页选择器光标越界修复（2027-01-01，已实施）

- [x] `src/version/install_ui.c`：`pick_modloader()` / `pick_type()` /
      `pick_version()` 的 `j`/`k` 边界判断因运算符优先级只约束方向键，改为
      `(c == 'j' || c == KEY_DOWN) && sel < 上限` 与
      `(c == 'k' || c == KEY_UP) && sel > 0`
- [x] `src/version/forge_meta.c`：`pick_fabric_loader()` / `pick_forge_version()`
      同型问题一并修复
- [x] 验证：`make clean && make` 0 warning；tmux 实测 Type（4 项）、Version（105 项）、
      ModLoader（4 项）、Fabric Loader（255 项）、Forge（72 项）五个选择器，
      `k` 连按停在首项、`j` 连按越过末项后停在末项

## 启动日志补充内存信息（2027-01-01，已实施）

- [x] `src/version/version.c`：Java 行后新增 `==> Memory: N MB`；Java、
      Memory、Main class、Asset index、Natives dir、Minecraft running
      统一改为 `log_step(LOG_INFO, ...)` 蓝色 `==>`，退出行仍由 `log_task`
      收尾；同步更新 `docs/specs/cli-output-style.md` 启动样张。验证：
      `make clean && make` 0 warning；tmux + 假 `/proc/meminfo`/假 Java 实测
      8 GiB → `Memory: 5952 MB` / `-Xmx5952m`，10 GiB → `Memory: 6848 MB` /
      `-Xmx6848m`，6 行均为蓝色 `==>`。

## memory 校验补全（2026-12-28，已实施）

- [x] `src/version/version.c`：`begin_version` 读取版本级 `memory_override`
      改为 `strtol` + 512–32768 校验，非法回退全局
- [x] `src/config/config.c`：全局配置页 `memory` 输入限制 512–32768，非法保持
      原值并提示；`config_get_memory_mb()` 对纯数字结果 clamp 到 512–32768
- [x] 验证：`make clean && make` 0 warning

## 已知缺口清理：config.c 嵌套 case 与 version.c 调试残留（2026-12-28，已实施）

- [x] `src/config/config.c`：把 `h`/`l`/Enter 的 `case` 移出 `r` 分支的
      `if` 体，与外层 `switch(ch)` 同级
- [x] `src/version/version.c`：`mod()` 索引非法时删掉写 `/tmp/mod_idx`
      的 `system()` 调试块，直接 `return`
- [x] 验证：`make clean && make` 0 warning

## config.c 自由文本输入修复（2026-12-28，已实施）

背景：`game_dir` 输入后调的是 `remove_trailing_slash("input")`（字面量），
末尾 `/` 不会被去掉；且 `input[1024]` 用 `strcpy` 写入 128 字节的
`ConfigItem.value` 存在溢出风险。

- [x] `src/config/config.c`：改传变量 `input`，写入改为 `snprintf` 按容量截断
- [x] 验证：`make clean && make` 0 warning

## libcurl 替换外部 curl（2026-12-28，已实施）

设计：`superpowers/specs/2026-12-28-libcurl-http-design.md`（已实施）；
实施计划：`superpowers/plans/2026-12-28-libcurl-http.md`。分支 `refactor/libcurl-http`。

- [x] `src/common/http.c`：libcurl easy handle 重写，删除 fork/exec 外部 curl
- [x] 调用方：`install_fetch.c` 清理 FORK/WAIT 结果码与日志；
      `mod_deps.c` / `mod_version_page.c` 删除 `progress_bar`
- [x] `Makefile`：链接 `-lcurl`
- [x] 性能：线程局部 easy handle 复用、进程共享 DNS/SSL session 缓存、
      内存请求启用压缩、下载 64 KiB 缓冲
- [x] 验证：`make clean && make` 0 warning；`superpowers/tmp/run_http_tests.sh`
      全模式 PASS、10 轮 threads/cancel、bench 32×200 约 35.6ms / 32 连接
- [ ] 模组下载进度条用 `CURLOPT_XFERINFOFUNCTION` 回调恢复
      （`mod_deps.c` / `mod_version_page.c`）
- 未来若安装下载线程数成为瓶颈，再把 library/assets 批量下载改为 libcurl multi（方案 B）。

## incompatible 依赖误报冲突修复（2026-12-20，已实施）

背景：Modrinth `incompatible` 只是"不要和它一起用"的声明；LambDynamicLights
声明与 RyoamicLights / Sodium Dynamic Lights 不兼容，但两者未安装，安装时仍报
2 个 Conflict。

- [x] `src/mod/mod_deps.c`：`collect_conflicts` 只在对方已安装（未禁用）或本次
      将安装（主模组 / 必需闭包 / 已选可选）时记录冲突
- [x] `src/mod/mod_deps.c`：安装集合收集完后再统一收冲突（含版本替换、选入可选
      后的重判），冲突按文本去重
- [x] `src/mod/mod_deps.c`：installed 比对归一化 mod id / slug（去 `-` `_` 小写），
      修复 `sodium_dynamic_lights` 与 slug `sodium-dynamic-lights` 不匹配
- [x] 验证：`make clean && make` 0 warning；真实 mods 目录（无冲突模组）安装
      LambDynamicLights 显示 `1 dependencies`；塞入启用冲突 jar 显示对应 Conflict，
      禁用后不显示；合成 set 验证必需/已选可选/未选可选判定

## 账户输入框鼠标滚轮 / resize 退出修复（2026-12-20，已实施）

背景：账户输入时鼠标滚轮发出的 ESC 序列被当成取消，窗口 resize 会让
`getnstr` 返回 `ERR` 并提前结束输入。

- [x] `src/account/account.c`：过滤鼠标/终端 ESC 序列，单独 Esc 仍取消
- [x] `src/account/account.c`：用 `read_text_line()` 替代 `getnstr`，
      支持 UTF-8、退格、密码掩码并忽略 `KEY_RESIZE`
- [x] 离线用户名、LittleSkin、Custom Yggdrasil、皮肤路径输入全部接入
- [x] `src/main.c`：`set_escdelay(25)`，缩短 Esc 取消等待
- [x] 验证：`make clean && make` 0 warning；tmux 手测滚轮/resize/Enter/Esc；
      方向键；fake curl 完整 LittleSkin 登录

## Microsoft 登录状态栏残留修复（2026-12-20，已实施）

背景：登录状态更新为更短文本时，未清除旧行尾，出现 `Approved. Loading
profile...nse...craft...`。

- [x] `src/account/account.c`：设备码轮询和后续登录阶段更新状态行前清除整行
- [x] 验证：`make clean && make` 0 warning；tmux + fake curl 确认 approved 与
      slow_down → checking 切换均无残留

## Microsoft 登录错误可见性与设备码流程修复（2026-12-19，已实施）

背景：Codeberg issue #1——设备码授权完成后轮询返回 `invalid_grant`，错误被挤在设备码
界面最后一行，用户看不到原因。协议探针确认 v2 consumers 端点配 title id 会返回
`AADSTS700016`，因此改用 live.com + Minecraft 官方 Java 版 `MBI_SSL` scope。
分支 `fix/microsoft-device-flow`。

- [x] `src/account/account.c`：`MS_SCOPE` 改为 `service::user.auth.xboxlive.com::MBI_SSL`；
      设备码轮询用 `grant_type=device_code`；refresh 带同一 scope
- [x] `src/account/account.c`：设备码请求/轮询读取 `error`/`error_description`；
      `authorization_pending` 继续、`slow_down` interval +5s，常见错误映射提示
- [x] `src/account/account.c`：新增整屏错误页（折行、错误码、Microsoft 描述、等待按键）；
      `ms_full_login` 全部失败路径走错误页，取消显示 `Login cancelled.`
- [x] `docs/specs/account-system.md` 更新端点/scope、轮询与错误页契约；
      `README.md` / `README.zh.md` 补常见登录错误说明
- [x] 验证：`make clean && make` 0 warning；fake curl + PTY 覆盖完整成功（ASAN）、
      `invalid_grant`、设备码 400 与取消路径

## 模组列表显示 jar 内元数据（2026-11-29，已实施）

设计：`superpowers/specs/2026-11-29-mod-list-metadata-design.md`（已批准）；
实施计划：`superpowers/plans/2026-11-29-mod-list-metadata.md`。分支 `feat/mod-list-metadata`。

- [x] `mod_jar.{h,c}`：5 种元数据 + MANIFEST 回退；harness 覆盖 5 个真实 jar 与合成 jar
- [x] `mod.h`：`ModEntry` + `ModState.entries`
- [x] `mod.c`：`mod_init` 填元数据/大小、两行绘制、启用/禁用/删除、重扫 cleanup
- [x] `mod_deps.c`：`jar_mod_id()` 薄封装
- [x] `AGENTS.md` / `CHANGELOG.md` / 设计文档状态
- [x] 验证：`make clean && make` 0 warning；harness；页面手测（启用/禁用/删除/滚动/空列表/坏 jar）

验证结果（2026-11-29）：两个 harness exit=0，手测矩阵全部通过，临时版本
`tmcl-mod-test` 已删除。

## 模组删除二次确认（2026-11-29，已实施）

背景：模组页按 `d` 直接 `remove()`，误触就丢模组。

- [x] `src/mod/mod.c`：新增 `confirm_delete_mod()`，清屏显示 `Delete mod:` + 文件名
      （禁用态标 `(disabled)`）+ `Are you sure? [y/N]`，只有 `y`/`Y` 继续
- [x] 取消路径清屏后由主循环重绘列表，不删文件
- [x] 验证：`make clean && make` 0 warning；pty 实跑 `d`→`n` 取消（文件仍在）、
      `d`→`y` 删除启用/禁用模组，列表与「(no mods installed)」正确刷新
- [x] `AGENTS.md` 页面表与模组机制、`devlog/CHANGELOG.md` 记录

## 离线账户支持中文用户名（2026-11-29，已实施）

背景：Account 页新建离线用户时，中文用户名被按字节白名单过滤成空串，函数直接
`return`，用户既建不了账户也看不到任何提示。

- [x] `src/account/account.h`：`username[32]` → `username[64]`（最多 16 个 UTF-8 字符）
- [x] `src/account/account.c`：`read_username()` 用 `getch()` 逐字节收（`getnstr` 按字节
      截断会切在半个字符上，退格也只删一个字节），退格删整个 UTF-8 字符，只显示完整字符
- [x] `src/account/account.c`：`check_offline_name()` 校验 ASCII 白名单 + 合法 UTF-8
      （超长编码 / 代理区 / 越界）、16 字符上限、UTF-8 locale（JVM 按 locale 解码 argv）
- [x] 失败按原因提示：太长 / 非法字符 / 非法编码 / 非 UTF-8 locale；空输入才静默取消
- [x] 验证：`make clean && make` 0 warning；pty 实跑中文名 / 空格名 / 退格 / 16 字符上限，
      UUID 与 `OfflinePlayer:<name>` 的 md5 一致
- [x] `docs/specs/account-system.md` 记用户名规则；`devlog/CHANGELOG.md` 记录

## 模组依赖处理审查修订（2026-11-28，用户五条意见，已实施）

设计：`superpowers/specs/2026-11-28-mod-deps-review-fixes-design.md`（用户批准）；
实施计划：`superpowers/plans/2026-11-28-mod-deps-review-fixes.md`。分支 `feat/mod-dependencies`。

- [x] `src/common/log.{h,c}`：`log_note2()` 两空格缩进；`docs/specs/cli-output-style.md` §3.4 登记
- [x] `src/mod/mod_api.{h,c}`：`ModDetail` 加 `slug[128]`
- [x] `src/mod/mod_deps.{h,c}`：release→beta→alpha 三级回退 + `version_flag` + `(beta)`/`(alpha)` 后缀
- [x] `src/mod/mod_deps.{h,c}`：jar 内 mod id 识别（unzip -p 五种元数据）、slug 比对、`(installed)` 标记、下载成功后删旧替换 + WARNING
- [x] `src/mod/mod_deps.c`：手动输入报错拆分 `dependency N is unavailable` / `Invalid input`
- [x] `src/mod/mod_version_page.c`：取消/下载失败路径 Press ENTER 暂停；两处下载超时 1200s
- [x] 验证：全矩阵走查（OPAC beta 回退、改名 fixture 替换、手动 "1 2"、Press ENTER 路径、NO_COLOR）
- [x] `devlog/CHANGELOG.md` 记录

## 模组下载依赖处理（2026-11-28，计划已定，待实施）

设计：`superpowers/specs/2026-11-28-mod-deps-design.md`（用户已批准，评审后定稿）；
实施计划：`superpowers/plans/2026-11-28-mod-dependencies.md`。分支 `feat/mod-dependencies`。

- [x] `src/mod/mod_api.{h,c}`：`ModDependency` / `MOD_MAX_DEPS 32` / `DEP_*`；`ModVersion` 加 `deps[]`、`date[]`；两源解析 dependencies 与 `date_published`/`fileDate`
- [x] `src/common/log.{h,c}`：`D()` 淡色标记（`\002` 哨兵 → `\033[2m`，NO_COLOR 丢弃，与 `B()` 不重叠）；`docs/specs/cli-output-style.md` 登记
- [x] `src/mod/mod_deps.{h,c}`（新）：`resolve_version`（过滤内 pinned 优先 → 回退 release + 黄字）、`fetch_project_name`、`collect_required_closure`（防环/深度 8/条目 64/版本冲突取较新）、`collect_conflicts`
- [x] `src/mod/mod_deps.c` 交互层：`print_dep_list`（自底向上编号、可选淡色）、`prompt_choice`（`[r]equired [a]ll [n]one [C]ancel` + Manual "1 3"/"1-3" + 二次询问 `[y/N]`）、`expand_selected_optionals`、`print_download_summary`、`download_all`（`(i/N)` + 进度条 + cached 跳过 + 收尾计数）、`mod_deps_run` 编排
- [x] `src/mod/mod_version_page.{h,c}`：`aaction_install` 返回 int + `NewModState*` 参数；无依赖走旧路径；取消不 free 留在版本页
- [x] 验证：`make clean && make` 0 warning；Iris/Botania 真实走查、冲突构造、手动输入、二次询问、NO_COLOR 无 ANSI 残留、取消回版本页
- [x] `devlog/CHANGELOG.md` 记录；README 移除 "does not handle mod dependencies"

## Microsoft 登录诊断（2026-11-24，已实施）

背景：排查 TMCL 无法登录 Microsoft 账户，根因在账号侧——该账号拥有 Java 版授权
（`entitlements/license` 四项 `PURCHASE`）但从未创建 Java 档案，`/minecraft/profile`
返回 404，官方启动器日志同样记录 `Account has no java profile setup`。tmcl 报错文案
在事实层面没错，但暴露了认证层的诊断缺陷：不看 HTTP 状态码、无超时、无重试，以及
`ms_xsts_auth` 的 XErr 诊断分支实际不可达（XSTS 的 XErr 走 401，原代码在取 Token
失败时就返回 NULL 了）。分支 `fix/ms-auth-diagnostics`。

- [x] `src/common/http.h`：`HttpOpts` 增加 `int *status_out`，非 NULL 时由内存请求写入状态码（0 = 网络层失败）
- [x] `src/common/http.c`：`run_curl_memory` 接状态码；请求带 `-w "\n@@TMCL_HTTP_STATUS:%{http_code}@@"`，读完 body 后剥离标记
- [x] `src/account/account.c`：`account_http_fetch` 增加 `status_out` 参数、`max_time_sec=30`/`connect_timeout_sec=10`、网络错误/429/5xx 重试 3 次
- [x] MS 各步按状态码分支：401 = token 失效、404 = 无档案、其它 = HTTP 错误；拥有权查询失败不再误报「不拥有」
- [x] `ms_xsts_auth` 回传 401 响应体里的 `XErr`，让封禁 / 无 Xbox 账号 / 儿童账号三条诊断真正可达
- [x] profile 404 文案改为「拥有 Java 版但尚未创建档案，先用官方启动器启动一次」
- [x] 验证：http 层单测（200/401/404/网络失败）+ 真实 token 请求 profile 得 200 + `./tmcl` 手动登录走查
- [x] 顺带修掉 `access_token[512]` 截断：实测 MC JWT 1078 字节、MS access token 1865 字节，
      改成 2048 + `ms_full_login` 长度检查；`new_token` / `ls_token` / `yu_token` / `ms_mc_token`
      同步放大

## Yggdrasil 角色绑定（2026-11-24，已实施）

背景：LittleSkin 换成 Yggdrasil Connect 令牌后，authenticate 返回的令牌没有绑定
角色 —— validate 403、refresh 400「请在刷新时指定角色」，重新登录也救不回来。
分支 `fix/littleskin-profile-binding`。

- [x] `ygg_refresh_req()`：refresh 请求体支持三种 `selectedProfile` 形式（不带 / 对象 / 字符串）
- [x] `ygg_refresh_token()`：依次尝试，401/403 与网络失败提前收工
- [x] `ygg_login()`：选好角色后补一次绑定；改绑失败则采用服务端已绑角色
- [x] `ygg_take_token()`：统一取令牌并做超长检查
- [x] 假服务端 `@unbound` 模式 + 7 项新断言（共 24 项）
- [x] `make clean && make` 0 warning
- [x] 用户重登后启动无警告（2026-11-24 21:42 实测：令牌 `selectedProfile` 已绑定、
      `validate` 204，启动成功）

## Yggdrasil clientToken 持久化（2026-11-24，已实施）

背景：LittleSkin 账户 token 过期后刷新必然 403 —— `ygg_refresh_token()` 把 profile UUID
当 clientToken 发出去，而服务端要求的是 authenticate 时那一个；刷新失败还是静默的。
分支 `fix/ygg-client-token`。

- [x] `AccountInfo.client_token[64]`，`accounts.json` 读写 `client_token`
- [x] `gen_client_token()`：UUID v4 形式随机值，authenticate 请求体里发送，服务端回传值优先
- [x] `ygg_refresh_token()` 三态返回；`validate` 按 200/204 判有效；只用落盘 clientToken
- [x] `account_refresh_token()` 返回 int，成功后 `account_write`（Yggdrasil 刷新结果原来不落盘）
- [x] `begin_version()` 在刷新被拒时提示重新登录
- [x] `ygg_auth()` 改用 cJSON 拼请求体（密码含引号/反斜杠不再拼坏 JSON）
- [x] 验证：假 Yggdrasil 服务端 16 项断言全过 + `make clean && make` 0 warning
- [x] LittleSkin 真实账号重登一次，`accounts.json` 写入完整 token 与 `client_token`，刷新返回 1

## 警告清零（-Wall 0 warning 目标）

现状：2026-10-17 全量重建统计 84 条警告。分布：
- install.c 36 条（truncation、`||` 中 `&&` 无括号、unused row/col）
- version.c 14 条、account.c 13 条（truncation、NUL 字节字面量、unused）
- mod.c 9 条、new_mod.c 4 条、config.c / mod_version_page.c 各 3 条
- main.c / home.c 各 1 条（unused）

### 全局约束（本计划所有任务通用）
- 行为保持不变：仅消除警告，不改功能语义；括号类按 GCC 建议加括号，保持既有 `||` 优先语义
- 缓冲区放大遵循 CLAUDE.md 缓冲区表；无法放大的用 `%.*s` 精度截断（真实内容远小于缓冲区，无实际截断）
- 未使用变量项目惯例 `(void)var;`（mod_version_page.c:20 已有先例）；整行未用则删除声明+getmaxyx
- 每个任务完成 → `make clean && make` 验证对应文件 0 warning → 一个 `refactor:` 提交

### Task 1: main.c + home.c（2 条）
- [x] main.c:143 title_bar getmaxyx 后加 `(void)row;`（col 在 152 使用）
- [x] home.c:114 home_page getyx 后加 `(void)cur_col;`（cur_row 在 115 使用）

### Task 2: config.c（3 条）
- [x] config.c:87 删除未使用的 `cJSON *item;`（循环内 89 行已重新声明）
- [x] config.c:568-569 change_config 删除 `int row, col;` 与 getmaxyx（均未使用）

### Task 3: account.c（13 条）
- [x] 7 处字符字面量内原始 NUL 字节（629/631/633/636/700/877/971 的 `'<NUL>'`）改为 `'\0'` 转义序列：`perl -pi -e "s/'\x00'/'\\0'/g" src/account/account.c`（已全量扫描，仅此文件含 NUL 字节）
- [x] 363 删除 `cJSON *sp = cJSON_GetObjectItem(j, "selectedProfile");`（未使用，选择逻辑走 availableProfiles）
- [x] 390-391 ygg_login 角色选择器循环内删除 `int row, col;` 与 getmaxyx（均未使用）
- [x] 441 ms_full_login getmaxyx 后加 `(void)col;`（row 在 621/647 使用）
- [x] 1189-1190 delete_account_popup 删除 `int row, col;` 与 getmaxyx（均未使用）

### Task 4: install.c（36 条）
- [x] 10 处括号（94/96/369/371/494/496/939/941/1184/1186）：`c == 'j' || c == KEY_DOWN && sel < N` → `c == 'j' || (c == KEY_DOWN && sel < N)`；'k'/KEY_UP 同理
- [x] pick_modloader 80：`int sel = cur, row, col;` → `int sel = cur;`；83 删除 getmaxyx
- [x] pick_type 355 删除 `int row, col;`；358 删除 getmaxyx
- [x] input_name 516-517 删除 `int row, col;` 与 getmaxyx
- [x] install_page 132 getmaxyx 后加 `(void)row;`（col 在 136 使用）
- [x] pick_version 470、pick_fabric_loader 915、pick_forge_version 1160 getmaxyx 后各加 `(void)col;`（row 均在下方使用）
- [x] parse_maven_xml 983：`char base_prefix[64]` → `[96]`、`char prefix[64]` → `[128]`（base ≤ 63、base_prefix ≤ 95、prefix 最坏 104）
- [x] resolve_data_value 1298：`char ext_cmd[1600]` → `[4096]`（tmp_path×2 + inner×2 + 字面量 ≈ 3284）
- [x] DlTask.dest（550 行）：`[512]` → `[1024]`（version_dir 511 + "/" + ".jar" + NUL = 517；client_jar_path 599；本地 dest 599）—— 修 2046/2516/2739/3110 四条
- [x] 5 处 `char lbl[300]`（2075/2493/3094/3134/3156）→ `[350]`；其后 `snprintf(t->label, sizeof(t->label), "%s", lbl);` 改为 `"%.*s"` 精度 `(int)sizeof(t->label) - 1`（防 lbl 扩容引入新警告）
- [x] do_legacy_forge_install 2576：`char ndir[512]` → `[1024]`（version_dir 511 + "/natives" 8 + NUL = 520）

### Task 5: version.c（14 条）
- [x] 83-84：`char jsonName[256]` / `char jarName[256]` → `[512]`（d_name 255 + 后缀 5）
- [x] 102：`char json_path[350]` → `[1600]`（versionPath 1023 + jsonName 511）
- [x] 691：`char injector_path[600]` → `[1200]`（home_dir 999 + 后缀 25）
- [x] 991-992 rename_version 删除 `int row, col;` 与 getmaxyx（均未使用）
- [x] 1017：`char mv_cmd[1280]` → `[2048]`（new_dir 599×2 + 名字 63/31 + 字面量 ≈ 1356）
- [x] 1031：`char json_path[600]` → `[1024]`（new_dir 599 + 名字 63 + 6）
- [x] 1223：`char dcmd[2100]` → `[4096]`（url 1023 + lib_path 511×2 + 字面量 ≈ 2130）
- [x] 1280：`char dcmd[1280]` → `[2048]`（obj_path 599×2 + first2 2 + hash 40 + 字面量 ≈ 1326）
- [x] 1329 version_config_page getmaxyx 后加 `(void)row;`（col 在 1331 使用）
- [x] 1452 version_page getmaxyx 后加 `(void)col;`（row 在 1460 使用）
- [x] 1748 bottom_bar getmaxyx 后加 `(void)col;`（row 在 1753 使用）

### Task 6: mod.c（9 条）
- [x] mod_init 24：`"%s"` → `"%.*s"` 精度 `(int)sizeof(state->version_dir) - 1`（selected_version_dir 2047 > 1024）
- [x] mod_init 33/36：`"%s/mods"` → `"%.*s/mods"` 精度 `(int)sizeof(state->mods_dir) - 6`（path 绑定时 1024 装不下 "/mods"）
- [x] mod_page 212：`char oldpath[1024], newpath[1024]` → `[1040]`（mods_dir 1023 + "/" + ".disabled" 9 + NUL = 1034）
- [x] mod_page 241：`char filepath[1024]` → `[1040]`

### Task 7: mod_version_page.c + .h（3 条）
- [x] .h：`char install_as[1024]` → `[1280]`（mods_dir 1023 + "/" + filename 255）
- [x] .c 197-198：`char dest[1024]` → `[1280]`；`char cmd[2048]` → `[4096]`（dest 1279 + download_url 1023 + 字面量 ≈ 2330）

### Task 8: new_mod.c（4 条）
- [x] 182 new_mod_page getmaxyx 后加 `(void)col;`（row 在 194 使用）
- [x] 263 mod_search_dld_json getmaxyx 后加 `(void)col;`（row 在 264 使用）
- [x] 584 action_modloader getmaxyx 后加 `(void)col;`（row 在 597 使用）
- [x] 628：`snprintf(state->loader, sizeof(state->loader), "");` → `state->loader[0] = '\0';`（-Wformat-zero-length）

### Task 9: 收尾
- [x] `make clean && make` 0 warning 验证
- [x] CHANGELOG.md 记录，本清单打勾

## V5 — java_path 选择器

现状：启动时 javaMajor 检测优先于全局 java_path，导致全局设置几乎无用。改为选择器 UI，java_path 默认值 `auto`。

- [x] 存储：ConfigState 新增 `user_java_paths[32][512]` + count，tmcl.json 新增隐藏键 `java_paths`（JSON 数组，config_write / config_init 读写），java_path 默认值改为 `auto`
- [x] 检测：`detect_java_paths()` 扫描 /usr/lib/jvm/*/bin/java（含 jre 变体）+ PATH 上的 java，realpath 去重
- [x] UI：change_config 中 java_path 分支改为三栏选择器（auto / detected / user added），操作栏 [c]hoose [n]ew [d]elete（new/delete 仅限用户栏），[n]ew 校验存在+可执行+realpath 不重复
- [x] 启动优先级：版本级覆盖 > 全局 java_path（非 auto）> javaMajor 检测 > /usr/bin/java 兜底

## V1 — Version Config 子页面 ✅

详见 `docs/features/version-config.md`

- [x] VersionInfo 新增 java_override / memory_override / jvm_args_extra
- [x] 读取/写入 `<version_dir>/tmcl.json`
- [x] Config 子页面 UI（java / memory / jvm / check / rename / delete）
- [x] 主页面底部栏改为 [b] [m] [p] [c] [n]（5 项）
- [x] begin_version 读取版本级覆盖配置
- [x] check & complete：扫描并补全缺失的 library + asset

---

## V2 — NeoForge 启动支持

NeoForge 是 Forge 的后继者（社区分裂产物），启动机制与 Forge 完全相同：
- `inheritsFrom` 继承原版
- `mainClass` 同为 `cpw.mods.modlauncher.Launcher`
- 使用现代 `arguments` 格式

改动很小，主要是 modloader 检测（JSON 中有 `neoforge` 字段）。

- [x] init_versions 识别 neoforge 字段 → modloader = "neoforge"
- [x] 版本列表显示 neoforge 类型

## V3 — 模组版本安装

在安装页面支持选择模组加载器（vanilla / fabric / forge / neoforge），根据选择下载对应加载器并合并到版本 JSON。

- [x] 安装页面新增 modloader 选择行（默认 vanilla）
- [x] Fabric 安装：从 Fabric meta API 拉取 loader 版本
- [x] Forge 安装：从 Forge maven 拉取版本列表
- [x] NeoForge 安装：从 NeoForge maven 拉取
- [x] 下载 loader JAR + 合并 libraries

## V4 — Mod 页面

版本页面 `[m]od` 按钮的功能：浏览版本目录下的 `mods/` 文件夹，启用/禁用模组。

- [x] 扫描 `<version_dir>/mods/` 下的 .jar 文件
- [x] 列表显示，支持启用/禁用（重命名 .jar → .jar.disabled）
- [ ] 支持打开 mods 文件夹（未实现：mod.c 无打开文件管理器代码）

---

## V5 — 版本级 Java 选择器（2026-10-31 完成）

版本配置子页的 Java 从文本输入改为选择器，并给 `java_path` 三态语义。

- [x] `detect_java_paths()` 从 config.c 导出（去 static + config.h 声明）
- [x] `begin_version` 三态分支：空=全局 / `auto`=忽略全局按版本探测 / 路径=直接使用
- [x] `pick_version_java_path()` 选择器：Global (全局值) / auto / Detected / User added
- [x] 版本配置页 Java / Memory 行显示 `global: <值>`
- [ ] 选择器改为与 Config 页 `change_java_path` 共享实现（目前是 version.c 内的精简副本）

---

## CLI 输出规范化（v1，已实施，待真终端复验）

统一成 `==>` / ` =>` / ` ->` 三级结构，只染箭头 + 加粗关键信息（v2 已改为
`>>>` / `==>` / ` ->`，见下节）。完整规范见 `docs/cli-output-style.md`。改造范围：
7 个文件 131 处 `printf`，现只剩 5 处交互提示。

- [x] 新增 `src/common/log.{c,h}`：`log_task` / `log_step` / `log_phase` / `log_sub` / `log_note` / `log_item`，`isatty` + `NO_COLOR` 降级，互斥锁 + 单次 `fwrite` 保证线程安全
- [x] `Makefile` 的 `$(wildcard src/common/*.c)` 自动收录 `log.c`，无需改动
- [x] `forge_modern.c` / `forge_legacy.c`（54 处）：换成新文案，删掉 `pre-selected` / `Selected` 这类 TUI 已选信息的重复打印
- [x] `install_fetch.c`（11 处）：逐项行改 `(n/total) label`，去掉 `OK`，失败行尾加红 `FAIL`
- [x] `install_vanilla.c`（16 处）、`version.c`（27 处，含启动与 check&complete）、`mod_version_page.c`（4 处）
- [x] 验证：`make clean && make` 0 warning；`grep -rn '\033' src/` 只命中 `log.c`；`NO_COLOR` / 非 tty 下输出纯文本（`test_log.c` 6 组断言全过）
- [x] 真终端跑一遍安装 + 启动 + 模组下载，确认颜色与层级符合 `docs/cli-output-style.md` 第 4 节样张（2026-11-28 用户实测通过，v2 复验一并覆盖）

---

## CLI 输出 v2：三色 `>>>`，`==>` 承担步骤与收尾（2026-11-28 完成）

大任务开头改用红黄绿三色 `>>>`，`==>` 同时表示步骤和收尾，` -> ` 成为阶段唯一写法。
规范见 `docs/cli-output-style.md`（已标「已实施」）。

- [x] `src/common/log.c`：新增 `put_arrow()` 输出 `>>>` 三色；`log_task_open` → `>>>`（保留前置空行）、`log_step` → `==>`、`log_phase` → `" ->"`；删除 `log_sub`
- [x] `src/common/log.h`：删 `log_sub` 声明，`log_task_open` 去掉无意义的 `LogStatus` 形参，注释同步
- [x] 7 处调用点去掉 `LOG_INFO` 实参（`version.c` ×2、`forge_legacy.c`、`forge_modern.c`、`install_vanilla.c` ×2、`mod_version_page.c`）
- [x] `docs/cli-output-style.md` 标「已实施」、补实施记录、删 v1→v2 差异表；`AGENTS.md` CLI 段落同步
- [x] 验证：`make clean && make` 0 warning；临时 harness 逐字节比对前缀列宽与颜色（pty / `NO_COLOR` / 非 tty）
- [x] 真终端跑一遍安装 + 启动 + 模组下载，对照规范 §4 样张确认颜色与层级（2026-11-28 用户实测通过）

---

## 打包与发布（2026-11-25，已实施）

让 `make install` 能被发行版打包工具接管，并准备 AUR 包。

- [x] `Makefile`：`install` / `uninstall` 支持 `DESTDIR` 与 `PREFIX`（默认仍 `/usr/local/bin`）
- [x] `Makefile`：链接加 `$(LDFLAGS)`，默认 `-Wl,-z,relro,-z,now`（FULL RELRO）；`CFLAGS ?= -O2`
- [x] 新增 `packaging/aur/tmcl-git/`（`PKGBUILD` + `.SRCINFO`），`package()` 走 `make DESTDIR="$pkgdir" PREFIX=/usr install`
- [x] 验证：`make clean && make` 0 warning；`make DESTDIR=/tmp/pkg PREFIX=/usr install` 落点正确；`makepkg -f` 构建成功、`namcap` 无 ELF 加固告警
- [ ] 发布 `tmcl-git` 到 AUR（AUR 账号加入本机 SSH 公钥后 push）

---

## docs 重组与 AGENTS 瘦身（2026-11-28，已完成）

设计：`superpowers/specs/2026-11-28-docs-structure-design.md`（不入库）。目标：docs 拆
`specs/` + `features/`，删 `docs/bmclapi-mirror.md`（映射表落到 `src/common/mirror.c`
顶部注释），AGENTS 下沉依赖、账户登录、版本级配置三处细节。纯文档与注释改动，无行为变化。

验证：链接检查、旧路径 grep、`make clean && make` 0 warning；未经明确指示不 commit。

审查重点（最容易漏的）：

- 移动后 AGENTS/docs 的相对链接断链，尤其 `docs/specs/`、`docs/features/` 前缀。
- `mirror.c` 注释与实际 `mirror_rewrite()` 顺序、例外一致：纯数字资源索引跳过、
  `promotions_slim.json`、`client.jar`、`http_post_memory` 不走镜像。
- AGENTS 下沉后仍保留「不要引入 libcurl」「三键非空才写入」等硬约束。
- CHANGELOG 与 TODO 其余已勾选条目保持原样，只更新设计点名的 `TODO.md:139` 路径。

### Task 1：新建 `docs/specs/dependencies.md`

**文件**：新建 `docs/specs/dependencies.md`（素材来自 `AGENTS.md:18-28`）。

- [x] 写 `docs/specs/dependencies.md`，状态行「已实施」，四节：
  - 构建依赖：`gcc`、ncursesw、cjson、pthread；Makefile 只链
    `-lncursesw -lcjson -lpthread`，不链 libcurl；`sudo apt install gcc libncurses-dev libcjson-dev curl unzip`。
  - 运行时外部命令：`curl`（全部 HTTP 请求）、`unzip`（解 Forge 安装包）、`java`（跑 Forge/NeoForge processors）。
  - HTTP 与 JSON 层：网络一律走 `src/common/http.h`（`http_get_memory` / `http_post_memory` /
    `http_download_file`），JSON 文件走 `src/common/json.h`（`json_read_file` / `json_write_file`）；
    未显式指定时 connect timeout 默认 15s（`http.h:18`）。
  - BMCLAPI：`download_source=BMCLAPI` 时先镜像、失败回退官方（2026-11-28 起改为
    只走镜像、不回退官方）；开关与映射在
    `src/common/mirror.c`（`mirror_set_enabled` / `mirror_enabled` / `mirror_rewrite`），
    调用在 `src/common/http.c`，配置同步是 `src/config/config.c` 的 `sync_mirror()`；
    `http_post_memory` 不走镜像，账号、Modrinth/CurseForge、authlib-injector 始终直连官方；
    映射表与例外见 `mirror.c` 顶部注释。
- [x] 验证：`test -f docs/specs/dependencies.md`；文档内不出现 `bmclapi-mirror.md`；
  `grep -c libcurl docs/specs/dependencies.md` ≥ 1。

### Task 2：移动三篇文档并更新 AGENTS 索引

**文件**：`docs/specs/cli-output-style.md`、`docs/specs/account-system.md`、
`docs/features/version-config.md`（`git mv`）；`AGENTS.md:224-244`；`src/common/log.h:5`；
`devlog/TODO.md:139`。

- [x] `mkdir -p docs/specs docs/features && git mv docs/cli-output-style.md docs/specs/ &&
  git mv docs/account-system.md docs/specs/ && git mv docs/version-config.md docs/features/`。
- [x] AGENTS 的 `docs/` 索引拆成两张表：`docs/specs/`（cli-output-style、account-system、
  dependencies）与 `docs/features/`（version-config）；保留「新增文档必须在对应表登记」；
  目录表里 `docs/` 一行改为「全项目规范（`specs/`）与功能参考（`features/`）」。
  specs 表沿用原文案并补 `docs/specs/` 前缀，dependencies 行写
  「依赖、外部命令、HTTP/JSON 层约定、BMCLAPI 镜像语义 — **已实施**」；features 表只有
  version-config 一行。
- [x] `docs/specs/account-system.md` 开头按 specs 规矩补状态行：`> 状态：**已实施**`。
- [x] AGENTS:196 的 CLI 规范链接、`src/common/log.h:5`、`devlog/TODO.md:139` 改到新路径。
- [x] 验证（仓库根）：
  `for f in $(grep -rhoE '\(docs/[^)]+\.md\)' AGENTS.md docs | tr -d '()'); do test -f "$f" || echo "MISSING $f"; done` 无输出；
  `grep -rn 'docs/cli-output-style.md\|docs/account-system.md\|docs/version-config.md' --exclude-dir=.git --exclude-dir=superpowers --exclude-dir=.superpowers .`
  只剩 CHANGELOG/TODO 历史条目。

### Task 3：映射表落到 `mirror.c`，删除 bmclapi 文档

**文件**：`src/common/mirror.c:1-5`（顶部注释）；删除 `docs/bmclapi-mirror.md`；
`AGENTS.md:28,113`、`src/version/forge_modern.c:26`；AGENTS 索引里的 bmclapi 行。

- [x] `mirror.c` 顶部加注释块：映射表（`libraries.minecraft.net`、`maven.minecraftforge.net`、
  `maven.neoforged.net/releases`、`files.minecraftforge.net/maven` → `/maven/<path>`；
  `resources.download.minecraft.net/<2>/<hash>` → `/assets/<2>/<hash>`；`meta.fabricmc.net` →
  `/fabric-meta/`；piston-meta / launchermeta 的 `version_manifest` 同名路径；
  `/v1/packages/<sha>/<ver>.json` → `/version/<ver>/json`）与例外（纯数字资源索引跳过；账号 API、
  Modrinth/CurseForge、authlib-injector、`promotions_slim.json`、`client.jar` 不映射；
  `http_post_memory` 不走镜像），并写明扩展方式（在 `mirror_rewrite()` 里按序加 `rewrite_*`）。
- [x] `git rm docs/bmclapi-mirror.md`；AGENTS 删该索引行，`:28` 指针改 `src/common/mirror.c`
  顶部注释，`:113` 改指向 `docs/specs/dependencies.md`；`forge_modern.c:26` 改指
  `src/common/mirror.c`。
- [x] 验证：`test ! -e docs/bmclapi-mirror.md`；`grep -rn 'docs/bmclapi-mirror.md'
  --exclude-dir=.git --exclude-dir=superpowers --exclude-dir=.superpowers .` 只剩
  CHANGELOG/TODO 历史；`sed -n '1,45p' src/common/mirror.c` 对照 `mirror_rewrite()` 逐条核对。

### Task 4：AGENTS 下沉三处细节

**文件**：`AGENTS.md`（依赖节、账户节、版本级配置节）。

- [x] 依赖节压成两行：依赖/外部命令/HTTP 与 JSON/BMCLAPI 链到
  `docs/specs/dependencies.md`；保留 **不要引入 libcurl**，网络统一走 `src/common/http.h`。
- [x] 账户节压成三行：四种 `type` + `account_refresh_token()`；登录链与 `accounts.json`
  格式链到 `docs/specs/account-system.md`。
- [x] 版本级配置节压成三行：三键与非空写入；`java_path` 三态与优先级、`global` 清除语义、
  Memory 校验、子页布局链到 `docs/features/version-config.md`。
- [x] 验证：`wc -l AGENTS.md` 约 250；`grep -q libcurl AGENTS.md` 与
  `grep -q '非空才写入' AGENTS.md` 均通过；三处链接目标存在。

### Task 5：全量验证与记录

- [x] 链接检查（Task 2 的命令）覆盖 `AGENTS.md` 与 `docs/**/*.md`，无 `MISSING`。
- [x] `make clean && make`：0 warning 0 error（`mirror.c` / `log.h` / `forge_modern.c`
  只改注释，确认没手滑）。
- [x] `git status --short` + `git diff --stat` 审阅；确认没动
  `packaging/aur/tmcl-git/src/tmcl-git/`。
- [x] `devlog/CHANGELOG.md` 加一条：docs 拆分、bmclapi 文档删除/映射表落 `mirror.c`、
  AGENTS 瘦身、验证结果。
- [x] 勾完本清单，向用户汇报；等明确指示再 commit。

---

## 待排期（无优先级，按需取用）

- [ ] 中文本地化：目前 UI 全英文，需引入字符串表与语言配置
- [ ] 下载进度条：安装与模组下载期间只有 `printf` 文本日志，没有单行刷新进度
- [ ] 文件 SHA1 校验：manifest 里已有 sha1，目前只校验 PK 魔数与文件存在性
- [ ] 资源包 / 光影包管理（对应 `resourcepacks/`、`shaderpacks/`）
- [x] BMCLAPI 下载源接线：`download_source=BMCLAPI` 时优先镜像、失败回退官方（2026-11-25）；2026-11-28 改为只走镜像、不回退官方（见 `docs/specs/dependencies.md`）
- [ ] quilt 加载器：安装器与 `init_versions` 不认 quilt，目前只作为模组筛选条件存在
- [ ] 版本级 `memory` 输入校验：现在走 `atoi()`，填 `abc` 会得到 `-Xmx0m`（全局有 `strtol` 校验）
- [ ] 固定长度字段的 `strncpy` 统一改成 `snprintf`，去掉 `Makefile` 里的 `-Wno-stringop-truncation`
- [ ] makepkg 传 `-D_FORTIFY_SOURCE=3` 时还有 22 条 `-Wunused-result`（`asprintf` 16、`system` 5、`fgets` 1），逐处补返回值检查
