# 版本级配置 — 功能规格

> 状态：**已实施**（V1 子页面 + V5 Java 选择器，2026-10-31 完成）。

## 概述

每个已安装版本可以在自己的目录里覆盖三项启动参数：**Java 路径**、**内存**、**追加 JVM 参数**。
三项互相独立，各自都能"继承全局"。覆盖为空 = 不写这个键 = 用全局值。

## 存储

- 路径：`<game_dir>/versions/<name>/tmcl.json`
- 格式：cJSON 对象，只认三个键
- **非空才写入**：`save_version_config()` 每次都重建整个对象，值为空串的键直接不写
- 读的时候缺哪个键就继承哪个键的全局值

```json
{
  "java_path": "auto",
  "memory": "8192",
  "jvm_args": "-XX:+UseG1GC"
}
```

> 注意：保存是**整对象重写**，手写进这个文件的其它键会在下次保存时丢失。

## 数据结构

`VersionInfo`（`src/version/version.h:8`）里三个字段承载覆盖值，容量是硬上限：

| 字段 | 容量 | JSON 键 | 装载上限 |
|------|------|---------|----------|
| `java_override[256]` | 256 | `java_path` | 255 |
| `memory_override[16]` | 16 | `memory` | 15 |
| `jvm_args_extra[512]` | 512 | `jvm_args` | 511 |

`init_versions()`（`src/version/version.c:251`）扫描完版本目录后逐个读 `tmcl.json` 填充这三个字段。

## java_path：三态

| 值 | 含义 |
|----|------|
| 键不存在 / 空串 | **继承全局** `java_path` |
| `"auto"` | **忽略全局**，强制按该版本的 `javaVersion.majorVersion` 探测 |
| 其它字符串 | 直接当作 java 可执行文件路径使用 |

启动时（`begin_version`，`src/version/version.c:695`）的优先级：

```
版本级路径 > 全局 java_path（非 auto 时）> 按 javaMajor 探测 > /usr/bin/java
```

对应打印的日志（实施 CLI 规范后会被新格式替换）：

| 分支 | 现有输出 |
|------|---------|
| 版本级指定路径 | `  Java: %s (version override)` |
| 全局非 auto | `  Java: %s (global config)` |
| 版本级 auto 探测成功 | `  Java: %s (version override: auto, major version: %d)` |
| 继承全局 auto 探测成功 | `  Java: %s (required major version: %d)` |
| 探测失败 | `  Java: /usr/bin/java (fallback)` |

## memory

| 值 | 含义 |
|----|------|
| 键不存在 / 空串 | 继承全局 `memory` |
| `"auto"` | 重新检测（等于全局 auto 的行为） |
| 纯十进制数字 | 直接作为 MB 数 |

- 版本级只接受 512–32768，UI 会校验（见下）；启动时 `begin_version` 也按同一范围校验，非法或越界时回退全局 `config_get_memory_mb()`。
- `"auto"` 走 `config_get_memory_mb()`：每次启动重新读取 `/proc/meminfo`，先算可用内存 `A`（有 `MemAvailable` 时用它；否则用 `max((MemTotal - 1 GiB) × 0.5, 0)`），再扣 256 MiB 预留得 `U = max(A - 256, 0)`，按下列分段计算 `H`，最后夹到 512–16384 MiB 并按 64 MiB 向下对齐；`/proc/meminfo` 无有效数据时回退 2048。
  分段（`U` 单位 MiB）：`U ≤ 4096: 0.8U`；`4096 < U ≤ 8192: 3276.8 + 0.7(U - 4096)`；`8192 < U ≤ 16384: 6144.0 + 0.4(U - 8192)`；`16384 < U ≤ 32768: 9420.8 + 0.2(U - 16384)`；`U > 32768: 12697.6 + 0.15(U - 32768)`。
- 全局 `auto` 检测出来后会**回写**成 `auto(<MB>)` 显示在配置页；每次启动版本时仍会重新探测并更新内存中的显示值。
- 最终拼成 `-Xmx<N>m`。

## jvm_args

- 追加位置：在 `-cp <classpath>` **之前**、`arguments.jvm` 之后。
- 启动时 `strdup` 后按空格切分，逐段塞进 `args[]`（受 `args[300]` 上限约束）。
- 与全局 `jvm_args` 的关系：**两者都生效**，全局先加、版本级后加，不互相覆盖。

## 界面

### 主页面（`version_config_page`，`src/version/version.c:1366`）

