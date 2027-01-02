# TMCL 开发日志

## 2027-01-02 — fix: 部分选择器不支持方向键

### 背景
ncurses 启用 `keypad()` 后方向键返回 `KEY_UP`/`KEY_DOWN`，但部分选择器只判断了
`h`/`j`/`k`/`l`，导致界面能用字母移动却不能按方向键。

### 变更
- ✅ `src/config/config.c`：`download_source`、`mod_source`、`isolate` 三个二选一
  选择器补充 `KEY_UP`/`KEY_DOWN`。
- ✅ `src/account/account.c`：Yggdrasil 多角色选择器补充 `KEY_UP`/`KEY_DOWN`。
- ✅ `src/mod/new_mod.c`：模组加载器筛选弹窗补充 `KEY_UP`/`KEY_DOWN`。
- ✅ `AGENTS.md`：操作规范补充「字母键与方向键必须同步支持」。

### 验证
- `make clean && make` 通过（仅既有 `src/version/install_ui.c:86` unused `row` warning）。
- tmux 实测：三个配置选择器用方向键上下切换并写入 `tmcl.json`；模组加载器弹窗
  方向键切换高亮；模拟 Yggdrasil 双角色用方向键选到第二个角色并写入 `accounts.json`。

## 2027-01-02 — fix: 在线账户重复登录同一角色未查重

### 背景
同一 LittleSkin 账号可以选择相同角色重复登录，Microsoft / 自定义 Yggdrasil 登录
成功后也直接追加账户，没有检查是否已存在。

### 变更
- ✅ `src/account/account.c`：新增 `account_exists()`（同 `type` + 同 `uuid`，
  `third_party` 另要求 `auth_server` 相同）与 `show_duplicate_account()`；
  Microsoft / LittleSkin / 自定义 Yggdrasil 登录成功后命中已有账户时提示
  `Account '<name>' already exists!` 并返回；离线重名提示也改用同一函数。
- ✅ `docs/specs/account-system.md`：新增「重复账户检查」规则。

### 验证
- `make clean && make` 通过（仅既有 `src/version/install_ui.c:86` unused `row` warning）。
- 本地假 Yggdrasil + tmux：LittleSkin 首次添加 `LsRole` 成功、第二次被拦截；
  自定义 Yggdrasil 首次添加 `SameRole` 成功、第二次被拦截；`accounts.json` 未新增重复项。
- 回归：已有 `microsoft Test` 时添加离线 `Test` 仍成功，重复添加离线 `Test` 被拦截。

## 2027-01-02 — fix: 同名离线账户被跨类型重名检查误拦

### 背景
已登录 Microsoft 账户时，添加与它同名的离线账户会报 `Account 'xxx' already exists!`：
`new_account_popup()` 的重名检查直接比较所有账户的 `username`，没有区分 `type`。

### 变更
- ✅ `src/account/account.c`：离线账户重名检查只比较 `type == "offline"` 的账户；
  Microsoft / LittleSkin / 自定义 Yggdrasil 与离线账户允许同名（账户按数组位置和
  `selected` 选择，没有按用户名查找的逻辑）。
- ✅ `docs/specs/account-system.md`：补充同名规则。

### 验证
- `make clean && make` 通过（仅 `src/version/install_ui.c:86` 有上一提交遗留的
  unused `row` warning，未在本修复中改动）。
- tmux 实测：预置 `microsoft Test` 后添加离线 `Test` 成功，列表显示两条同名账户，
  `accounts.json` 写入两条；再次添加离线 `Test` 仍提示 `Account 'Test' already exists!`。

## 2027-01-01 — fix: 安装页选择器光标越界

### 背景
安装页 Type / Version / ModLoader 选择器用 `j`/`k` 移动时，光标可以越过首尾：
`if (c == 'j' || (c == KEY_DOWN && sel < 3))` 的边界判断因 `&&` 优先级更高，
只对方向键生效，`j` 会无限增大、`k` 会减到负数。

### 变更
- ✅ `src/version/install_ui.c`：`pick_modloader()`、`pick_type()`、
  `pick_version()` 改为 `(c == 'j' || c == KEY_DOWN) && sel < 上限` 与
  `(c == 'k' || c == KEY_UP) && sel > 0`。
- ✅ `src/version/forge_meta.c`：`pick_fabric_loader()`、`pick_forge_version()`
  同样写法一并修复（`sel` 越界会读 `versions[sel]` 越界）。

### 验证
- `make clean && make` 0 warning。
- tmux 实测：Type `k`×5 停在 release、`j`×10 停在 old_alpha；Version（105 项）
  `k`×5 停在首项、`j`×125 停在末项 `1.0`、`k`×125 回到 `26.4.1`；ModLoader
  `k`×5 停在 vanilla、`j`×10 停在 neoforge；Fabric Loader（255 项）`j`×275 停在
  末项 `0.1.0.48`；Forge（72 项）`j`×92 停在末项 `1.21.1-52.0.0`、`k`×92 回到首项。

## 2027-01-01 — fix: 启动日志补充内存并统一步骤样式

### 变更
- ✅ `src/version/version.c`：启动日志在 Java 行后新增 `==> Memory: N MB`；
  Java、Memory、Main class、Asset index、Natives dir、Minecraft running
  统一改用 `log_step(LOG_INFO, ...)` 输出蓝色 `==>`，最终退出行仍由
  `log_task` 收尾。
- ✅ `docs/specs/cli-output-style.md`：同步更新启动流程输出样张。

### 验证
- `make clean && make` 0 warning。
- tmux + 假 `/proc/meminfo`/假 Java：同一 `auto(9999)` 配置下，8 GiB
  `MemAvailable` 启动 `-Xmx5952m`，10 GiB 启动 `-Xmx6848m`，日志分别显示
  `==> Memory: 5952 MB` 与 `==> Memory: 6848 MB`；ANSI 捕获确认 6 行均为
  `\033[1;34m==>`，`>>> Launching` 保持三色。

## 2027-01-01 — fix: 重写自动内存分配与 MemTotal 回退

### 背景
`detect_memory_mb()` 遇到第一行 `MemTotal` 就 `break`，永远读不到后面的
`MemAvailable`；该分支先乘 `7/10`，循环后又乘 `0.70`，实际得到约 49% 总内存。

### 变更
- ✅ `src/config/config.c`：新增 `auto_memory_mb()`：有 `MemAvailable` 时先扣
  256 MiB 预留，再按可用内存五段线性分配（斜率 0.8/0.7/0.4/0.2/0.15）；
  缺 `MemAvailable` 时用 `(MemTotal - 1 GiB) × 0.5` 估算后走同一分段；结果
  限制在 512–16384 MiB 并按 64 MiB 向下对齐，无有效数据回退 2048。
- ✅ `src/config/config.c`：`detect_memory_mb()` 改为完整读取 `/proc/meminfo`，
  先记录 `MemTotal`、再读取 `MemAvailable`，不再提前 `break` 或重复乘 0.7。
- ✅ `AGENTS.md`、`docs/features/version-config.md`：同步自动内存算法与
  已知问题说明；`devlog/TODO.md` 勾选第 6 项。

### 验证
- `make clean && make` 0 warning。
- 19 个模拟 `/proc/meminfo` 场景（有/无 `MemAvailable`、无有效数据）全部通过：
  有 `MemAvailable` 时 0.5/1/2/4/8/16/64 GiB 分别得到 512/576/1408/3072/5952/9280/16384 MiB；
  无 `MemAvailable` 时 2/8/16/64/128 GiB 分别得到 512/2624/5568/12544/16384 MiB；
  无有效数据回退 2048 MiB。
- 真实环境 tmux + 假 Java 启动：8 GiB `MemAvailable` 时 argv 为 `-Xmx5952m`；
  配置页输入 `auto` 在 10 GiB 场景显示 `auto(6848)` 并写入 `tmcl.json`。

## 2027-01-01 — fix: authlib-injector 下载失败报错并中止启动

### 背景
littleskin/third_party 账户启动时，authlib-injector 的元数据获取、解析、下载
返回值都被忽略；失败时只打印下载步骤，随后因为文件不存在而跳过注入，游戏
在缺少认证代理的情况下继续启动；已有缓存也只检查了 PK 头。

### 变更
- ✅ `src/version/version.c`：新增 `valid_jar_file()`（PK 头 + ZIP 中央目录结束
  标记）；authlib-injector 缓存与下载结果都用它校验，无效缓存先删除。
- ✅ `src/version/version.c`：下载使用 `HttpOpts`（连接 15s、总 60s、
  `fail_on_http_error=1`），检查 `http_get_memory` / `http_download_file`
  返回值及 JSON；元数据抓取、解析、缺少 `download_url`、下载失败、JAR 无效、
  文件缺失、参数分配失败均给出具体错误。
- ✅ 失败时打印 `ERROR: <原因>` 与 `ERROR: Launch failed: <版本>`，等待回车
  返回，不启动 Java；成功路径保持注入 `-javaagent:<jar>=<server>` 与
  `-Dauthlibinjector.side=client`。
- ✅ `AGENTS.md`、`docs/specs/account-system.md`：补充下载/校验/中止语义；
  `devlog/TODO.md` 勾选第 8 项。

### 验证
- `make clean && make` 0 warning。
- tmux 实测（代理指向不可用端口）：显示 `==> ERROR: failed to fetch
  authlib-injector metadata`、`==> ERROR: Launch failed: testver` 与
  `Press Enter to return...`，假 java 未被调用。
- tmux 实测：缓存为仅含 PK 的无效文件时先删除再重下，失败后不启动 Java。
- tmux 实测：有效缓存与真实下载的 JAR 均被注入为 `-javaagent:<jar>=<auth_server>`
  与 `-Dauthlibinjector.side=client`，位于 `-cp` 之前。

## 2027-01-01 — fix: 离线皮肤弹窗支持清空并校验路径

### 背景
离线皮肤弹窗提示可以清空，但留空回车会保持当前路径；输入的路径也未做
任何校验，不存在的文件或非 PNG 文件也会直接保存。

### 变更
- ✅ `src/account/account.c`：`set_skin_popup()` 改为循环输入；留空回车清空
  `skin_path`，Esc/Ctrl-C 取消并保持当前路径；提示文案改为
  `(empty to clear, Esc to cancel)`。
- ✅ `src/account/account.c`：新增 `valid_skin_file()`，校验路径存在、是普通
  文件、PNG 签名与 IHDR 有效且尺寸为 64x64；校验失败时显示具体错误并留在
  弹窗重新输入，不修改当前路径。
