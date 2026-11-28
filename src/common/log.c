#include "log.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>

/* 单行上限（含 \n）：规范 §6 要求 1024 字节，超长截断 */
#define LOG_LINE_MAX 1024
/* 加粗标记：B() 展开出来的哨兵字符，输出前转成 ANSI 或丢弃 */
#define BOLD_MARK '\001'
/* 淡色标记：D() 展开出来的哨兵字符，输出前转成 \033[2m 或丢弃 */
#define DIM_MARK '\002'

static pthread_mutex_t g_log_lock = PTHREAD_MUTEX_INITIALIZER;

static const char *color_for(LogStatus st) {
  switch (st) {
    case LOG_OK:
      return "\033[1;32m";
    case LOG_WARN:
      return "\033[1;33m";
    case LOG_ERR:
      return "\033[1;31m";
    default:
      return "\033[1;34m";
  }
}

/* 非 tty、NO_COLOR、TERM 为空或 dumb 时关闭全部 ANSI（含加粗） */
static int color_enabled(void) {
  const char *no = getenv("NO_COLOR");
  const char *term = getenv("TERM");
  if (no != NULL && no[0] != '\0') return 0;
  if (term == NULL || term[0] == '\0' || strcmp(term, "dumb") == 0) return 0;
  return isatty(STDOUT_FILENO) ? 1 : 0;
}

static size_t put(char *dst, size_t cap, size_t n, const char *s, size_t len) {
  if (n >= cap) return n;
  if (len > cap - n) len = cap - n;
  memcpy(dst + n, s, len);
  return n + len;
}

static size_t puts_str(char *dst, size_t cap, size_t n, const char *s) {
  return put(dst, cap, n, s, strlen(s));
}

/*
 * 行首箭头：==> 与  -> 用单色；>>> 固定红黄绿三色（逐字符）。
 * color 为 NULL 或颜色关闭时只输出纯文本箭头，列宽不变。
 */
static size_t put_arrow(char *line, size_t cap, size_t n, const char *arrow,
                        const char *color, int color_on) {
  if (color == NULL || !color_on) return puts_str(line, cap, n, arrow);
  if (strcmp(arrow, ">>>") == 0) {
    n = puts_str(line, cap, n, "\033[1;31m>");
    n = puts_str(line, cap, n, "\033[1;33m>");
    n = puts_str(line, cap, n, "\033[1;32m>");
    return puts_str(line, cap, n, "\033[0m");
  }
  n = puts_str(line, cap, n, color);
  n = puts_str(line, cap, n, arrow);
  return puts_str(line, cap, n, "\033[0m");
}

/*
 * 统一出口：arrow 是行首记号（">>>" / "==>" / " ->"，附加信息行传 "   "），
 * color 为 NULL 表示这一行不染箭头（附加信息行）。
 * 消息里的 BOLD_MARK 在允许颜色时转成加粗、DIM_MARK 转成淡色，
 * 否则标记直接丢弃。
 * 整行拼好后加锁一次 fwrite，避免多线程撕裂。
 */
static void emit_line(const char *arrow, const char *color, const char *fmt,
                      va_list ap, int lead_blank) {
  char msg[LOG_LINE_MAX];
  char line[LOG_LINE_MAX];
  int color_on = color_enabled();
  size_t cap = LOG_LINE_MAX - 2; /* 给 \n 和结尾 \0 留位置 */
  size_t n = 0;
  int cut = 0;

  vsnprintf(msg, sizeof msg, fmt, ap);

  n = put_arrow(line, cap, n, arrow, color, color_on);
  n = puts_str(line, cap, n, " ");

  int bold = 0;
  int dim = 0;
  for (const char *p = msg; *p != '\0'; p++) {
    if (n >= cap) {
      cut = 1;
      break;
    }
    if (*p == BOLD_MARK) {
      if (color_on) {
        n = puts_str(line, cap, n, bold ? "\033[0m" : "\033[1m");
        bold = !bold;
      }
      continue;
    }
    if (*p == DIM_MARK) {
      if (color_on) {
        n = puts_str(line, cap, n, dim ? "\033[0m" : "\033[2m");
        dim = !dim;
      }
      continue;
    }
    line[n++] = *p;
  }
  /* 被截断时补一个重置，避免终端残留加粗/颜色 */
  if (cut && color_on) n = puts_str(line, cap, n, "\033[0m");
  line[n++] = '\n';

  pthread_mutex_lock(&g_log_lock);
  if (lead_blank) fputc('\n', stdout); /* 大任务之间留一个空行 */
  fwrite(line, 1, n, stdout);
  fflush(stdout);
  pthread_mutex_unlock(&g_log_lock);
}

void log_task(LogStatus st, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  emit_line("==>", color_for(st), fmt, ap, 0);
  va_end(ap);
}

void log_task_open(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  emit_line(">>>", color_for(LOG_INFO), fmt, ap, 1); /* 固定三色，忽略状态 */
  va_end(ap);
}

void log_step(LogStatus st, const char *fmt, ...) {
  va_list ap;
  /* 步骤行不逐个变绿：成功仍用蓝色，由收尾的 ==> 传达结果（规范 §2.2） */
  const char *color = (st == LOG_OK) ? color_for(LOG_INFO) : color_for(st);
  va_start(ap, fmt);
  emit_line("==>", color, fmt, ap, 0);
  va_end(ap);
}

void log_phase(LogStatus st, const char *fmt, ...) {
  va_list ap;
  const char *color = (st == LOG_OK) ? color_for(LOG_INFO) : color_for(st);
  va_start(ap, fmt);
  emit_line(" ->", color, fmt, ap, 0);
  va_end(ap);
}

void log_note(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  emit_line("   ", NULL, fmt, ap, 0); /* 3 空格箭头位 + 1 空格分隔 = 4 空格 */
  va_end(ap);
}

void log_note2(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  emit_line(" ", NULL, fmt, ap, 0); /* 1 空格箭头位 + 1 空格分隔 = 2 空格 */
  va_end(ap);
}

void log_item(int idx, int total, const char *label, int fail) {
  char head[64];
  char line[LOG_LINE_MAX];
  int color_on = color_enabled();
  size_t cap = LOG_LINE_MAX - 2;
  size_t n = 0;
  int cut = 0;

  if (total > 0) {
    snprintf(head, sizeof head, "  (%d/%d) ", idx, total);
    n = puts_str(line, cap, n, head);
  } else {
    n = puts_str(line, cap, n, "  "); /* 总数未知：省略计数器（规范 §3.2） */
  }
  for (const char *p = label; *p != '\0'; p++) {
    if (n >= cap) {
      cut = 1;
      break;
    }
    line[n++] = *p;
  }
  if (fail) {
    n = puts_str(line, cap, n, "  ");
    if (color_on) n = puts_str(line, cap, n, "\033[1;31m");
    n = puts_str(line, cap, n, "FAIL");
    if (color_on) n = puts_str(line, cap, n, "\033[0m");
  }
  if (cut && color_on) n = puts_str(line, cap, n, "\033[0m");
  line[n++] = '\n';

  pthread_mutex_lock(&g_log_lock);
  fwrite(line, 1, n, stdout);
  fflush(stdout);
  pthread_mutex_unlock(&g_log_lock);
}
