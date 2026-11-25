# CLI 输出规范（v1）

> 状态：**已实施**（2026-11-25，分支 `refactor/cli-output`）。`src/common/log.{c,h}`
> 提供全套接口，7 个文件的 131 处 `printf` 已收敛到 5 处交互提示（`Press Enter`
> 之类），其余输出统一走 `log_task` / `log_step` / `log_phase` / `log_note` /
> `log_item`。
>
> 规范正文（第 1–7 节）保持不变，第 8 节是逐文件对照表，第 9 节记录实现。

## 1. 三级结构

所有**成体系**的输出只用下面三种箭头。箭头 3 列宽，后接一个空格，**消息从第 5 列开始**。

| 符号 | 宽 | 语义 | 颜色 | 示例 |
|------|----|------|------|------|
| `==> ` | 4 | **大任务**的开始与结束，成对出现 | 蓝（开始）/ 绿·红·黄（结束，见下） | `==> Installing 1.20.1-forge (1.20.1 / forge)` |
| ` => ` | 4 | 大任务中的**一个步骤**，通常串行 | 蓝 | ` => Downloading 105 libraries` |
| ` -> ` | 4 | 步骤内部的**一个阶段**或细节 | 蓝（警告类如重试、取消用黄） | ` -> warning: cancelled` |
| `  -> ` | 5 | 同上，但再缩进一格（**默认**） | 蓝（警告类用黄） | `  -> warning: retrying 3 failed file(s)` |

### 缩进规则

- `->` **默认再缩进一格**（`  -> `），消息第 6 列，用于"对当前步骤内容的描述"：
  文件统计、processor 序号、子项进度。
- 不缩进的 ` -> ` 用于步骤内部的**流程动作**行（Retry、Cancel 这类"整步的过渡"），
  与上方步骤行左对齐，形成"回到步骤层"的视觉。
- 拿不准时用缩进版。

### 使用原则

- 层级表达**嵌套关系**，不是装饰：`==>` 包住 `=>`，`=>` 包住 `->`。
- 短的串行动作用 `=>`，不要为了显得整齐而滥用 `==>`。

### 大任务前留空行

每个大任务**开头**的 `==>` 之前先输出一个空行，把相邻任务在视觉上分开
（实现：`log_task_open()`）。**收尾行不加空行**，紧跟前一条输出。

### `==>` 的三态闭合

`==>` **必须成对**，每个出口都要打一条，按实际结果三选一：

| 结果 | 收尾行 | 颜色 |
|------|--------|------|
| 成功 | `==> <Task> complete: <name>` | 绿 |
| 失败 | `==> ERROR: <Task> failed: <name>` | 红 |
| 取消 | `==> <Task> cancelled: <name>` | 黄 |

现在的 `forge_modern.c` 在**所有**出口（含下载失败、用户 Ctrl-C）都打
`Installation complete`，实施时必须按返回值分支，不能让绿色完成行盖住失败。

## 2. 行内样式：只染箭头 + 加粗关键信息

### 2.1 颜色只给箭头

**不整行染色**（整片绿/黄/红在日志里很吵，用户明确否决）。一条行里最多两处样式：

1. 行首箭头：颜色（见 2.2）+ `\033[1m` 加粗；
2. 消息内**关键信息**：`\033[1m` 加粗、**不换色**。

关键信息指：任务目标名（`1.20.1-forge`）、数量与版本号（`105`、`47.4.28`）、
完成行里的目标名。

括号里的补充说明（`(1.20.1 / forge)`）**不加粗**。

### 2.2 颜色语义

| 颜色 | 代码 | 何时用 |
|------|------|--------|
| 蓝 | `\033[1;34m` | 正在进行的动作、普通信息（默认） |
| 绿 | `\033[1;32m` | 完成、成功 |
| 黄 | `\033[1;33m` | 警告、跳过、取消 |
| 红 | `\033[1;31m` | 错误、失败 |

**步骤行即使成功了也保持蓝色**——成功由最后的绿色 `==>` 收尾行传达，
中间步骤不逐个变绿（否则整屏花花绿绿）。

### 2.3 `ERROR:` / `warning:` 必须保留

纯文本环境（重定向、CI、`NO_COLOR`）里红蓝箭头无法区分严重度，
所以错误行箭头后必须跟 `ERROR:` 词，警告行跟 `warning:` 词（小写）。
词本身**不染色**，靠箭头颜色表达。