- ✅ `AGENTS.md`、`docs/specs/account-system.md`：补充离线皮肤弹窗的清空/取消
  语义与 64x64 PNG 校验说明；`devlog/TODO.md` 勾选第 7 项。

### 验证
- `make clean && make` 0 warning。
- tmux 实测：弹窗初始提示与新文案正确；Esc 保持原路径；输入不存在的路径、
  非 PNG 文本、32x32 PNG 分别提示错误并停留在弹窗，原路径未被修改；
  输入 64x64 PNG 保存成功；再次打开留空回车后 `accounts.json` 的
  `skin_path` 变为 `""`，弹窗显示 `Current: (none)`。

## 2027-01-01 — fix: 修复自定义名称版本重命名与空 tmcl.json

### 背景
`rename_version()` 把 `gameVersion` 当作旧目录名，自定义名称的版本会移动错误
目录；版本配置页在 rename 后无条件调用 `save_version_config()`，没有版本级
覆盖时会写出一个空的 `{}` 的 `tmcl.json`。

### 变更
- ✅ `src/version/version.c`：`rename_version()` 在覆盖 `name` 前先保存旧
  `name`，用它重命名版本目录及内部 `.jar`/`.json`，不再使用 `gameVersion`；
  删除 rename 分支后无条件调用的 `save_version_config()`，已有 `tmcl.json`
  随目录移动保留；目标目录已存在（或名字为空）时拒绝重命名并提示，避免
  `mv` 把旧目录移进目标版本目录。
- ✅ `docs/features/version-config.md`：移除已修复的 rename 空 `tmcl.json`
  已知问题。
- ✅ `devlog/TODO.md`：勾选 wiki 已知问题第 4 项。

### 验证
- `make clean && make` 0 warning。
- tmux 实测：自定义名称版本 `my-121`（gameVersion 1.21.1）重命名为
  `renamed-ver`，目录、`renamed-ver.jar`、`renamed-ver.json` 和 JSON `id`
  均同步更新，旧目录 `my-121` 消失，未生成 `tmcl.json`。
- tmux 实测：存在另一个 `1.21.1` 版本时重命名 `my-121`，`1.21.1` 目录
  保持不变；`my-121` 原有的 `tmcl.json`（`{"memory":"2048"}`）随目录保留。
- tmux 实测：把 `a` 重命名为已存在的 `b` 时提示失败并停留在版本配置页，
  `versions/a` 与 `versions/b` 均保持原样，不再产生 `versions/b/a`。

## 2027-01-01 — fix: 模组版本页支持自定义安装路径并修正布局

### 背景
模组版本页底部的 `[v]ersion` / `[m]odlader` 操作实际为空操作，只有
`[i]nstall` 生效；`[a]s` 也无法修改下载目标。按用户方案整理页面布局并把
`[a]s` 做成可用的路径编辑器。

### 变更
- ✅ `src/mod/mod_version_page.c`：顶栏在模组加载器括号内的前部显示目标
  MC 版本；底栏改为 `[i]nstall [a]s`，去掉空操作的 Version/Loader 操作和
  `&download` 行；最后一行顶格显示当前下载路径。
- ✅ `src/mod/mod_version_page.c`：新增 `edit_install_as()`，按 `a` 时在
  最后一行预填当前路径并进入编辑（光标移动/退格/删除，Enter 确认，
  Esc/Ctrl-C 取消，长路径水平滚动）；`aaction_install()` 优先使用
  `install_as` 作为主文件目标路径。
- ✅ `src/mod/mod_deps.{h,c}`：`mod_deps_run()` / `download_all()` 增加
  主文件目标路径参数，依赖仍下载到 mods 目录。
- ✅ `src/mod/mod_version_page.c`：CLI 日志输出实际目标文件路径
  （`Target path: <dest>`），不再在带依赖安装时显示默认 mods 目录。
- ✅ `AGENTS.md`：更新模组版本页按键与底栏说明；`devlog/TODO.md` 勾选
  第 3 项。

### 验证
- `make clean && make` 0 warning。
- tmux 实测：顶栏 `Install Sodium for testver (1.21.1 fabric)`、底栏
  `[i]nstall [a]s`、最后一行顶格显示路径；`a` 进入编辑并预填原路径，
  Esc 保持原值，改名为 `-custom` 后安装文件按新路径保存；默认与自定义
  路径均下载完整 1578370 字节并输出 `Download complete`。
- tmux 实测改名 `-cli` 后安装日志输出
  ` -> Target path: .../sodium-fabric-0.8.15+mc1.21.1-cli`。

## 2027-01-01 — fix: Mods 页按全局 isolate 选择模组目录

### 背景
`init_versions()` 把每个版本的 `isolate` 硬编码为 1，从未同步全局 `isolate`，
导致 `isolate=no` 时 Mods 页仍读取 `<game_dir>/versions/<name>/mods`，
与 `begin_version` 的游戏目录选择不一致。

### 变更
- ✅ `src/version/version.c`：`init_versions()` 改为按全局配置 `isolate`
  （`config_get(ConfigState, "isolate")`）设置 `VersionInfo.isolate`，
  每次扫描版本列表时同步。
- ✅ `devlog/TODO.md`：勾选 wiki 已知问题第 2 项。

### 验证
- `make clean && make` 0 warning。
- tmux 实测：`isolate=no` 时 Mods 页显示 `<game_dir>/mods/sharedmod.jar`；
  `isolate=yes` 时显示 `<game_dir>/versions/testver/mods/isolatedmod.jar`。

## 2027-01-01 — fix: 启动时应用全局 jvm_args

### 背景
`begin_version` 只追加版本级 `jvm_args_extra`，全局配置 `jvm_args` 从未被读取，
与 `docs/features/version-config.md`「两者都生效，全局先加、版本级后加」不符。

### 变更
- ✅ `src/version/version.c`：新增 `append_jvm_args_text()`，按空格切分并逐项
  追加，检查 `args[300]` 上限（预留 16 槽）；现代 `arguments.jvm` 与旧版
  `minecraftArguments` 两条分支都先追加全局 `jvm_args`，再追加版本级
  `jvm_args_extra`，位于 `-cp` 之前。
- ✅ `devlog/TODO.md`：登记 wiki 已知问题修复清单，勾选第 1 项。

### 验证
- `make clean && make` 0 warning。
- tmux + 假 java 记录 argv：现代/旧版两条分支中全局参数均位于版本级参数之前、
  `-cp` 之前，且全部传入。

## 2026-12-28 — fix: 补全 memory 参数的上下限校验

### 背景
`begin_version` 用 `atoi()` 读取版本级 `memory_override`，手改 JSON 成
`abc` 会得到 `-Xmx0m`；全局 `memory` 配置页只校验纯数字、没有上下限，
`config_get_memory_mb()` 也没有 clamp。

### 变更
- ✅ `src/version/version.c`：`memory_override` 改用 `strtol` 校验
  512–32768，非法或越界回退全局 `config_get_memory_mb()`。
- ✅ `src/config/config.c`：全局配置页限制 512–32768，非法时保持原值并提示；
  `config_get_memory_mb()` 对纯数字结果 clamp 到 512–32768。
- ✅ 同步 `AGENTS.md` 已知缺口与 `docs/features/version-config.md`。

### 验证
- `make clean && make` 0 warning。

## 2026-12-28 — refactor: 整理 config_page 的 case 结构并移除 mod() 调试残留

### 背景
`config.c` 把 `h`/`l`/Enter 的 `case` 嵌在 `r` 分支的 `if` 体内，可读性差；
`version.c` 的 `mod()` 在索引非法时会 `system()` 写 `/tmp/mod_idx`，属于
调试残留。

### 变更
- ✅ `src/config/config.c`：三个 `case` 移到 `if` 外，与外层 `switch(ch)`
  同级，行为不变。
- ✅ `src/version/version.c`：删除调试块，索引非法时直接 `return`。

### 验证
- `make clean && make` 0 warning。

## 2026-12-28 — fix: 修复 game_dir 末尾斜杠未去除与配置值写入溢出

### 背景
`change_config` 的自由文本分支（`game_dir` / `jvm_args`）把字面量 `"input"`
传给 `remove_trailing_slash`，实际输入的末尾 `/` 不会被去掉；同时
`input[1024]` 用 `strcpy` 写入只有 128 字节的 `ConfigItem.value`，输入较长
路径会越界。

### 变更
- ✅ `src/config/config.c`：改传变量 `input`；写入改为
  `snprintf(state->items[idx].value, sizeof(...), "%s", input)`。

### 验证
- `make clean && make` 0 warning。

## 2026-12-28 — fix: Makefile 自动生成头文件依赖，修复空 --uuid 崩溃

### 背景
`src/account/account.h` 的 `AccountInfo.username` 从 `char[32]` 改为
`char[64]` 后，已安装的旧构建中 `version.o` 未重编，`begin_version` 仍按旧
结构体偏移读取 `uuid` 与 token，启动时传入空 `--uuid`，Java 报
`Invalid UUID string`。原 Makefile 的编译规则只依赖 `.c` 文件，不依赖头文件。

### 变更
- ✅ `Makefile`：`CFLAGS` 增加 `-MMD -MP`，汇总 `DEPS` 并 `-include`；`.o`
  规则追加 `Makefile` 依赖，结构体布局变化后自动重编所有包含该头文件的源文件。

### 验证
- `make clean && make` 0 warning。
- `touch src/account/account.h` 后 `make -n` 显示将重编 `account.c` 与
  `version.c`；实际重编后再次 `make` 无需操作。
- `superpowers/tmp/run_http_tests.sh` 全部模式 PASS；基准 32×200 为 37.9 ms、
  32 次连接（本次无 HTTP 代码改动，仅回归验证）。
- 已安装的 `/usr/bin/tmcl` 仍是旧构建，需要重新构建并安装后才会使用新逻辑。

## 2026-12-28 — feat: 引入 libcurl 替换外部 curl 并优化 HTTP 层

### 背景
HTTP 请求此前由 `src/common/http.c` fork/exec 外部 `curl` 完成，每次请求都
启动新进程、建立新连接；引入 libcurl 可去掉运行时 `curl` 依赖，并在进程内
复用连接、DNS 与 TLS 会话，减少安装大量库与资源时的握手和进程开销。

