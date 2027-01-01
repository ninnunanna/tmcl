# CLI 输出规范（v2）

> 状态：**已实施**（2026-11-28）。
>
> v1（`==>` / ` =>` / ` ->` 三级结构）已于 2026-11-25 在分支 `refactor/cli-output`
> 落地。v2 把大任务开头改成三色 `>>>`，把 `==>` 让给「步骤 + 大任务收尾」，
> 并取消 `->` 的自由缩进。实现落在 `src/common/log.{c,h}`，实施记录见 §8。

## 1. 三种箭头

所有**成体系**的输出只用下面三种箭头。三者都是 **4 列**（3 列箭头 + 1 个空格），
**消息从第 5 列开始**，行首不许再加空格。

| 符号 | 语义 | 颜色 | 每个大任务出现次数 |
|------|------|------|--------------------|
| `>>> ` | **大任务的开始** | 红·黄·绿（逐字符） | 恰好 1 次 |
| `==> ` | 大任务中的**一个步骤**，或**大任务的结束** | 步骤蓝（错误/警告按 §2.2 用红/黄）；结束绿/红/黄 | 步骤 0..N 次、结束恰好 1 次 |
| ` -> ` | 步骤内部的**一个阶段** | 蓝（警告/错误用黄/红） | 任意 |

层级只由**箭头种类**表达：`>>>` 开一个任务，`==>` 是任务里的步骤，` -> ` 是
步骤里的阶段，收尾的 `==>` 与开头的 `>>>` 首尾呼应、闭合任务。

### 1.1 `>>>`：只表示开始

- 每个大任务**只有一条** `>>>`，且必须在最前面；任务结束不再打 `>>>`。
- **不要滥用 `>>>`**：只有需要空行分隔的独立大任务才开 `>>>`；同一任务里连续的
  小动作直接用 `==>` 步骤行，不要为了显得整齐而反复开任务。
- `>>>` 之前留**一个空行**，把相邻任务在视觉上分开（实现：`log_task_open()`）。
  空行与任务行在同一把锁内输出，不会和其他线程的输出交错。
- 收尾行**不加空行**，紧跟前一条输出。

### 1.2 `==>`：步骤与收尾共用

- **步骤行**：蓝色。即使这一步成功了也保持蓝色——成功由最后那条绿色收尾行
  传达，中间步骤不逐个变绿（否则整屏花花绿绿）。
- **收尾行**：大任务结束必须打、且只打一条 `==>`，按实际结果三选一：

| 结果 | 收尾行 | 颜色 |
|------|--------|------|
| 成功 | `==> <Task> complete: <name>` | 绿 |
| 失败 | `==> <Task> failed: <name>`（保留 `ERROR: ` 前缀亦可） | 红 |
| 取消 | `==> <Task> cancelled: <name>` | 黄 |

- 收尾行的消息里**必须出现** `complete` / `failed` / `cancelled` 之一和任务名；
  步骤行里的错误则一律以 `ERROR:` 开头。两者同用 `==>`，靠文案与颜色区分。
  现状已符合（`forge_modern.c` / `forge_legacy.c` 已按返回值三出口分支）。

### 1.3 ` -> `：固定格式，不缩进

- **唯一写法** ` -> `：箭头前恰好 1 个空格、后恰好 1 个空格，消息第 5 列。
- 禁止 `  -> `、`-> `、` ->`（缺后空格）等任何变体；**不要用空格表达层级**。
- v1 的「`->` 默认再缩进一格」与「不缩进」两套写法**全部取消**，
  `log_sub()` 一并删除。
- 阶段行只挂在某条步骤行下面；步骤之前的全局信息用附加信息行（§3.1），不占用阶段行。

## 2. 行内样式：只染箭头 + 加粗关键信息

### 2.1 颜色只给箭头

**不整行染色**（整片绿/黄/红在日志里很吵，用户明确否决）。一条行里最多两处样式：

1. 行首箭头：颜色（见 2.2）+ 加粗；
2. 消息内**关键信息**：加粗、**不换色**；
3. **可选依赖行**（模组依赖列表）：淡色 `\033[2m`，用 `D()` 哨兵 `\002` 成对包裹，
   颜色关闭时标记丢弃、文字保留；同一行内 `D()` 与 `B()` 片段不得重叠。

关键信息指：任务目标名（`1.20.1-forge`）、数量与版本号（`105`、`47.4.28`）、
完成行里的目标名。

括号里的补充说明（`(1.20.1 / forge)`）**不加粗**。

### 2.2 颜色语义

| 颜色 | 代码 | 何时用 |
|------|------|--------|
| 蓝 | `\033[1;34m` | 进行中的步骤、阶段、普通信息（默认） |
| 绿 | `\033[1;32m` | 完成、成功（只用于收尾行） |
| 黄 | `\033[1;33m` | 警告、跳过、取消 |
| 红 | `\033[1;31m` | 错误、失败 |

