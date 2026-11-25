#ifndef LOG_H
#define LOG_H

/*
 * CLI 日志输出（规范见 docs/cli-output-style.md）
 *
 * 三级结构：==> 大任务 / => 步骤 / -> 阶段。箭头默认只染颜色并加粗，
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

/* ==> ：大任务开始/结束，必须成对 */
void log_task(LogStatus st, const char *fmt, ...);
/* 同 log_task，但先输出一个空行；用于大任务开头，收尾仍用 log_task */
void log_task_open(LogStatus st, const char *fmt, ...);
/*  => ：大任务中的一个步骤 */
void log_step(LogStatus st, const char *fmt, ...);
/*   -> ：步骤内部的一个阶段（默认缩进，用于细节描述） */
void log_phase(LogStatus st, const char *fmt, ...);
/*  -> ：步骤内部的流程动作（不缩进，与步骤行左对齐） */
void log_sub(LogStatus st, const char *fmt, ...);
/* 附加信息：4 空格缩进，不带箭头、不染色 */
void log_note(const char *fmt, ...);
/* 逐项结果行："  (n/total) label"，失败时行尾红色 FAIL；total <= 0 省略计数器 */
void log_item(int idx, int total, const char *label, int fail);

#endif /* LOG_H */