### 变更
- ✅ `src/common/http.c`：以 libcurl easy handle 重写 HTTP 层，删除 fork/exec
  与状态标记解析；`curl_easy_reset()` 复用线程局部句柄，进程内 `CURLSH` 共享
  DNS 与 TLS session；内存请求自动协商并解压响应，下载使用 64 KiB 缓冲。
- ✅ `src/common/http.h` 与调用方：删除 `progress_bar`/`show_error` 和
  `HTTP_FORK_ERR`/`HTTP_WAIT_ERR`；内存请求失败统一返回 NULL，下载失败或
  取消会删除半成品目标文件；`install_fetch.c` 清理旧 fork/exec 日志与结果码。
- ✅ `Makefile`：链接 `-lcurl`，运行时依赖不再包含 `curl`。
- ✅ 文档同步：`AGENTS.md`、`docs/specs/dependencies.md`、中英文 README、
  `docs/specs/cli-output-style.md`。

### 验证
- `make clean && make` 0 warning。
- 本地临时 harness（`superpowers/tmp/run_http_tests.sh`）的 basic、redirect、
  fail、download、cancel、keepalive、threads、gzip 全部 PASS；10 轮
  threads/cancel 并发与取消循环通过。
- 基准 32 线程 × 200 个 128 KiB 文件：新实现约 35.6ms、32 次连接；旧实现
  同条件约 255.9ms、201 次连接（测试服务器 backlog 调至 128 后重测）。

### 已知行为变化
- 模组主下载与依赖下载的进度条暂时移除，后续用 libcurl 进度回调恢复。
- 内存请求连不上等传输失败返回 NULL（不再返回空串）；下载失败/取消会清理
  半成品文件；无数据流动时的取消最迟约 1 秒响应。

## 2026-12-20 — fix: incompatible 声明只对实际存在的模组报冲突

### 背景
Modrinth 的 `incompatible` 声明表示"不要和 X 一起用"，不是"X 已经安装"。
LambDynamicLights 声明与 RyoamicLights、Sodium Dynamic Lights 不兼容，但这两个
模组并未安装，TMCL 安装时仍报 2 个 Conflict，把用户吓到取消。

### 变更
- ✅ `src/mod/mod_deps.c`：`collect_conflicts` 只在对方已安装（启用状态）或本次
  将安装（主模组 / 必需闭包 / 已选可选）时记录冲突；禁用的模组不算。
- ✅ `src/mod/mod_deps.c`：冲突收集移到安装集合确定之后（闭包完成、选入可选后
  重判），并按描述文本去重，避免遗漏闭包后加入的目标。
- ✅ `src/mod/mod_deps.c`：已装比对归一化 mod id / slug（小写并去掉 `-` `_`），
  修复 `sodium_dynamic_lights` 与 slug `sodium-dynamic-lights` 对不上。

### 验证
- `make clean && make` 0 warning。
- 真实 mods 目录 + LambDynamicLights 4.13.1：不再显示 Conflict，只列 Fabric API；
  放入 `ryoamiclights` / `sodium_dynamic_lights` jar 后恢复显示 2 条 Conflict，
  改成 `.jar.disabled` 后不显示。
- 合成 ModDepSet：必需条目、已选可选里匹配到目标会报冲突，未选可选不报。

## 2026-12-20 — fix: 账户输入框忽略鼠标滚轮与窗口 resize

### 背景
离线用户名、LittleSkin、自定义 Yggdrasil 和皮肤路径输入时，鼠标滚轮会发送 ESC
开头的终端序列导致取消；窗口 resize 会让 `getnstr` 返回 `ERR`，使密码输入直接
退回账户页。

### 变更
- ✅ `src/account/account.c`：新增 `consume_escape_sequence()`，丢弃 ESC 开头的
  鼠标/终端序列，单独按 Esc 仍视为取消。
- ✅ `src/account/account.c`：新增 `read_text_line()` 替代 `getnstr`，支持 UTF-8
  与退格、密码掩码，并忽略 `KEY_RESIZE`；离线用户名输入也接入 ESC 序列过滤。
- ✅ LittleSkin / 自定义 Yggdrasil / 皮肤路径输入全部使用新输入函数。
- ✅ `src/main.c`：在首次 `initscr()` 及 `endwin()` 后的重启初始化中调用
  `set_escdelay(25)`，把 Esc 与转义序列的默认 1 秒区分等待降到 25ms。

### 验证
- `make clean && make` 0 warning。
- tmux + 真实终端序列：离线用户名、LittleSkin 邮箱/密码、Custom Yggdrasil、
  皮肤路径输入中滚轮和 resize 均不再退出或串入字符；Enter/Esc 行为正常。
- Esc 取消耗时从约 1.05 秒降到约 80ms；方向键、鼠标滚轮仍正常解析。
- fake curl 完整 LittleSkin 登录成功写入账户。

## 2026-12-20 — fix: 清除 Microsoft 登录状态栏残留文字

### 背景
Microsoft 登录状态从较长文本切换到较短文本时（如 `Approved. Authenticating with
Minecraft...` → `Approved. Loading profile...`），旧文本尾部会留在屏幕上，变成
`Approved. Loading profile...nse...craft...`。

### 变更
- ✅ `src/account/account.c`：设备码轮询与后续登录阶段每次更新 `row - 3` 状态行前，
  先 `move(row - 3, 0)` + `clrtoeol()` 清除整行，再打印新状态。

### 验证
- `make clean && make` 0 warning。
- tmux + fake curl：
  `Approved. Loading profile...` 不再带旧文本尾部；
  `Slow down requested; retrying in 6s...` 切换到
  `Checking... [2 attempts, 7s elapsed]` 后也无残留。

## 2026-12-19 — fix: Microsoft 登录错误整屏显示并修正设备码 scope

### 背景
Codeberg issue #1：用户在设备码授权完成后遇到 `invalid_grant`，原来的错误提示只画在
设备码界面最后两行，很容易看不到，也没有说明如何恢复。

### 变更
- ✅ `src/account/account.c`：Microsoft scope 改为官方 Java 版使用的
  `service::user.auth.xboxlive.com::MBI_SSL`，继续使用 `login.live.com` 的
  device code / token 端点；`ms_refresh` 同步带该 scope。
- ✅ `src/account/account.c`：设备码轮询改用 `grant_type=device_code`，读取微软返回的
  `error` 与 `error_description`；支持 `authorization_pending`、`slow_down`（interval
  +5s），并映射 `expired_token` / `authorization_declined` / `bad_verification_code` /
  `invalid_grant` 等常见错误。
- ✅ `src/account/account.c`：新增整屏登录错误页（自动折行、显示错误码与描述、等待按键）；
  `ms_full_login` 所有失败路径都走错误页，取消显示 `Login cancelled.`，超时不再占用最后一行。
- ✅ `docs/specs/account-system.md`：补充端点/scope 配套关系、v2 `AADSTS700016` 限制、
  轮询规则和错误页契约。
- ✅ `README.md` / `README.zh.md`：补充 Microsoft 登录常见错误与恢复建议（不提示开启 2FA）。

### 验证
- `make clean && make` 0 warning。
- fake curl + PTY：完整成功登录（ASAN 构建）写入 `TestUser` 账户；`invalid_grant` 与
  设备码 HTTP 400 均显示整屏错误页与微软描述；取消路径显示 `Login cancelled.`。
- 协议实测：`login.live.com/oauth20_connect.srf` + `MBI_SSL` 返回设备码；v2 consumers
  配 title id 返回 `unauthorized_client`（AADSTS700016），故采用 live.com 流程。

## 2026-11-29 — feat: 模组列表显示 jar 内元数据

### 背景
模组页此前只显示 jar 文件名，看不到模组名和版本；jar 内元数据已经用于依赖比对
（`jar_mod_id()`），但没有显示到列表上。

### 变更
- ✅ 新增 `src/mod/mod_jar.c/h`：读 fabric/quilt/forge TOML/mcmod 元数据，并以
  MANIFEST.MF 里的版本作回退；解析失败时返回空元数据，不阻塞列表。
- ✅ `src/mod/mod.h`：新增 `ModEntry`（`file`/`id`/`name`/`version`/`size`/`disabled`），
  `ModState.entries` 取代原来的 `files`/`disabled` 数组。
- ✅ `src/mod/mod.c`：`mod_init` 填充元数据与文件大小；列表改为两行一项——第一行
  序号 + 绿色模组名 + 版本（启用加粗，禁用带 `*` 并整项淡色），第二行文件名 +
  三个空格 + 大小；启用/禁用、删除适配新结构；删除只有成功才移出列表，失败保留
  该项；删除后夹紧选中项与滚动位置；重扫前先 `mod_cleanup`。
- ✅ `src/mod/mod_deps.c`：`jar_mod_id()` 改为 `mod_jar_read()` 的薄封装，行为不变，
  依赖安装仍按 jar 内 id 识别「已装」。
- ✅ 修 `new_mod_page` 返回后直接 `mod_init` 导致的旧 `entries` 泄漏：先
  `mod_cleanup` 再重扫。
- ✅ `AGENTS.md` 目录树与「模组」机制、设计文档状态同步。

已知非目标：`[i]nfo` 详情页、依赖/冲突展示、排序、元数据缓存留待下一轮。

### 验证
- `make clean && make` 0 warning
- `/tmp/tmcl_test_mod_jar`、`/tmp/tmcl_test_jar_mod_id` 均 exit=0；前者覆盖 5 个
  真实 jar 与合成 TOML/placeholder/坏 jar
- 页面手测（tmux，临时版本 `tmcl-mod-test`）：两行布局、启用/禁用（`*`、淡色、
  文件名加/去 `.disabled`）、删除确认/取消、删除失败保留列表项、10 行终端滚动、
  空列表、坏 jar 名称回退、`n` → `q` 返回后重扫

## 2026-11-29 — fix: 删除模组前二次确认

### 背景
模组管理页按 `d` 会立即 `remove()` 文件，误触就直接丢模组，没有任何确认。

### 变更
- ✅ `src/mod/mod.c`：新增 `confirm_delete_mod()`——清屏显示 `Delete mod:`、待删文件名
  （禁用模组标 `(disabled)`）与 `Are you sure? [y/N]`；只有 `y`/`Y` 才执行删除，
  其它键（含 Enter、Esc、`q`）一律视为取消。
- ✅ 取消时清屏返回列表，文件不动；删除后沿用原有数组前移与选中项收尾逻辑，
  最后一条被删时列表显示 `(no mods installed)`。