```c
printf("\033[1;31m => \033[0mERROR: %d file(s) failed to download\n");
```

## 3. 无箭头行

三种箭头是"大结构"的语法，**不是每行都要带箭头**。以下三类行不带箭头：

### 3.1 附加信息行（4 空格，与消息同列）

挂在 `==>`/`=>` 下面解释参数，本身不是动作。

```

==> Installing 1.20.1-forge (1.20.1 / forge)
    Threads: 16 (libs) / 96 (assets)
```

### 3.2 逐项结果行（2 空格 + 计数器）

数千行的逐文件输出，越简洁越好。**去掉前面的 `OK`**，只在失败时行尾加红色 `FAIL`。

```
  -> 2114 need to download, 1039 already cached
  (1/2114) net.minecraftforge:forge:1.20.1-47.4.28:universal
  (2/2114) com.google.guava:guava:31.1-jre
  ...（几千行）
  (2114/2114) org.ow2.asm:asm:9.5  FAIL
```

**计数器语义**（多线程下必须写清楚）：

- `(n/total)` 是「**已完成条数** / 计划总数」，按**完成顺序**递增，
  多线程下**不保证**与计划顺序一致，数字连续但对应的文件可能是跳着的。
- 重试批次**重新从 1 计数**（先打黄色 `  -> warning: retrying N failed file(s)` 再打 `(1/N)`）。
- **总数未知时省略计数器**，只打两空格缩进 + label（如 `check_complete`
  边扫边下，assets 总数要遍历完才知道）。实现上约定 `total <= 0` 即不打印计数器。

### 3.3 交互提示（原样）

`Press Enter to return...` 这类等待输入的提示保持现状，不加箭头、不染色。

## 4. 完整示例（定稿样张）

```
==> Installing 1.20.1-forge (1.20.1 / forge)
    Threads: 16 (libs) / 96 (assets)
 => Downloading forge installer 47.4.28
 => Extracting install_profile.json
 => Downloading vanilla JSON
 => 61 vanilla + 44 forge = 105 libraries
 => Downloading 105 libraries
  -> 2114 need to download, 1039 already cached
  (1/2114) net.minecraftforge:forge:1.20.1-47.4.28:universal
  (2/2114) com.google.guava:guava:31.1-jre
  ...（几千行）
 => Start to run 3 processors
  -> [1/3] net.minecraftforge:installer:1.0
  -> [2/3] cpw.mods:bootstraplauncher:1.1.2
  -> [3/3] net.minecraftforge:fmlloader:1.20.1-47.4.28
 => Merging version JSON
==> Installation complete: 1.20.1-forge
```

失败时（注意 `==>` 仍要闭合）：

```
 => Downloading 105 libraries
  -> 2114 need to download, 0 already cached
  -> warning: retrying 3 failed file(s)
  (3/3) com.example:broken:1.0  FAIL
 => ERROR: 3 file(s) failed to download
==> ERROR: Installation failed: 1.20.1-forge
```

用户 Ctrl-C 取消时：

```
 => Downloading 105 libraries
 => warning: cancelled by user
==> Installation cancelled: 1.20.1-forge
```

启动流程沿用同一套：

```
==> Launching 1.20.1-forge (forge)
    Main class: cpw.mods.bootstraplauncher.BootstrapLauncher
    Java: /usr/lib/jvm/java-17-openjdk/bin/java
==> Minecraft exited with code 0
```

## 5. 颜色开关

- 只在 `isatty(STDOUT_FILENO)` 为真时输出 ANSI。
- 环境变量 `NO_COLOR` 存在（非空）时**关闭全部 ANSI，含加粗**。
- `TERM` 为空或等于 `dumb` 时同样关闭。
- 关闭时**只去掉转义序列，文字与缩进完全不变**——保证 `> log.txt` 得到干净纯文本。

## 6. 线程安全与缓冲

`src/version/install_fetch.c` 的 `dl_worker` 会在最多 96 个线程里并发打印。
日志模块必须满足：

- 用栈上缓冲 `vsnprintf` 拼出**完整一行**（含 `\r\n`），加锁后**一次 `fwrite`**；
- 禁止把一行拆成多次 `printf`（否则颜色码与文字会交错撕裂）；
- 单行缓冲上限 1024 字节，超长内容按 `%.*s` 截断，不允许溢出。