`>>>` 单独用三色，见 2.3。

### 2.3 `>>>` 的三色

三个 `>` 从左到右依次是**红、黄、绿**，每个字符加粗、各带一次颜色码：

```c
"\033[1;31m>\033[1;33m>\033[1;32m>\033[0m "
```

- 绿色放在最后，视觉上「点亮」任务开始，与收尾的绿色 `==>` 呼应。
- `NO_COLOR` / 非 tty / `TERM=dumb` 时退化为无色的 `>>> `，文字与列宽不变。
- 三色只用于 `>>>`；`==>` 与 ` -> ` 仍只染单色。

### 2.4 `ERROR:` / `warning:` 必须保留

纯文本环境（重定向、CI、`NO_COLOR`）里红蓝箭头无法区分严重度，
所以错误行箭头后必须跟 `ERROR:` 词，警告行跟 `warning:` 词（小写）。
词本身**不染色**，靠箭头颜色表达。

```c
log_step(LOG_ERR, "ERROR: %d file(s) failed to download", n);
```

## 3. 无箭头行

三种箭头是「大结构」的语法，**不是每行都要带箭头**。以下三类行不带箭头：

### 3.1 附加信息行（4 空格，与消息同列）

挂在 `>>>` / `==>` 下面解释参数，本身不是动作。4 空格 = 箭头 3 列 + 分隔 1 列。

```

>>> Installing 1.20.1-forge (1.20.1 / forge)
    Threads: 16 (libs) / 96 (assets)
```

### 3.2 逐项结果行（2 空格 + 计数器）

数千行的逐文件输出，越简洁越好。**去掉前面的 `OK`**，只在失败时行尾加红色 `FAIL`。

```

==> Downloading 105 libraries
 -> 2114 need to download, 1039 already cached
  (1/2114) net.minecraftforge:forge:1.20.1-47.4.28:universal
  (2/2114) com.google.guava:guava:31.1-jre
  ...（几千行）
  (2114/2114) org.ow2.asm:asm:9.5  FAIL
```

**计数器语义**（多线程下必须写清楚）：

- `(n/total)` 是「**已完成条数** / 计划总数」，按**完成顺序**递增，
  多线程下**不保证**与计划顺序一致，数字连续但对应的文件可能是跳着的。
- 重试批次**重新从 1 计数**（先打黄色 ` -> warning: retrying N failed file(s)`
  再打 `(1/N)`）。
- **总数未知时省略计数器**，只打两空格缩进 + label（如 `check_complete`
  边扫边下，assets 总数要遍历完才知道）。实现上约定 `total <= 0` 即不打印计数器。

### 3.3 交互提示（原样）

`Press Enter to return...` 这类等待输入的提示保持现状，不加箭头、不染色。

### 3.4 依赖列表行（2 空格，编号第 3 列）

模组依赖列表挂在 `==> Choose what dependencies to install:` 下面，实现为
`log_note2()`：2 空格 = 箭头位 1 列 + 分隔 1 列，编号直接顶格起，**没有计数器**。

```
==> Choose what dependencies to install:
  2  opt  Open Parties and Claims          (no compatible release)
  1  req  Fabric API                       0.166.2+26.3
```

- 编号自底向上（最底 = 1），加粗；可选依赖整段淡色（`D()`，见 §2.1 第 3 条）。
- 已安装的依赖行尾标 `(installed)`，beta/alpha 回退的版本标 `(beta)`/`(alpha)`。

## 4. 完整示例（定稿样张）

```
>>> Installing 1.20.1-forge (1.20.1 / forge)
    Threads: 16 (libs) / 96 (assets)
==> Downloading forge installer 47.4.28
==> Extracting install_profile.json
==> Downloading vanilla JSON
==> 61 vanilla + 44 forge = 105 libraries
==> Downloading 105 libraries
 -> 2114 need to download, 1039 already cached
  (1/2114) net.minecraftforge:forge:1.20.1-47.4.28:universal
  (2/2114) com.google.guava:guava:31.1-jre
  ...（几千行）
==> Start to run 3 processors
 -> [1/3] net.minecraftforge:installer:1.0
 -> [2/3] cpw.mods:bootstraplauncher:1.1.2
 -> [3/3] net.minecraftforge:fmlloader:1.20.1-47.4.28
==> Merging version JSON
==> Installation complete: 1.20.1-forge
```

失败时（注意收尾的 `==>` 仍要闭合）：

```
==> Downloading 105 libraries
 -> 2114 need to download, 0 already cached
 -> warning: retrying 3 failed file(s)
  (3/3) com.example:broken:1.0  FAIL
==> ERROR: 3 file(s) failed to download
==> ERROR: Installation failed: 1.20.1-forge
```

用户 Ctrl-C 取消时：

```
==> Downloading 105 libraries
 -> warning: cancelled by user
==> Installation cancelled: 1.20.1-forge
```

启动流程沿用同一套：