- ✅ 文件名按终端宽度用 `%.*s` 截断，避免长文件名把弹窗布局顶乱。
- ✅ `AGENTS.md` 页面按键表与「模组」机制说明同步为「弹窗二次确认」。

### 验证
- `make clean && make` 0 warning
- pty 实跑（临时 HOME，`versions/TestMod/mods/` 下放 `foo.jar` 与 `bar.jar.disabled`）：
  - `d` → 弹窗显示 `bar.jar (disabled)`；`n` 取消，两个文件都还在；
  - `d` → `y` 删掉禁用模组，列表刷新为 `* foo.jar`；
  - 再 `d` → 弹窗显示 `foo.jar`，`y` 后列表显示 `(no mods installed)`。

## 2026-11-29 — fix: 离线账户支持中文用户名并给出失败提示

### 背景
Account 页新建离线用户时，输入中文用户名既建不成账户也没有任何提示。原因是旧实现
按字节白名单过滤（只留 `[A-Za-z0-9_-]`），UTF-8 中文被全部丢掉，清洗结果为空串后
函数直接静默返回。

### 变更
- ✅ `src/account/account.h`：`AccountInfo.username[32]` → `username[64]`，最多 16 个
  UTF-8 字符（一个汉字 3 字节）。
- ✅ `src/account/account.c` 新增 `read_username()`：`getnstr` 按字节截断（会切在半个
  汉字上，退格也只能删一个字节），改为 `getch()` 逐字节收 + UTF-8 状态机；退格删整个
  字符，超出 16 字符的按键忽略，绘制时只显示到最后一个完整字符。
- ✅ 新增 `check_offline_name()`：ASCII 只允许 `[A-Za-z0-9_-]`，非 ASCII 必须是合法
  UTF-8（拒绝超长编码、代理区、越界序列、C1 控制符），同时限制 16 字符与目标缓冲容量；
  校验保证名字里没有 `'` 与 `\`，`offline_uuid()` 的 `popen` 拼命令仍然安全。
- ✅ 非 UTF-8 locale 下直接拒绝中文名并提示 `LANG=zh_CN.UTF-8`：JVM 按 locale 解码
  argv，否则游戏内名字会是乱码、服务器算出的离线 UUID 也会对不上。
- ✅ 失败按原因提示（太长 / 非法字符 / 非法 UTF-8 / locale 非 UTF-8），`Press any key
  to return` 后回列表；空输入或 Esc 取消才静默返回。
- ✅ `docs/specs/account-system.md` 补「离线用户名规则」并更新结构体尺寸。

### 验证
- `make clean && make` 0 warning
- pty 实跑（临时 HOME、预置一个 Microsoft 账户过 `has_microsoft` 门槛）：
  - 「中文名」建号成功，`accounts.json` 写入 `username: 中文名`，UUID
    `c956aba7-f975-3d37-a1ff-6c29d1a611c1` 与 `printf 'OfflinePlayer:中文名' | md5sum`
    按 v3/variant 改写一致；
  - 「ab cd」显示 Invalid username 提示，不写账户；
  - 「中文」+退格 → 「中」（UUID `90070db0-9529-345b-9547-07b561d7b306`）；
    「中」+退格 → 空，取消不写账户；
  - 16 个汉字接受，第 17 个被忽略；账户列表 `offline    中文名` 显示正常。

## 2026-11-28 — fix: BMCLAPI 下载不再回退官方源

### 背景
`download_source=BMCLAPI` 原先语义是「镜像优先、失败回退官方」：`http_get_memory()`
与 `http_download_file()` 命中镜像映射后，失败还会再请求一次官方地址。安装页与
「版本配置 → check & complete」因此可能在用户不知情时改走官方源，与「按配置选源」
不符。

### 变更
- ✅ `src/common/http.c`：命中 `mirror_rewrite()` 后只请求镜像，失败按失败返回，
  不再回退官方；无法映射的 URL 与 `http_post_memory()` 行为不变。
- ✅ `src/version/install.c`：manifest 拉取失败提示去掉写死的 "from Mojang"，
  改为提示检查下载源与网络。
- ✅ 同步表述：`src/common/mirror.h`、`src/config/config.c`、`AGENTS.md`、
  `docs/specs/dependencies.md`、`devlog/TODO.md`（历史条目保留日期并注明新语义）。

### 验证
- `make clean && make` 0 warning
- 临时 harness（伪 curl：镜像返回 22，官方返回 0）：
  - BMCLAPI 模式下载返回 -1、GET 返回空串，请求记录只有镜像地址，无官方请求；
  - Official 模式直达官方。
- tmux 实跑 BMCLAPI（临时 HOME）：
  - 镜像正常：安装页从 `bmclapi2.bangbang93.com/mc/game/version_manifest_v2.json`
    拉到版本列表；
  - 伪 curl 让镜像返回 22：底部显示 "Failed to fetch the version manifest; check
    the download source and network."，请求记录中没有官方 manifest 请求。

## 2026-11-28 — docs: README 开发进度拆为「已实现 / 未实现」

### 背景
模组依赖下载（`src/mod/mod_deps.c`）已落地，但 README 仍写着「不包含模组依赖
处理」，且开发进度只按版本类型零散罗列，看不出哪些已做完、哪些还没做。

### 变更
- ✅ `README.md` / `README.zh.md` 的 Development Status / 开发进度改为
  `#### Implemented` / `#### 已实现` 与 `#### Not Implemented` / `#### 未实现`
  两组清单，中英对称：
  - 已实现：安装与启动（原版 / Fabric / Forge 含 legacy / NeoForge）、账户
    （MS 设备码 / 离线 / LittleSkin / 自定义 Yggdrasil）、模组（搜索 / 安装 /
    管理 + 依赖与冲突解析）、配置（全局 / 版本级 Java 路径、内存、JVM 参数）、
    版本维护（check & complete / 重命名 / 删除）
  - 未实现：整合包、光影包与资源包、OptiFine、Quilt、本地化、下载进度条、
    SHA1 文件校验
- ✅ 已实现一栏不收录过于基础的内容（按键导航、配置读写等见「操作说明」与
  「数据目录」）。

### 验证
- 逐条对照 `devlog/TODO.md` 未勾选项与 `src/` 实际实现；依赖解析见
  `src/mod/mod_deps.c`，入口 `src/mod/mod_version_page.c:221`
- 两个 README 的小节层级与条目顺序一一对应，无过时描述残留

## 2026-11-28 — feat: Version 页按 n 时先显示 loading

### 背景
`new_version()` 一进去 `install_page()` 就同步拉版本 manifest（最长 60s），
此期间版本页已被 `clear()` 抹成空白，界面看上去像卡死。

### 变更
- ✅ `src/version/version.c` 的 `version_page()`：`case 'n'` 改在 `clear()`
  之前处理——先在上一帧的倒数第二行（`row - 2`，第 4 列）打印 `loading ...`
  并 `refresh()`，再 `new_version()`。不提前清屏，版本列表与底部操作栏保持
  原样，只有这一行提示；进入安装页后由安装页自己清屏重画，返回时版本页照常
  重绘，loading 消失。
- ✅ 原 `switch` 里的 `case 'n'` 留空（执行已上移），避免重复进入安装页；
  光标停在 `[n]ew` 上按 Enter 的路径未改动。

### 验证
- `make clean && make` 0 warning
- tmux 实跑：Version 页按 `n` 后 0.25s 抓屏，版本列表原样保留、第 29/30 行
  （倒数第二行）出现 `loading ...`、底部栏未动；拉取完成后进入安装页
  （Type/Version/Mod Loader/Name + `[ start installation ]`）；安装页 `q`
  返回后 loading 消失、列表与底部栏正常 ✓

## 2026-11-28 — fix: incompatible 声明降级为软冲突

### 背景
用户反馈：incompatible 声明（如 LambDynamicLights 声明与 Sodium Dynamic
Lights / RyoamicLights 冲突）指向的模组本就不会被下载，属于"可选级"提示，
不应触发 `It is highly recommended to cancel` + 默认 [C]ancel + 二次确认，
否则装一个纯必选依赖正常的模组也要被拦一次。

### 变更
- ✅ `src/mod/mod_deps.c`：硬冲突收紧为「必需依赖解析失败」（`unresolved > 0`）；
  incompatible 声明仍是软冲突——照旧显示红 `ERROR: Conflict:` 行、计数行仍含
  冲突数，但不再打印 highly recommended、不翻转默认项（默认回到 [R]equired）、
  首次选择不二次确认。选中可选依赖后新引入的冲突仍保留二次确认
  （`expand_selected_optionals` 不变）。

### 验证
- 链接 harness 直调 `print_dep_list`/`prompt_choice`：软冲突（2 incompatible）
  输出 `1 dependencies, 2 conflicts` + 红行 + **无** highly recommended +
  `[R]equired`、`r` 直接返回不确认；硬冲突（1 unresolved）仍打印
  highly recommended + `[C]ancel` + `r` 触发二次确认 ✓
- `make clean && make` 0 warning；pty 驱动全矩阵回归 PASS

## 2026-11-28 — fix: 必需依赖解析失败时显示名字而非裸 ID

### 背景
用户实测报告：CurseForge 源给 neoforge-26.1 装 JEI 时输出
`ERROR: cannot resolve required dependency 1689768`——裸数字 ID 无法辨识。
根因是必需依赖解析失败分支只打 `project_id`（CurseForge 是纯数字），
不拉名字；对比可选依赖失败时已能显示名字。

### 变更
- ✅ `src/mod/mod_deps.c`：`collect_required_closure()` 解析失败分支先
  best-effort `fetch_project_name()` 再打 ERROR，取不到回退 `project_id`
  （如 `1689768` → `MezzConfig`）。

### 验证
- 链接 harness 直接调 `collect_required_closure`（CF 1689768、26.1）：
  输出 `ERROR: cannot resolve required dependency MezzConfig` ✓
- `make clean && make` 0 warning

## 2026-11-28 — fix: 修复模组搜索连续 0 结果后 double free 崩溃

### 背景
用户实测报告：搜索页搜 `li` 正常 → 搜 `linth`（0 结果）→ 再搜 `li`
崩溃（`free(): double free detected in tcache 2`，SIGABRT）。

### 变更
- ✅ `src/mod/new_mod.c`：`action_search()` 释放 `search_results` 后补
  `= NULL`。根因：`parse_mr_search()`/`parse_cf_search()` 在 0 命中时
  提前返回且不写 `*out`，指针悬垂；同文件其余三处（版本/加载器/来源筛选）
  本就 free+置空成对，唯此处缺失。