## 7. 与 ncurses 的边界

- 日志只在 `endwin()` 之后输出；返回 TUI 后由 `main.c` 重新 `initscr()`。
- TUI 内部（安装页、模组页）的提示不走本规范，仍用 `mvprintw` + `COLOR_PAIR`。
- 子函数不要自己调 `initscr()`；需要光标时 `echo()`/`curs_set(1)` 成对还原。

## 8. 改造清单（实施时照此替换）

| 文件 | 现状 | 新格式 |
|------|------|--------|
| `forge_modern.c` `forge_legacy.c` | `\n=== Installing %s (%s) ===\n` | `==> Installing <b>%s</b> (%s)` |
| | `  Threads: %d (libs) / %d (assets)` | 附加信息行，数字加粗 |
| | `  %s version: %s (pre-selected)` | **删除**（版本选择已在 TUI 完成） |
| | `  Fetching %s versions...` | ` => Fetching %s versions` |
| | `  Selected: %s` | **删除** |
| | `  Downloading installer...` | ` => Downloading forge installer <b>%s</b>` |
| | `  Extracting install_profile.json...` | ` => Extracting install_profile.json` |
| | `  Downloading vanilla JSON...` | ` => Downloading vanilla JSON` |
| | `  Libraries: %d vanilla + %d forge = %d total` | ` => <b>%d</b> vanilla + <b>%d</b> forge = <b>%d</b> libraries` |
| | `  Downloading %d files...` | ` => Downloading <b>%d</b> libraries` |
| | `  Retrying %d failed file(s)...` | `  -> ` 黄 `warning: retrying <b>%d</b> failed file(s)` |
| | `\n=== %d file(s) failed to download ===\n` | ` => ` 红 `ERROR: %d file(s) failed to download` |
| | `  Running %d processor(s)...` | ` => Start to run <b>%d</b> processors` |
| | `  [%d/%d] %s` | `  -> [%d/%d] %s` |
| | `  Merging version JSON...` | ` => Merging version JSON` |
| | `\n=== Installation complete: %s ===\n` | 按结果三选一（见 §1 三态闭合），**不能无条件打绿色** |
| | `  (cancelled by user)` | ` => ` 黄 `warning: cancelled by user` |
| `forge_common.c` | `  Processor: %s` | 并入 `  -> [%d/%d] %s`，不单独打 |
| | 3 次 `printf` 拼出的 `CMD: ...` | 合进**一次**缓冲输出（§6），不加箭头；classpath 可达 32KB，截断到单行上限 |
| | `  OK` / `  FAILED (exit code: %d)` | 成功不打；失败用红 `ERROR:` 行 |
| | `  CANCELLED` | 黄 `warning: cancelled` |
| `install_fetch.c` | `  OK  %s` / `  FAIL %s` | `  (n/total) %s` + 失败行尾红 `FAIL` |
| | `  SKIP %s` | `  (n/total) %s`（跳过不标记） |
| | `  FORK/WAIT/CORRUPT ...` | 红 `ERROR:` 行 |
| | `\n  Downloading assets...`（原缺失） | ` => Downloading assets`，其下 `  -> N need to download, M already cached` |
| | 全部已缓存分支 | ` => Assets already cached: <b>N</b> files` |
| `version.c` | `=== Launching %s (%s) ===` | `==> Launching <b>%s</b> (%s)` |
| | `  Main class:` / `  Java:` / `  Asset index:` / `  Natives dir:` | 附加信息行（4 空格） |
| | `  Classpath length: %zu` | **删除**（调试噪音，需要时临时加回） |
| | `Downloading authlib-injector...` | ` => Downloading authlib-injector` |
| | `Minecraft terminated by signal %d` | 红 `==> ERROR: Minecraft terminated by signal <b>%d</b>` |
| | `Minecraft exited with code %d` | `==> Minecraft exited with code <b>%d</b>`（0 绿、非 0 红） |
| | `\n=== Check & Complete: %s ===\n\n` | `==> Check & Complete: <b>%s</b>` |
| | `  Downloading: %s` + `OK`/`FAIL` | 逐项结果行 |
| | `\n--- Total ---\n` + `Checked: ...` | `==> Check & Complete finished` + 附加信息行 |
| | 库/资源包检查（原无父级步骤行） | ` => Checking libraries` / ` => Checking assets`，各自带 `  -> Libraries: ...` / `  -> Assets: ...` 汇总 |
| `install_vanilla.c` | 同 `forge_*` 的步骤文案 | 同上 |
| `mod_version_page.c` | 下载前无提示 | `==> Downloading <b>%s</b>`（大任务开头） |
| | `\nSuccess!` / `\nFIELD ! you may check your network.` | 绿 `==> Download complete: <b>%s</b>` / 红 `==> ERROR: download failed: <b>%s</b>` |