```
Version Config: 1.20.1-forge                    tap [q] to quit
```

| 行 | 列 | 内容 |
|----|----|------|
| 0 | 2 | `Version Config: <版本名>` |
| 0 | `col-15` | `tap [q] to quit` |
| 2 | 3 | `Key              Value` |
| 3 | 3 | `---              -----` |
| 4–6 | 2 | ` %-15s  %s` → `Java` / `Memory` / `JVM Args` 与各自的值 |
| 8–10 | 3 | `[ check & complete ]` / `[ rename ]` / `[ delete ]` |

- 光标项 `sel` 0–5：前三项是配置行，后三项是操作。
- `j`/`k`（或方向键）移动，`sel` 上限 5、下限 0；`q` 返回版本列表。
- 三行的值显示规则：覆盖为空显示 `global: <全局值>`，`JVM Args` 为空显示 `empty`。
- 只有 Java 行走选择器；Memory 与 JVM Args 是 `getnstr` 文本输入。

### Java 选择器（`pick_version_java_path`，`src/version/version.c:1217`）

```
Version Config: 1.20.1-forge                    tap [q] to back
   Java Path             Current: global: auto
      Global (auto)
      auto
   Detected
      /usr/lib/jvm/java-17-openjdk/bin/java
   User added
      /opt/jdk-21/bin/java
```

- 列表顺序：`Global (<全局值>)` → `auto` → `Detected` 节 → `User added` 节。
- 选项总数 `total = 2 + detected + user`；`Detected` 来自 `detect_java_paths()`，
  `User added` 来自全局配置的 `java_paths` 数组（`MAX_JAVA_PATHS` 32，`JAVA_PATH_LEN` 512）。
- 列表从第 3 行开始、第 5 列起，节标题在第 3 列；撑不下时显示 `...more above...` /
  `...more below...`，滚动窗口 `max_display = row - 5`。
- 打开时光标定位到当前值所在行。
- Enter 选中 → 写回 `java_override` → `save_version_config()`；选 `Global` 就是清空覆盖。
- `q` 不改动直接返回。

### Memory 输入（`sel == 1`）

```
Version Config: 1.20.1-forge
   Memory              Current: global: auto(11946)
   Memory (MB / 'auto' / 'global'; Enter = cancel):
   >
```

| 输入 | 结果 |
|------|------|
| 直接 Enter（空） | **取消**，不写盘 |
| `global`（`strcasecmp`，大小写不敏感，精确匹配） | 清空版本级覆盖，回到继承全局 |
| `auto` | 存成小写 `"auto"` |
| 512–32768 的纯十进制 | 规范化存成数字（`strtol` + `*num_end == '\0'` + 越界检查） |
| 其它（`abc`、`100`、`32769`、`1 024`） | 不保存，第 7 行红色 `COLOR_PAIR(1)` 显示 `invalid value: enter MB between 512 and 32768`，重新等待输入 |

输入缓冲 16 字节（`getnstr` 最多 15 字符）。

### JVM Args 输入（`sel == 2`）

提示行 `Extra JVM args ('global' / Enter = cancel):`，输入缓冲 512 字节（最多 511 字符）。

| 输入 | 结果 |
|------|------|
| 直接 Enter（空） | **取消** |
| `global`（大小写不敏感） | 清空版本级覆盖 |
| 其它非空 | 整体作为一段字符串保存，启动时按空格切分 |

## 校验规则汇总

- Memory 在 UI 与启动时都校验：版本级仅接受 512–32768 的纯数字（或
  `auto` / 空串继承），非法或越界回退全局；全局配置页同样限制
  512–32768，`config_get_memory_mb()` 对纯数字结果再做一次 clamp；全局
  `auto` 自动分配结果限制在 512–16384。
- `java_path` 写入时不校验文件是否存在、是否可执行——只有配置页的"用户添加"
  路径会校验 `access(X_OK)` 并 `realpath` 去重。
- 超过 255 字符的 java 路径在写入 `java_override[256]` 时会被截断。

## 已知问题

- `download_source`、`isolate` 等全局项**没有**版本级覆盖，只有这三项有。

## 改这里要同步的文件

- `src/version/version.c`：`init_versions()` 读、`save_version_config()` 写、
  `version_config_page()` UI、`pick_version_java_path()` 选择器、`begin_version()` 消费。
- `src/version/version.h`：`VersionInfo` 的字段与容量。
- `AGENTS.md` 的「版本级配置」小节与本文件。