### 验证
- 本地假 API + ASan 确定性复现：修复前 `attempting double-free`
  （栈：`action_search` ← `new_mod_page`）；修复后三轮 li→linth→li
  全部完成、0 ASan 报告
- `make clean && make` 0 warning；pty 驱动全矩阵回归 PASS

## 2026-11-28 — feat: 模组依赖处理审查修订

### 背景
第一版依赖处理合入前经用户实测审查，提出五条意见：返回 TUI 一律要
Press ENTER 暂停、大文件下载 60s 超时、列表外观与手动输入报错困惑、
可选依赖全 beta 时误报 no compatible release、按文件名的已装判断在用户
改名后失效。修订设计见 `superpowers/specs/2026-11-28-mod-deps-review-fixes-design.md`。

### 变更
- ✅ `src/common/log.{h,c}`：`log_note2()` 两空格缩进助手（依赖列表数字落
  第 3 列）；`docs/specs/cli-output-style.md` §3.4 登记
- ✅ `src/mod/mod_api.{h,c}`：`ModDetail` 加 `slug[128]`，两源 detail 一并解析
- ✅ `src/mod/mod_deps.{h,c}`：版本解析三级回退 release → beta → alpha
  （`version_flag`，列表后缀 `(beta)`/`(alpha)`）；已装识别改为读 jar 内部
  mod id（`unzip -p` 依次试 fabric.mod.json / quilt.mod.json /
  neoforge.mods.toml / mods.toml / mcmod.info）按 slug 大小写不敏感比对，
  列表标 `(installed)`；旧版同名不同名都识别，下载成功后删旧替换 + 黄字
  WARNING；下载超时 60 → 1200s（注释预留配置化）；手动输入报错拆分为
  `dependency N is unavailable, try again` 与语法非法 `Invalid input` 两种
- ✅ `src/mod/mod_version_page.c`：取消与下载失败路径 `Press [ENTER] to return.`
  暂停后再回 TUI；无依赖路径下载超时同样 1200s

### 验证
- `make clean && make` 0 warning 0 error
- pty 驱动走查全矩阵 PASS：Open Parties and Claims（26.3+fabric 全 beta）
  回退 `0.33.0 (beta)`；改名旧版 fabric-api jar 被按 id 识别 → 黄字 WARNING
  → 下载新 release 后删除旧文件；手动 `"1 2"` 空格分隔格式；取消与下载失败
  路径 Press ENTER 后留在版本页；NO_COLOR 无 ANSI/哨兵残留

## 2026-11-28 — feat: 模组下载依赖处理

### 背景
安装模组时此前只下载主模组文件，required/optional 依赖与 incompatible
冲突一律忽略（README 曾注明 "does not handle mod dependencies"）。
需求对齐与设计见 `superpowers/specs/2026-11-28-mod-deps-design.md`。

### 变更
- ✅ `src/mod/mod_api.{h,c}`：`ModVersion` 新增 `date[32]` 与
  `deps[MOD_MAX_DEPS=32]/dep_count`；Modrinth `dependencies[]`
  （required/optional/incompatible，embedded 丢弃）与 CurseForge
  `dependencies[]`（relationType 3/2/5 映射三类，1/4/6 丢弃）随版本解析一并解析
- ✅ `src/common/log.{h,c}`：`D()` 淡色标记（`\002` 哨兵 → `\033[2m`，
  NO_COLOR/非 tty 丢弃，与 `B()` 段不重叠）；`docs/specs/cli-output-style.md` 登记
- ✅ `src/mod/mod_deps.{h,c}`（新）：递归解析必需闭包（防环、深度 8、条目 64）、
  版本解析（目标 MC/加载器过滤内 pinned `version_id` 优先 → 未命中回退最新
  release + 黄字）、同项目版本冲突按发布日期取较新 + 黄字、incompatible 冲突
  收集；交互层打印自底向上编号列表（可选淡色、必需正常、数字加粗）、选择提示
  （`[R]equired [a]ll [n]one [C]ancel Manual("1 3"/"1-3")`，大写字母=默认项、
  有冲突默认 C）、二次询问（有冲突仍继续/手动漏选 required，`[y/N]` 默认 N）、
  下载原因清单 + `(i/N)` 进度 + 同名 (cached) 跳过 + 失败继续 + 收尾计数
- ✅ `src/mod/mod_version_page.c`：`aaction_install` 改返回 int 并接依赖流程；
  无依赖保持旧路径；取消/下载失败留在版本列表页（不释放列表）
- ✅ `src/mod/new_mod.c`：CurseForge 搜索 `searchFilter` 走
  `http_url_encode`（修复带空格查询 curl exit 3 拒发、多词搜索永远失败的既有 bug）

### 验证
- `make clean && make` 0 warning 0 error
- pty 驱动走查全矩阵 PASS：MR Iris 钉住 sodium 命中 + `(cached)`；Sodium Extra
  手动 `"1 3"`/漏选 required 二次询问/非法输入重问/`[n]one`/`[a]ll`；LDL 双
  incompatible 冲突红字 + 默认 `[C]ancel` + 二次询问；CF LBT → Fabric API 最新
  Release 回退；断链注入下载失败 ERROR + 计数 + 回版本页；NO_COLOR 无
  ANSI/哨兵残留；`Installing` 行与下一行之间无空行

## 2026-11-28 — fix: 模组版本类型字母按 R/B/A 分别着绿/黄/红

### 问题
模组版本选择页里 release/beta/alpha 的字母标记 `R`/`B`/`A` 全是绿色。

### 根因
`src/mod/mod_version_page.c:156` 把字母颜色硬编码成
`modloader_color("fabric", selected)`，而 fabric 恒为绿色（3/8 号对），
`release_type` 只用于选字母（`type_char = "RBA"`）没参与配色。

### 变更
- ✅ `src/version/version.c` / `version.h`：新增 `release_type_color(release_type,
  selected)`，release=绿(3/8)、beta=黄(2/7)、alpha=红(1/6)，与 `modloader_color`
  的选中态偏移规则一致
- ✅ `src/mod/mod_version_page.c`：字母改用 `release_type_color`，不再借用 fabric 配色
- ✅ `AGENTS.md` 外观规范补一行版本类型字母配色

### 验证
- `make clean && make` 0 warning 0 error
- 一次性单测（链接真实 `version.o`）：7 个用例覆盖 0/1/2 与未知值、选中/未选中，
  全部通过
- pty 渲染真实 `rander_mod_version`：捕获到 `R`→`\e[32m`（绿）、`B`（选中行）→
  `\e[43m`（黄）、`A`→`\e[31m`（红）

## 2026-11-28 — docs 拆分 specs/features，AGENTS 瘦身

### 变更
- ✅ docs 按用途拆分：`docs/specs/`（规范与总体设计：cli-output-style、account-system、
  新增 dependencies）与 `docs/features/`（功能参考：version-config）；三篇文档 `git mv`
  保留历史
- ✅ 新增 `docs/specs/dependencies.md`：构建/运行时依赖、外部命令、HTTP 与 JSON 层约定、
  BMCLAPI 镜像语义（从 AGENTS 依赖节下沉）
- ✅ 删除 `docs/bmclapi-mirror.md`：URL 映射表、不映射例外与扩展方式移入
  `src/common/mirror.c` 顶部注释
- ✅ `AGENTS.md`：docs 索引拆两张表；依赖、账户登录链、版本级配置细节下沉到 docs，
  保留「不要引入 libcurl」「三键非空才写入」等硬约束；266 → 251 行
- ✅ 引用更新：`src/common/log.h:5`、`src/version/forge_modern.c:26`、
  `devlog/TODO.md:139`、AGENTS `:28` / `:113`

### 验证
- 链接检查（AGENTS + docs 内所有 `(docs/...md)`）无 MISSING
- `grep docs/bmclapi-mirror.md` 仅剩 CHANGELOG 历史与本计划记录
- `make clean && make` 0 warning 0 error（源码仅改注释）
- 未动 `packaging/aur/tmcl-git/src/tmcl-git/` 快照

## 2026-11-28 — CLI 输出 v2：三色 `>>>` 开头，`==>` 承担步骤与收尾

### 变更
- ✅ `src/common/log.c` / `log.h`：大任务开头由 `==>` 改为红黄绿三色 `>>>`
  （`put_arrow()` 逐字符上色，前置空行保留）；`log_step` 由 `" =>"` 改为 `"==>"`；
  `log_phase` 由 `"  ->"` 改为 `" ->"`。三种箭头统一 4 列、消息第 5 列
- ✅ 删除从未有调用点的 `log_sub()`；`log_task_open()` 去掉已无意义的 `LogStatus`
  形参，7 处调用点同步（文案不变）
- ✅ `docs/cli-output-style.md`：状态改「已实施」，补实施记录，删除 v1 → v2 差异表
- ✅ `AGENTS.md`：log 模块注释、`docs/` 索引、CLI 输出约定同步为
  `>>>` / `==>` / ` -> `

### 验证
- `make clean && make` 0 warning 0 error
- 临时 harness 逐字节比对 `>>>`（含前置空行）/ `==>` / ` -> ` / 4 空格附加信息 /
  `(n/total)` 逐项行，消息均从第 5 列开始
- pty：`>>>` 红黄绿、`==>` 与 ` -> ` 蓝、失败行尾 `FAIL` 红；`NO_COLOR=1` 与非 tty
  下文字、列宽不变且无 ANSI
- 真终端跑一遍安装、启动、模组下载，用户实测确认颜色与层级符合规范 §4 样张

## 2026-11-25 — 打包支持：Makefile DESTDIR/PREFIX 与 AUR 包

### 变更
- ✅ `Makefile`：`install` / `uninstall` 支持 `DESTDIR` 与 `PREFIX`（手动安装仍装到
  `/usr/local/bin`）；编译与链接尊重环境里的 `CFLAGS` / `LDFLAGS`，默认开启
  FULL RELRO（`-Wl,-z,relro,-z,now`）
- ✅ 新增 `packaging/aur/tmcl-git/`（`PKGBUILD` + `.SRCINFO`），从上游 git 构建
- ✅ README 补充 Arch Linux 的 `makepkg` 安装方式（AUR 暂停注册，`tmcl-git` 暂未上架）
- ⚠️ 默认 `-O2` 带出 19 条 `-Wstringop-truncation`（固定长度字段的 strncpy 截断），
  暂用 `-Wno-stringop-truncation` 压掉，清理计划记入 TODO

