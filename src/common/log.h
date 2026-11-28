#ifndef LOG_H
#define LOG_H

/*
 * CLI 日志输出（规范见 docs/specs/cli-output-style.md）
 *
 * 三级结构：>>> 大任务开头 / ==> 步骤与大任务收尾 /  -> 阶段。
 * 前缀统一 4 列（3 列箭头 + 1 个空格），消息从第 5 列开始。
 * ==> 与  -> 只染单色并加粗；>>> 固定红黄绿三色。
 * 消息里用 B("...") 包住的片段加粗。颜色在非 tty、NO_COLOR、TERM=dumb
 * 时自动关闭，此时只去掉转义序列，文字与缩进不变。
 *
 * 所有函数都是一次 vsnprintf + 一次 fwrite，可在多线程里直接调用。
 */

typedef enum {
  LOG_INFO = 0, /* 蓝：进行中的动作、普通信息 */
  LOG_OK,       /* 绿：完成、成功 */
  LOG_WARN,     /* 黄：警告、跳过、取消 */
  LOG_ERR       /* 红：错误、失败 */
} LogStatus;

/* 加粗片段：B("%s") → 关闭颜色时标记被丢弃，只留文字 */
#define B(s) "\001" s "\001"
/* 淡色片段：D("%s") → 颜色开启时转 \033[2m（可选依赖行），关闭时标记丢弃；
 * 同一行内 D() 与 B() 片段不得重叠（哨兵各自成对，互不嵌套） */
#define D(s) "\002" s "\002"

/* >>> ：大任务开始，先输出一个空行；固定红黄绿三色，每个任务只用一次 */
void log_task_open(const char *fmt, ...);
/* ==> ：大任务收尾（complete / failed / cancelled），必须闭合 */
void log_task(LogStatus st, const char *fmt, ...);
/* ==> ：大任务中的一个步骤 */
void log_step(LogStatus st, const char *fmt, ...);
/*  -> ：步骤内部的一个阶段（固定格式，不缩进） */
void log_phase(LogStatus st, const char *fmt, ...);
/* 附加信息：4 空格缩进，不带箭头、不染色 */
void log_note(const char *fmt, ...);
/* 附加信息：2 空格缩进（依赖列表行，数字落第 3 列），不带箭头、不染色 */
void log_note2(const char *fmt, ...);
/* 逐项结果行："  (n/total) label"，失败时行尾红色 FAIL；total <= 0 省略计数器 */
void log_item(int idx, int total, const char *label, int fail);

#endif /* LOG_H */