```
>>> Launching 1.20.1-forge (forge)
==> Java: /usr/lib/jvm/java-17-openjdk/bin/java (required major version: 17)
==> Memory: 4096 MB
==> Main class: cpw.mods.bootstraplauncher.BootstrapLauncher
==> Asset index: 17
==> Natives dir: /home/user/.minecraft/versions/1.20.1-forge/natives
==> Minecraft running (PID: 12345)
==> Minecraft exited with code 0
```

## 5. 颜色开关

- 只在 `isatty(STDOUT_FILENO)` 为真时输出 ANSI。
- 环境变量 `NO_COLOR` 存在（非空）时**关闭全部 ANSI，含加粗**。
- `TERM` 为空或等于 `dumb` 时同样关闭。
- 关闭时**只去掉转义序列，文字与缩进完全不变**——保证 `> log.txt` 得到干净纯文本，
  `>>>` 退化为三个普通 `>`。

## 6. 线程安全与缓冲

`src/version/install_fetch.c` 的 `dl_worker` 会在最多 96 个线程里并发打印。
日志模块必须满足：

- 用栈上缓冲 `vsnprintf` 拼出**完整一行**（含 `\n`），加锁后**一次 `fwrite`**；
- 禁止把一行拆成多次 `printf`（否则颜色码与文字会交错撕裂）；
- 单行缓冲上限 1024 字节，超长内容按 `%.*s` 截断，不允许溢出；
- `>>>` 的三色码在单行缓冲内一次拼完，不额外分片输出。

## 7. 与 ncurses 的边界

- 日志只在 `endwin()` 之后输出；返回 TUI 后由 `main.c` 重新 `initscr()`。
- TUI 内部（安装页、模组页）的提示不走本规范，仍用 `mvprintw` + `COLOR_PAIR`。
- 子函数不要自己调 `initscr()`；需要光标时 `echo()`/`curs_set(1)` 成对还原。

## 8. 实施记录（2026-11-28 完成）

改动集中在日志层，调用点文案未动：

| 文件 | 改动 |
|------|------|
| `src/common/log.c` | 新增 `put_arrow()`：`>>>` 逐字符输出红黄绿（`\033[1;31m>` / `\033[1;33m>` / `\033[1;32m>` + 复位），其余箭头单色；`log_task_open()` 前缀 `==>` → 三色 `>>>`（保留前置空行）；`log_step()` 前缀 `" =>"` → `"==>"`；`log_phase()` 前缀 `"  ->"` → `" ->"`；删除 `log_sub()` |
| `src/common/log.h` | 删除 `log_sub()` 声明；`log_task_open()` 去掉已无意义的 `LogStatus` 形参（`>>>` 固定三色）；注释同步为三种新箭头与统一 4 列 |
| 调用点 | 7 处 `log_task_open(LOG_INFO, ...)` 去掉实参，文案不变：`src/version/version.c:541`、`src/version/version.c:1047`、`src/version/forge_legacy.c:42`、`src/version/install_vanilla.c:42`、`src/version/install_vanilla.c:45`、`src/version/forge_modern.c:80`、`src/mod/mod_version_page.c:212` |
| `AGENTS.md` | 「CLI 输出统一走 `log.h`」一段与 `docs/` 索引同步为 `>>>` / `==>` / ` -> ` |
| `devlog/` | `TODO.md` 登记条目、`CHANGELOG.md` 记录 |

验证：

- `make clean && make` 0 warning。
- 临时 harness 链接 `src/common/log.c`，逐字节比对五种行：`>>>` 任务开头（含前置空行）、`==>` 步骤、` -> ` 阶段、4 空格附加信息、逐项 `(n/total) label` + `FAIL`；消息均从第 5 列开始。
- pty 下 `>>>` 为红黄绿、`==>` / ` -> ` 为蓝、失败行尾 `FAIL` 为红；`NO_COLOR=1` 与非 tty（重定向）时文字与列宽不变、无 ANSI。
- 真终端跑完整安装 / 启动 / 模组下载，用户实测确认颜色与层级符合 §4 样张。

## 9. 非目标

- 不改 TUI 界面内的任何显示。
- 不引入日志文件、日志轮转、时间戳。
- 不追求 100% 可机读（这是给人看的过程日志）。
- 不修改 CurseForge/Modrinth 的 API 请求与缓存（`/tmp` 那套）。
- **不管外部子进程的输出**：`unzip`、java processors 都继承父进程的
  stdout/stderr，它们自己往终端写的东西不受本规范控制。想让 `> log.txt` 完全干净
  得另加子进程重定向开关，那是独立的一项工作。

## 10. 待定项

- `\r` 覆盖式进度条（`(n/total)` 原地刷新）暂不做，保持逐行追加。
- 全部输出仍走 **stdout**（现状），错误不重定向到 stderr；如需要另立规范。
- `CMD:` 这类一行几千字符的调试输出，是否要加 `TMCL_DEBUG` 开关只在需要时打印。