### 验证
- `make clean && make` 0 warning 0 error；`readelf -d` 含 `BIND_NOW`
- `make DESTDIR=/tmp/pkg PREFIX=/usr install` 产物落在 `/tmp/pkg/usr/bin/tmcl`
- `makepkg -f` 构建成功，`namcap` 无 ELF 加固告警


## 2026-11-25 — 下载源按配置选择，配置项改名为 download_source

分支 `feat/bmclapi-mirror`。

### 问题
- `download_cource` 名字拼写有误，语义也是「官方优先、失败回退镜像」：选了
  BMCLAPI 仍然先连官方，官方不可达时每个文件都要先等一次连接超时（实测安装
  NeoForge 时有几十个库，日志里满屏 `curl: (28)`）
- 并行下载时 curl 的 stderr 直接写终端，和多线程日志交错
- Forge/NeoForge 安装把 `install_profile.json` 与 `versionInfo` 的 libraries
  都登记进任务队列，两者 27 个库几乎完全重叠，同一批文件下载两遍

### 变更
- ✅ 配置项改名 `download_cource` → `download_source`；启动读到旧键会自动迁移
  并重写配置文件（`config_init`）
- ✅ `src/common/http.c`：`download_source=BMCLAPI` 时先请求镜像地址，镜像没有
  对应端点或请求失败再回退官方；内存请求的空响应也视作失败回退
- ✅ `src/common/mirror.c`：资源索引（纯数字文件名）不映射，避免必定 404 的请求
- ✅ `src/version/install_fetch.c`：`dl_one` 不再传 `--show-error`，curl 的
  stderr 不再混进日志，失败统一由 `log_item` 打 `FAIL`
- ✅ `src/version/forge_modern.c`：下载任务按 `dest` 去重（`dedupe_tasks`）
- ✅ `docs/bmclapi-mirror.md` 升到 v2，改为「镜像优先」语义

### 验证
- `test_mirror.c` 13 组断言、`test_http_mirror.c` 5 组场景（关闭镜像 / 镜像
  优先 / 镜像失败回退官方 / 不可映射 URL / 内存空响应回退）、
  `test_config_migrate.c` 旧键迁移，全部通过
- `make clean && make` 0 warning 0 error


## 2026-11-25 — 拉取 loader 版本时停留在 modloader 选择页

分支 `feat/bmclapi-mirror`。

### 问题
- 在安装页选中 neoforge 并回车后，界面立刻跳回安装主页面，拉取版本的提示
  只是画在安装页底部，用户看不到「正在选版本」的上下文

### 变更
- ✅ `src/version/install_ui.c`：把 modloader 选择页的绘制抽成
  `show_modloader_page(sel, status)`，`pick_modloader` 与安装页的拉取流程共用
- ✅ `src/version/install.c`：拉取 Fabric / Forge / NeoForge 版本时停在
  modloader 选择页，只把底部提示换成 `Fetching ... versions ...`，取完再回
  安装页重绘（失败时带红色提示）
- ✅ `pick_modloader` / `pick_type` 的 `j/k: move  Enter: confirm  q: cancel`
  从固定第 10 行移到屏幕最后一行

### 验证
- pty 实测（`pty.fork` + 100×30 终端）：选中 neoforge 回车后画面仍为
  `Select mod loader:` 列表，底部显示
  `Fetching NeoForge versions from maven.neoforged.net/releases ...`
- `make clean && make` 0 warning 0 error

## 2026-11-25 — BMCLAPI 镜像：官方优先、失败重试

分支 `feat/bmclapi-mirror`。

### 问题
- `maven.neoforged.net` 等官方源在部分网络不可达，Forge/NeoForge 元数据与
  installer 下不动；`download_cource` 配置项此前只有 UI、没有实现

### 变更
- ✅ 新增 `src/common/mirror.c,h`：`mirror_set_enabled` / `mirror_enabled` 开关，
  `mirror_rewrite` 做纯字符串 URL 映射（maven 四个宿主、manifest、版本 JSON、
  assets 对象、Fabric 元数据）
- ✅ `src/common/http.c`：`http_download_file` 与 `http_get_memory` 在官方 URL
  失败且开关打开时改写为镜像 URL 重试一次；`http_post_memory` 不映射
- ✅ `src/config/config.c`：`download_cource` 变化、`reset_config`、启动读取配置时
  同步开关
- ✅ `src/version/install.c`：安装页把 modloader 元数据请求移到页面重绘之后
  （新增 `fetch_mode`），「Fetching ... versions ...」提示不再被选择器的
  `clear()` 清掉
- ✅ 文档：新增 `docs/bmclapi-mirror.md`（映射表、已知限制、验证方法），
  `AGENTS.md` 目录/配置/已知缺口同步

### 验证
- `test_mirror.c` 12 组映射断言、`test_http_mirror.c` 假 curl 验证重试顺序，
  均 `all checks passed`
- `test_http_timeout.c` / `test_log.c` / `test_assets.c` / `test_blank.c` /
  `test_check_complete.c` 复跑全绿
- `make clean && make` 0 warning 0 error
- 真机：官方 `maven.neoforged.net` 失败后经镜像取回 metadata（69696 字节，
  113 个 26.3.x 版本）与 installer（3693618 字节，含 `install_profile.json`）

## 2026-11-25 — 修复 NeoForge 选择版本时卡死

分支 `fix/forge-meta-hang`。

### 问题
- 安装页选 modloader 为 neoforge 后界面卡住数分钟，无任何提示
- 根因：`maven.neoforged.net` 在本机网络被 DNS 污染（解析到
  `31.13.83.34` / `2a03:2880:f127:83:face:b00c:0:25de`），连不上
- `install_page` 拉 maven-metadata.xml 时用 `HttpOpts opts = {0}`，不传
  `--connect-timeout`，curl 在连接阶段按默认值等好几分钟；期间界面不刷新、
  失败后还静默回退 vanilla，用户只看到「卡住」

### 变更
- ✅ `src/common/http.c`：`HttpOpts.connect_timeout_sec` 为 0 时兜底
  `--connect-timeout 15`（`HTTP_DEFAULT_CONNECT_TIMEOUT`），三个请求构建器
  统一走 `connect_timeout()`；`http.h` 注释同步
- ✅ `src/version/install.c`：拉 Forge/NeoForge 元数据前先在底部打
  `Fetching Forge versions from <maven> ...` 并 `refresh()`；本次请求单独设
  连接超时 10s / 总超时 30s
- ✅ 取版本失败时不再静默：modloader 回退 vanilla 的同时，安装页底部用红色
  (`COLOR_PAIR(1)`) 提示 `Failed to fetch NeoForge versions from <maven>; mod
  loader reset to vanilla.`；manifest 拉取失败同样提示
- ✅ `src/version/install_ui.c` 的 manifest 请求、`src/version/forge_meta.c`
  的 Fabric loader 元数据请求也补上超时（10s 连接 / 30~60s 总时长）

### 验证
- 新增测试 `superpowers/fixes/2026-11-25-neoforge-hang/test_http_timeout.c`
  （不入库）：假 curl 记录 argv，断言默认带 `--connect-timeout 15`、默认不传
  `--max-time`、显式值按值传递；RED → GREEN `all checks passed`
- `make clean && make` 0 warning 0 error
- 已有测试复跑：`test_log.c` / `test_assets.c` / `test_blank.c` 全绿
- 本机实测：修复前对 `maven.neoforged.net` 的 curl 无超时会阻塞 >60s，修复后
  10s 内返回失败并显示提示（主机本身不可达，属外部网络限制）

## 2026-11-25 — CLI 输出规范化（log 模块）

分支 `refactor/cli-output`（尚未合并）。

### 问题
- 输出散在 7 个文件、131 处 `printf`，三套文案混用：`=== xxx ===` 横幅、
  `ERROR:` 与缩进版 `  ERROR:`、2 空格缩进步骤行
- 已有半套硬编码 ANSI（`install_fetch.c` 的 `\033[32mOK`、`version.c` 的
  `OK`/`FAIL`），重定向到文件会把控制字符写进日志
- 多线程下载里用多次 `printf` 拼一行，96 线程下颜色码会和文字交错

### 变更
- ✅ 新增 `src/common/log.{c,h}`：`log_task` / `log_step` / `log_phase` /
  `log_sub` / `log_note` / `log_item` 与 `B()` 加粗标记；栈上组整行 + 互斥锁
  下一次 `fwrite`；`NO_COLOR`、`TERM=dumb`、非终端自动降级为纯文本
- ✅ 按 `docs/cli-output-style.md` 改造 7 个文件：`install_fetch.c`、
  `forge_modern.c`、`forge_common.c`、`forge_legacy.c`、`install_vanilla.c`、
  `version.c`、`mod_version_page.c`；`printf` 从 131 处降到 5 处（全是
  `Press Enter` 之类的交互提示）
- ✅ 补齐层级闭合：`begin_version` 的 fork/waitpid 失败、`do_install` 的
  「未选 Fabric loader」等出口都会打收尾 `==>`
- ✅ assets 下载补回缺失的 `=> Downloading assets` 步骤行，避免
  `  -> 5149 need to download, 0 already cached` 悬空；无待下载项时改打
  `=> Assets already cached: N files`
- ✅ 重试行改为黄 `  -> warning: retrying N failed file(s)`（原来是蓝
  `Retrying`，重试属于警告而非普通阶段）
- ✅ `Check & Complete` 的库/资源包检查补上 `=> Checking libraries` /
  `=> Checking assets` 步骤行与各自的汇总 `  ->` 行，逐项结果不再直接挂在
  任务头下
- ✅ 每个大任务前留一个空行：新增 `log_task_open`（空行 + `==>` 任务头），
  安装、启动、Check & Complete、模组下载统一改用它，收尾仍用 `log_task`
- ✅ 模组下载前打印 `==> Downloading <文件名>`，结果行仍是
  `Download complete: <文件名>` / `ERROR: download failed: <文件名>`
- ✅ `AGENTS.md` 补 log 模块的位置与使用约定，`devlog/TODO.md` 勾选清单

### 验证
- ✅ `make clean && make` 0 warning
- ✅ `grep -rn 'printf(' src/` 仅剩 5 处交互提示；`grep -rn '\033' src/`
  只命中 `log.c`
- ✅ `.superpowers/sdd/2026-11-25-cli-output/test_log.c` 6 组断言全过
  （pipe/pty 逐字节比对、`NO_COLOR`、`TERM=dumb`、5000 字符截断、4 线程×200 行）