表里没列到的 `printf` 视为调试输出，可以保持原样；但**任何一行都不许由多次
`printf` 拼成**（§6），遇到就合并成一次输出。全项目 131 处里，`forge_common.c`
的 19 处与 `version.c` 的 authlib-injector / signal 两处必须一起改，否则层级会断。

## 9. 实现（已完成）

新增 `src/common/log.{c,h}`，把前缀、颜色、锁、`isatty` 判断收敛在这里：

```c
typedef enum { LOG_INFO, LOG_OK, LOG_WARN, LOG_ERR } LogStatus;

void log_task(LogStatus st, const char *fmt, ...);   // ==>
void log_task_open(LogStatus st, const char *fmt, ...); // 空行 + ==>
void log_step(LogStatus st, const char *fmt, ...);   //  =>
void log_phase(LogStatus st, const char *fmt, ...);  //   ->
void log_sub(LogStatus st, const char *fmt, ...);    //  ->（不缩进）
void log_note(const char *fmt, ...);                 // 附加信息，4 空格
void log_item(int idx, int total, const char *label, int fail);
```

加粗用行内标记：`#define B(s) "\001" s "\001"`，由模块把 `\001` 转成
`\033[1m`（颜色开关关闭时直接丢弃），调用处写：

```c
log_task(LOG_INFO, "Installing " B("%s") " (%s)", name, ver);
```

这样保持单次 `vsnprintf`、天然线程安全，也不必引入新的格式化实现。

实现要点：

- 大任务开头用 `log_task_open()`（空行 + `==>`），收尾仍用 `log_task()`；
  空行与任务行在同一把锁内输出，不会和其他线程的输出交错。
- 每行在栈上 `vsnprintf` 组完整行（上限 `LOG_LINE_MAX` 1024，截断时补
  `\033[0m`），再加锁一次 `fwrite` + `fflush`，96 线程并发也不会撕裂。
- 开关每次调用现算：`NO_COLOR` 非空 / `TERM` 为空或 `dumb` / `stdout` 不是
  终端 → 全部关闭（连 `B()` 的加粗也丢弃）。
- `Makefile` 用 `$(wildcard src/common/*.c)` 自动收录 `log.c`，无需改动。
- `CMD:` 行由调用方拼成一块后交给 `log_note`，超长由 log 层截断到单行上限。
- 逐文件 `FAIL` 保持行尾（第 11 节的待定项按本文档选择定案）。

## 10. 非目标

- 不改 TUI 界面内的任何显示。
- 不引入日志文件、日志轮转、时间戳。
- 不追求 100% 可机读（这是给人看的过程日志）。
- 不修改 CurseForge/Modrinth 的 API 请求与缓存（`/tmp` 那套）。
- **不管外部子进程的输出**：`curl`、`unzip`、java processors 都继承父进程的
  stdout/stderr，它们自己往终端写的东西不受本规范控制。想让 `> log.txt` 完全干净
  得另加子进程重定向开关，那是独立的一项工作。

## 11. 待定项

> 下列前两条已在实现时定案（逐项 `FAIL` 保持行尾；`CMD:` 由 log 层截断成单行，
> 未加 `TMCL_DEBUG` 开关），余项仍按原样保留。

- 逐项行的 `FAIL` 放在**行尾**（本文档的选择），若更希望放计数器后面
  （`  (37/2114) FAIL com.example:broken:1.0`）再改，只影响 `log_item()`。
- `\r` 覆盖式进度条（`(n/total)` 原地刷新）暂不做，保持逐行追加。
- 全部输出仍走 **stdout**（现状），错误不重定向到 stderr；如需要另立规范。
- `CMD:` 这类一行几千字符的调试输出，是否要加 `TMCL_DEBUG` 开关只在需要时打印，
  等实施时再定。