- ✅ `.superpowers/sdd/2026-11-25-cli-output/test_assets.c` 2 组断言全过
  （全部已缓存 / 缺 1 个，桩掉 `http_download_file` 不联网）
- ✅ `.superpowers/sdd/2026-11-25-cli-output/test_check_complete.c` 4 组断言全过
  （步骤行存在且顺序正确，全离线）
- ✅ `.superpowers/sdd/2026-11-25-cli-output/test_blank.c` 全过
  （`log_task_open` 输出前置空行，`log_task` 不输出）
- ⏳ 真终端走一遍启动 / 安装 / 模组下载，确认颜色与层级（待用户复验）


## 2026-11-24 — Yggdrasil 角色绑定（LittleSkin 未绑定令牌）

分支 `fix/littleskin-profile-binding`。

### 问题
- LittleSkin 现在签发 Yggdrasil Connect 令牌（JWT，`iss` 为 `Yggdrasil Connect`），
  authenticate 返回的令牌 `selectedProfile` 为 `null`，即**没有绑定角色**
- 未绑定的令牌 `/authserver/validate` 返回 403，和「令牌失效」无法区分
- `/authserver/refresh` 不带 `selectedProfile` 返回 400
  「访问令牌未绑定角色，请在刷新时指定角色」；带上角色又必须是 `{"id","name"}`
  对象（经典 Yggdrasil 接受字符串 id，两种实现不一致）
- 于是重新登录 LittleSkin 账户后启动仍然打印
  `Account: could not refresh token for ninnu; re-login in the Account page ...`
- 即使不打印警告，未绑定的令牌也过不了 sessionserver join，联机同样失败

### 修复
- ✅ `ygg_login()` 选好角色后补一次 refresh 绑定角色；只在服务端绑定态与所选角色
  不一致时绑定
- ✅ `ygg_refresh_token()` 改用 `ygg_refresh_req()` 依次尝试三种形式：
  不带 `selectedProfile` → 对象 → 字符串 id；401/403（令牌被拒）与网络失败不再换形式
- ✅ 改绑失败但服务端已绑了别的角色时，采用服务端那个角色，避免 `accounts.json`
  里的 uuid 与令牌不一致
- ✅ 新增 `ygg_take_token()` 统一取令牌（含超长检查，不再静默截断）

### 验证
- ✅ 假 Yggdrasil 服务端新增 `@unbound` 模式（复刻 LittleSkin：authenticate 返回
  `selectedProfile: null`、未绑定令牌 validate 403、refresh 必须用对象指定角色），
  `/tmp/ygg_test.c` 24 项断言全过（新增 7 项覆盖绑定与回退）
- ✅ 真实 LittleSkin 账号实测：未绑定令牌 `refresh` 带 `{"id","name"}` 返回 200，
  新令牌 `validate` 返回 204；随后 `accounts.json` 里的 ninnu 账户刷新返回 1
- ✅ `make clean && make` 0 warning
- ✅ 用户重登后启动无警告（21:42）：`accounts.json` 里令牌已是绑定态
  （JWT `selectedProfile` 有值、`validate` 204），启动 Juice-26.3 成功
  （日志 `Setting user: ninnu`）


## 2026-11-24 — Yggdrasil clientToken 持久化（LittleSkin 刷新）

分支 `fix/ygg-client-token`。

### 问题
- `ygg_refresh_token()` 从未保存过 clientToken：authenticate 不传，服务端自己生成一个，
  客户端之后就不知道了；refresh 时把 **profile UUID** 当 clientToken 发出去，服务端按
  Yggdrasil 规范一律 403 `ForbiddenOperationException` —— token 一过期就只能重新登录
- 刷新结果只改内存、不写 `accounts.json`，下次启动又得拿旧 token 再刷一次
- 刷新失败完全静默，启动照常进行，玩家只在联机时看到认证失败
- `ygg_auth()` 用手写 `%s` 拼 JSON，密码里带 `"` / `\` 会拼出坏请求

### 修复
- ✅ `AccountInfo.client_token[64]`：登录时 `gen_client_token()` 生成 UUID v4 形式的
  clientToken（`/dev/urandom`，失败退化为 `tmcl-<time>-<pid>`），放进 authenticate 请求体；
  服务端回传值优先，落盘到 `accounts.json` 的 `client_token`
- ✅ `ygg_refresh_token()` 改为三态（1 = 有效/已刷新、0 = 明确失效、-1 = 网络失败），
  只用落盘的 clientToken；`validate` 按状态码 200/204 判有效，不再依赖「响应体非空」
- ✅ `account_refresh_token()` 改为返回 int；Yggdrasil 与 Microsoft 刷新成功后都写回
  `accounts.json`（Yggdrasil 原来只改内存）；网络失败不判失效
- ✅ `begin_version()` 在刷新被拒时打印
  `Account: could not refresh token for <名字>; re-login in the Account page if multiplayer auth fails.`
- ✅ `ygg_auth()` 改用 cJSON 构造请求体
- ✅ `ygg_login()` 对超长 access token 报 `Access token too long (N bytes).`，不静默截断

### 验证
- ✅ 假 Yggdrasil 服务端（`/tmp/ygg_fake_server.py`，严格校验 clientToken）+ `/tmp/ygg_test.c`
  16 项断言全过：带引号/反斜杠密码登录、clientToken 捕获、**用 profile UUID 当 clientToken
  被服务端 403**（复现旧 bug）、用落盘 clientToken 刷新成功并轮换 token、无 clientToken 的
  老账户明确返回 0、网络不可达返回 -1、刷新结果写回 `accounts.json`（重新读盘校验）、错密码拒绝
- ✅ 真实 `accounts.json` 副本走查：3 个 LittleSkin 老账户（511 字节截断 token、无 client_token）
  返回 0（会触发启动警告），离线账户与 Microsoft 账户返回 1
- ✅ `make clean && make` 0 warning
- ✅ 用户重登一次后 `accounts.json` 写入完整 token（1155 字节）与新的 `client_token`，
  刷新返回 1（同一轮验证，见上一条）


## 2026-11-24 — Microsoft 登录诊断 + access_token 截断修复

分支 `fix/ms-auth-diagnostics`。

### 排查结论
- 用户报告的「No Minecraft profile」不是 tmcl 的登录 bug：该微软账号**拥有 Java 版授权**
  （`entitlements/license` 四项 `PURCHASE`、`mcstore` 有 `game_minecraft`），但**从未创建
  Java 档案**，`GET /minecraft/profile` 稳定 404；官方启动器同一时刻拿到同样的 404 并在
  `launcher_log.txt` 记下 `Account has no java profile setup`（`UnifiedMSAAccounts.cpp:1097`）。
- 用户在官方启动器点 Play 建档后，同一 token 立刻 200（`id 2b761d06bbb448afa092009089278f8d`
  / `name ninnu`），tmcl 随后登录成功。
- 留在 tmcl 侧的缺陷是诊断能力：认证请求不看 HTTP 状态码、无超时、无重试，且
  `ms_xsts_auth` 的 `XErr` 诊断分支实际不可达。

### 修复
- ✅ `src/common/http.h`：`HttpOpts` 新增 `int *status_out`，内存请求把 HTTP 状态码带回
  （0 = 网络层失败），下载路径不受影响
- ✅ `src/common/http.c`：请求带 `-w "\n@@TMCL_HTTP_STATUS:%{http_code}@@"`，`run_curl_memory`
  读完 body 后剥离标记并解析状态码
- ✅ `src/account/account.c`：`account_http_fetch` 增加 `status_out`、`--max-time 30` /
  `--connect-timeout 10`、网络错误/429/5xx 重试 3 次（间隔 1s、2s），401/403/404 直接返回
- ✅ MS 各步按状态码分支：401 报「token 失效」、404 在 profile 一步报「还没建档案」、
  其余报 `HTTP <码>`；`entitlements/mcstore` 查询失败不再误报「不拥有 Java 版」
- ✅ `ms_xsts_auth` 先解析 401 响应体里的 `XErr` 再判 Token，封禁 / 无 Xbox 账号 / 儿童账号
  三条诊断从死代码变可达
- ✅ profile 404 文案改为 `This account owns Java Edition but has no Java profile yet.` +
  `Start Java Edition once in the official launcher to create it.`
- ✅ `AccountInfo.access_token` / `refresh_token` 与各 staging buffer 从 512 放大到 2048/1024：
  MC access token 实测 **1078 字节**、MS access token **1865 字节**，原来 511 字节的截断让
  token 永远无效（登录看起来成功、联机被 401）；`ms_full_login` 增加长度检查，存不下就报
  `Minecraft token too long to store` 而不是静默截断

### 验证
- ✅ `make clean && make` 0 warning
- ✅ http 层单测 `/tmp/http_status_test.c`：401（无 token / 坏 token）、200、404、403、204、DNS 失败 8 项全过；body 不残留状态码标记
- ✅ 真实链路：`ms_refresh` 换出 1078 字节 token，用它请求 `/minecraft/profile` 得 200；坏 token 得 401
- ✅ `./tmcl`（tmux 100x24）走 Account → `n` → Microsoft → 设备码页面正常显示 code，`q` 可取消并回到账户页
- ✅ 实测自愈：用户 11-24 21:03 用 tmcl 启动 `Juice-26.2`，`accounts.json` 里 microsoft 账户的
  token 从 511 字节被 `account_refresh_token()` 覆盖成 **1078** 字节，游戏日志 `Setting user: ninnu`；
  把落盘的这个 token 再拿去请求 `/minecraft/profile` 得 200，确认可联机
- ⬜ LittleSkin 旧 token 同为 511 截断，`/authserver/refresh` 未必接受被截断的 accessToken，必要时重新登录

## 2026-10-31 — 安装模块拆分 + 公共 HTTP/JSON 层

### 重构
- ✅ `src/version/install.c` 3375 行拆成 8 个文件：`install.c`（入口）/`install_ui.c`/`install_fetch.c`/`install_vanilla.c`/`forge_meta.c`/`forge_common.c`/`forge_legacy.c`/`forge_modern.c` + `install_internal.h`，最大文件 654 行
- ✅ 合并三份 assets 下载循环、两份 `install_profile` 解包、两份 Forge 安装器下载；assets 线程统一用 `ast_threads`
- ✅ 新增 `src/common/{http,json,file}.{c,h}`：31 处 curl 统一走 `http_get_memory`/`http_post_memory`/`http_download_file`，4 套 JSON 读文件与 7 处写盘统一走 `json_read_file`/`json_write_file`；fork/exec argv 不经过 shell
- ✅ account / config / version / mod 全部迁移；删除手写 `curl_fetch`、`parse_json`、`read_file_content`、三处 `modloader_color` extern、重复的 `new_mod_page` 声明；删除空 `src/job/`
- ✅ `AGENTS.md` 同步目录结构、网络层指引、安装/模组章节

### 修复
- ✅ `config_write` 在 `fopen` 失败后仍 `fputs` 已释放字符串的崩溃；改 `json_write_file` 返回 -1
- ✅ 2025 重发的 legacy 1.12.2 installer `install_profile.json` 只有 `"json":"/version.json"`：新增 version.json fallback 与 `vi_owned` 清理
- ✅ `build_lib_task` 在 `downloads.artifact.url` 为空时回退到 Maven 坐标；legacy Forge universal jar 补 maven 仓库 URL

### 验证
- ✅ `make clean && make` 0 warning
- ✅ vanilla 26.3 / Fabric 0.20.1 / Forge 1.20.1-47.4.28 / legacy Forge 1.12.2-14.23.5.2864 安装完成；SIGINT 取消后主循环恢复
- ✅ check & complete 5213/5213；版本配置 Memory 写入/重启读回；fake java 启动参数含 `-Xmx1024m` 与 mainClass
- ✅ 配置删除/损坏/只读；离线账户 + 自定义 Yggdrasil mock；模组搜索/版本/安装
- ⬜ Microsoft 真实账号登录需手动验证

## 2026-10-31 — 版本配置三个子页顶部显示版本信息

### 改进
- ✅ 版本配置子页的 Java 选择器 / Memory 输入 / JVM Args 输入顶部统一加第 0 行 `Version Config: <版本名>`（col 2），右端提示右对齐（`tap [q] to back` / `tap [Enter] to save`，窗口宽度不足 21 列时不画）
- ✅ 子页标签下沉到第 1 行 col 3（`Java Path` / `Memory` / `JVM Args`），col 21 起显示当前值 / `global: <值>` / `empty`；Memory 提示行第 3 行、输入 `> ` 第 5 行
- ✅ 右侧值统一用 `mvaddnstr(1, 21, ..., col - 21)` 截断，避免长 JVM 参数换行覆盖下面的提示行
- ✅ Memory / JVM Args 第 1 行与 Java 选择器一致改为 `Current: <值>`（未覆盖时 Memory 显示 `Current: global: <全局值>`、JVM Args 显示 `Current: empty`）
- ✅ Memory / JVM Args 空输入直接 Enter = 取消：不修改值、不写 `tmcl.json`
- ✅ Memory / JVM Args 输入 `global`（不区分大小写）= 清除版本级覆盖、回到继承全局（与 Java 选择器的 Global 等价）
- ✅ Memory 输入校验：只接受 `auto` 或 512–32768 的纯十进制整数；非法值（`afdsah`、`100`、`32769`、`1 024`）不保存，第 7 行红色提示后重新输入

### 说明
- 100x24 与 80x12 实测三个子页标题、截断、输入与保存均正常

## 2026-10-31 — 版本级 Java 选择器 + 三态 java 覆盖

### 新增
- ✅ `<version_dir>/tmcl.json` 的 `java_path` 改为三态：空（键不存在）= 继承全局；`"auto"` = 忽略全局、强制按 `javaVersion.majorVersion` 探测；其他值 = 直接作 java 路径（`src/version/version.c` 的 `begin_version`）
- ✅ 版本配置子页 Java 行改为选择器 `pick_version_java_path`：`Global (<全局值>)` / `auto` / `Detected` / `User added`，无底部操作栏（`j`/`k`/方向键 + Enter，`q` 取消）
- ✅ `detect_java_paths()` 从 `src/config/config.c` 导出（去 `static`，`config.h` 加声明），供版本选择器复用
- ✅ 版本配置页 Java / Memory 行未覆盖时显示 `global: <全局值>`，JVM Args 空值显示 `empty`

### 说明
- 实测四种 Java 分支日志均正确：`(version override)`、`(version override: auto, major version: N)`、`(global config)`、`(required major version: N)`
- 选择器在 100x24 与 80x12 下滚动、`...more above/below...`、Enter 写入与重启读回均通过
- 过程中修掉两处自身 bug：选中 Global 时 `sel - 2` 为负导致写入垃圾路径（补 `sel >= 2` 判断）；`max_display` 比实际可绘行多 1 导致末项不可见（`row - 4` → `row - 5`）

## 2026-10-31 — java_path 子页面视觉统一 + 界面文案英文化

### 改进
- ✅ `src/config/config.c` `change_java_path` 对齐主页面视觉：第 0 行 `tap [q] to back`、第 1 行 `Java Path` / `Current: <值>`、列表从第 3 行起，去掉散文表头与两条横线
- ✅ 底部操作栏 `[c]hoose [n]ew [d]elete` 加反色光标；`h`/`l` 与左右方向键移动，Enter 执行光标所在操作（`c`/`n`/`d` 快捷键仍可用）
- ✅ 操作提示移到倒数第二行顶格：错误红色（`COLOR_PAIR(1)`），成功默认色；新增 `msg_err`，每次 `getch()` 后重置，避免上一条的错误色粘到成功提示
- ✅ 界面文案英文化：java 路径选择器 5 条提示 + `src/version/version.c` 的 3 条启动/退出日志

### 说明
- 中文只保留在注释里（项目约定注释用中文）；真正的 i18n 仍列在 `devlog/TODO.md`「待排期」

## 2026-10-17 — 警告清零（-Wall 0 warning 目标达成）

### 清理
- ✅ 84 条警告全部清零，`make clean && make` 0 warning 0 error
- ✅ install.c 36 条：10 处 `||`/`&&` 混合表达式加显式括号（保持语义）；缓冲区扩容（DlTask.dest 512→1024、ext_cmd 1600→4096、ndir 512→1024、unzip cmd 2048→4096、NeoForge 前缀缓冲 64→96/128）；lbl 前缀拼接 300→350 + 拷回精度截断；4 处删除未用 row/col + 3 处 (void)
- ✅ account.c 13 条：7 处字符字面量中的原始 NUL 字节（`'<NUL>'`，历史上误以为等价 `'\0'`）改为 `\0` 转义序列；删除未用变量 sp 及 3 处 row/col；1 处 (void)
- ✅ version.c 14 条：jsonName/jarName 256→512、json_path 350→1600、injector_path 600→1200、mv_cmd 1280→2048、dcmd 2100→4096 等 7 处扩容；1 处删除 + 3 处 (void)
- ✅ mod.c 9 条：mod_init 三处 struct 拷贝改 `%.*s` 精度截断（源字段声明 2048，真实内容 <300）；mod_page 路径缓冲 1024→1040
- ✅ mod_version_page 3 条：install_as/dest 1024→1280、cmd 2048→4096
- ✅ new_mod.c 4 条：3 处 (void) + loader 清空改直接赋值
- ✅ config.c 3 条、main.c 1 条、home.c 1 条：删除未用声明 + (void) 标注

### 备注
- 缓冲区全部按 GCC 可证明的最坏情况计算，`%.*s` 截断处真实内容远小于容量，无实际截断
- 分 8 个 `refactor:` 提交，每文件独立验证

## 2026-08-17 — java_path 三栏选择器

### 新增
- ✅ java_path 配置改为三栏选择器：auto（启动时自动选择）/ 自动检测（扫描 /usr/lib/jvm + PATH，realpath 去重）/ 用户添加，默认值 `auto`
- ✅ 操作栏 [c]hoose / [n]ew / [d]elete：new/delete 仅作用于用户添加的路径，new 校验存在 + 可执行 + realpath 不重复，delete 需 y/N 确认
- ✅ 用户路径持久化到 tmcl.json 隐藏键 `java_paths`（JSON 数组）
- ✅ 启动优先级调整：版本级覆盖 > 全局 java_path（非 auto）> javaMajor 检测 > /usr/bin/java 兜底（此前全局设置被 javaMajor 检测遮蔽，几乎无用）

### 测试
- ✅ tmux 冒烟测试：三栏渲染、光标定位当前值、choose/auto、重复路径拒绝（含 /usr/bin/java 软链接场景）、非法路径提示、delete 权限限制、JSON 持久化与还原

## 2026-08-17 — 修复 new_mod.c format-truncation 警告

### 清理
- ✅ NewModState.mod_id / mc_version、ModVersionState.mc_version 由 32 扩为 64，与上游 ModResult.id[64]、输入缓冲 input[64] 对齐，消除 2 处 format-truncation 警告；gameVer_param 64→96 消除级联警告。过滤词 UI 上限仍为 32 字符（行为不变）

## 2026-08-17 — 修复启动游戏后改变终端大小导致 UI 提前重绘

### 修复
- ✅ begin_version waitpid EINTR 重试：ncurses 安装的 SIGWINCH 处理器（sa_flags=0，无 SA_RESTART）在 endwin 后仍生效，游戏运行期间改变终端大小会中断阻塞中的 waitpid（返回 -1/EINTR），代码未检查返回值误判游戏已退出 → 返回主循环重绘 UI 覆盖日志，游戏仍在后台运行。现按 install.c 下载模式循环重试 EINTR

## 2026-06-20 — 账户系统 + 版本配置

### 已完成
- ✅ 账户系统：离线账户 CRUD + UUID v3 生成 + 持久化
- ✅ LittleSkin / 自定义 Yggdrasil 登录
- ✅ 启动时自动注入 authlib-injector（皮肤支持）
- ✅ 离线皮肤（CustomSkinLoader `-Dcustomskinloader.skinPath`）
- ✅ Yggdrasil token 自动刷新（/authserver/validate + /authserver/refresh）
- ✅ 版本级配置：[c]onfig 子页面（Java / Memory / JVM Args 覆盖）
- ✅ check & complete：扫描并补全缺失的 library + asset 文件
- ✅ rename / delete 移入版本 config 子页面
- ✅ Config 新增 isolate 设置（版本目录隔离 vs 共享 .minecraft）
- ✅ 安装器 PK + zip END header 完整性校验

### 技术债务
- ⬜ Microsoft 登录（等待可用 client ID）
- ⬜ 版本安装不支持 Forge/Fabric/NeoForge
- ⬜ [m]od 按钮无功能
- ⬜ NeoForge 启动支持
