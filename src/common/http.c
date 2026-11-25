#define _GNU_SOURCE

#include "common/http.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "common/file.h"
#include "common/mirror.h"

#define HTTP_MAX_ARGS 80
#define HTTP_MAX_HEADERS 24

// 调用方没指定时用的连接超时。DNS 被污染或主机不可达时，curl 默认会等很久
// （IPv6 连接超时默认 300s），表现为界面卡死；这里兜底 15s。
#define HTTP_DEFAULT_CONNECT_TIMEOUT 15

// 内存请求要拿状态码：让 curl 在 body 末尾追加一行标记，读完再剥离。
// 用标记而不是 -i（响应头）是为了不解析 HTTP 头，也不改变 body 的语义。
#define HTTP_STATUS_TAG "@@TMCL_HTTP_STATUS:"
#define HTTP_STATUS_FORMAT "\n" HTTP_STATUS_TAG "%{http_code}@@"

typedef struct {
  char *items[HTTP_MAX_ARGS];
  int count;
} HttpArgv;

// 有效连接超时：调用方给了正数就用它，否则用默认值。
static int connect_timeout(const HttpOpts *o) {
  return o->connect_timeout_sec > 0 ? o->connect_timeout_sec
                                    : HTTP_DEFAULT_CONNECT_TIMEOUT;
}

static int argv_add(HttpArgv *a, char *s) {
  if (a->count >= HTTP_MAX_ARGS - 1)
    return -1;
  a->items[a->count++] = s;
  return 0;
}

#define HTTP_ARG(a, s, ret)                                                    \
  do {                                                                         \
    if (argv_add(&(a), (char *)(s)) != 0)                                      \
      return (ret);                                                            \
  } while (0)

// 拼 "Content-Type: ..."；返回 0 成功，-1 表示过长。
static int build_content_type(const char *content_type, char *buf,
                              size_t buf_size, const char **out) {
  *out = NULL;
  if (!content_type)
    return 0;

  int n = snprintf(buf, buf_size, "Content-Type: %s", content_type);
  if (n < 0 || (size_t)n >= buf_size)
    return -1;
  *out = buf;
  return 0;
}

static char *read_all_fd(int fd) {
  size_t cap = 4096;
  size_t len = 0;
  char *buf = malloc(cap);
  if (!buf)
    return NULL;

  for (;;) {
    if (len + 1 >= cap) {
      size_t new_cap = cap * 2;
      char *new_buf = realloc(buf, new_cap);
      if (!new_buf) {
        free(buf);
        return NULL;
      }
      buf = new_buf;
      cap = new_cap;
    }

    ssize_t n = read(fd, buf + len, cap - len - 1);
    if (n < 0) {
      if (errno == EINTR)
        continue;
      free(buf);
      return NULL;
    }
    if (n == 0)
      break;
    len += (size_t)n;
  }

  buf[len] = '\0';
  return buf;
}

// 剥离 -w 追加的状态码标记并返回状态码；没有标记返回 0（未请求状态码）。
static int take_status(char *body) {
  if (!body)
    return 0;
  char *p = strstr(body, "\n" HTTP_STATUS_TAG);
  if (!p)
    return 0;
  int code = atoi(p + strlen("\n" HTTP_STATUS_TAG));
  *p = '\0';
  return code;
}

// 内存请求：curl 的 stdout 接到管道；即使 curl 退出码非 0 也返回已读 body。
// status_out 非 NULL 时写入 HTTP 状态码，0 表示 curl 根本没拿到响应。
static char *run_curl_memory(char *const argv[], int *status_out) {
  int fds[2];
  if (pipe(fds) != 0)
    return NULL;

  pid_t pid = fork();
  if (pid < 0) {
    close(fds[0]);
    close(fds[1]);
    return NULL;
  }

  if (pid == 0) {
    close(fds[0]);
    if (dup2(fds[1], STDOUT_FILENO) < 0)
      _exit(127);
    close(fds[1]);
    execvp("curl", argv);
    _exit(127);
  }

  close(fds[1]);
  char *body = read_all_fd(fds[0]);
  close(fds[0]);

  int status;
  while (waitpid(pid, &status, 0) < 0) {
    if (errno != EINTR) {
      free(body);
      return NULL;
    }
  }
  if (status_out)
    *status_out = take_status(body);
  return body;
}

static HttpResult wait_for_download(pid_t pid,
                                    const volatile sig_atomic_t *cancel) {
  int status;

  if (!cancel) {
    while (waitpid(pid, &status, 0) < 0) {
      if (errno != EINTR)
        return HTTP_WAIT_ERR;
    }
  } else {
    for (;;) {
      if (*cancel) {
        kill(pid, SIGKILL);
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
        return HTTP_CANCELED;
      }

      pid_t r = waitpid(pid, &status, WNOHANG);
      if (r == pid)
        break;
      if (r < 0) {
        if (errno == EINTR)
          continue;
        return HTTP_WAIT_ERR;
      }
      usleep(100000);
    }
  }

  if (WIFEXITED(status) && WEXITSTATUS(status) == 0)
    return HTTP_OK;
  return HTTP_ERR;
}

static char *http_get_memory_once(const char *url, const char *content_type,
                                  const HttpOpts *opts) {
  if (!url)
    return NULL;

  static const HttpOpts default_opts = {0};
  const HttpOpts *o = opts ? opts : &default_opts;
  if (o->header_count < 0 || o->header_count > HTTP_MAX_HEADERS)
    return NULL;
  if (o->status_out)
    *o->status_out = 0;

  HttpArgv a = {{0}, 0};
  char ct_buf[300];
  const char *ct_arg = NULL;
  if (build_content_type(content_type, ct_buf, sizeof(ct_buf), &ct_arg) != 0)
    return NULL;

  HTTP_ARG(a, "curl", NULL);
  HTTP_ARG(a, "-s", NULL);
  if (!o->no_follow_redirects)
    HTTP_ARG(a, "-L", NULL);

  if (ct_arg) {
    HTTP_ARG(a, "-H", NULL);
    HTTP_ARG(a, ct_arg, NULL);
  }
  for (int i = 0; i < o->header_count; i++) {
    if (!o->headers || !o->headers[i])
      return NULL;
    HTTP_ARG(a, "-H", NULL);
    HTTP_ARG(a, o->headers[i], NULL);
  }

  char connect_buf[16];
  char max_buf[16];
  snprintf(connect_buf, sizeof(connect_buf), "%d", connect_timeout(o));
  HTTP_ARG(a, "--connect-timeout", NULL);
  HTTP_ARG(a, connect_buf, NULL);
  if (o->max_time_sec > 0) {
    snprintf(max_buf, sizeof(max_buf), "%d", o->max_time_sec);
    HTTP_ARG(a, "--max-time", NULL);
    HTTP_ARG(a, max_buf, NULL);
  }

  if (o->fail_on_http_error)
    HTTP_ARG(a, "--fail", NULL);
  if (o->show_error)
    HTTP_ARG(a, "--show-error", NULL);
  if (o->status_out) {
    HTTP_ARG(a, "-w", NULL);
    HTTP_ARG(a, HTTP_STATUS_FORMAT, NULL);
  }

  HTTP_ARG(a, url, NULL);
  a.items[a.count] = NULL;
  return run_curl_memory(a.items, o->status_out);
}

static char *http_post_memory_once(const char *url, const char *body,
                                   const char *content_type,
                                   const HttpOpts *opts) {
  if (!url || !body)
    return NULL;

  static const HttpOpts default_opts = {0};
  const HttpOpts *o = opts ? opts : &default_opts;
  if (o->header_count < 0 || o->header_count > HTTP_MAX_HEADERS)
    return NULL;
  if (o->status_out)
    *o->status_out = 0;

  HttpArgv a = {{0}, 0};
  char ct_buf[300];
  const char *ct_arg = NULL;
  if (build_content_type(content_type, ct_buf, sizeof(ct_buf), &ct_arg) != 0)
    return NULL;

  HTTP_ARG(a, "curl", NULL);
  HTTP_ARG(a, "-s", NULL);
  if (!o->no_follow_redirects)
    HTTP_ARG(a, "-L", NULL);

  if (ct_arg) {
    HTTP_ARG(a, "-H", NULL);
    HTTP_ARG(a, ct_arg, NULL);
  }
  for (int i = 0; i < o->header_count; i++) {
    if (!o->headers || !o->headers[i])
      return NULL;
    HTTP_ARG(a, "-H", NULL);
    HTTP_ARG(a, o->headers[i], NULL);
  }

  char connect_buf[16];
  char max_buf[16];
  snprintf(connect_buf, sizeof(connect_buf), "%d", connect_timeout(o));
  HTTP_ARG(a, "--connect-timeout", NULL);
  HTTP_ARG(a, connect_buf, NULL);
  if (o->max_time_sec > 0) {
    snprintf(max_buf, sizeof(max_buf), "%d", o->max_time_sec);
    HTTP_ARG(a, "--max-time", NULL);
    HTTP_ARG(a, max_buf, NULL);
  }

  if (o->fail_on_http_error)
    HTTP_ARG(a, "--fail", NULL);
  if (o->show_error)
    HTTP_ARG(a, "--show-error", NULL);
  if (o->status_out) {
    HTTP_ARG(a, "-w", NULL);
    HTTP_ARG(a, HTTP_STATUS_FORMAT, NULL);
  }

  HTTP_ARG(a, "--data-raw", NULL);
  HTTP_ARG(a, body, NULL);
  HTTP_ARG(a, url, NULL);
  a.items[a.count] = NULL;
  return run_curl_memory(a.items, o->status_out);
}

static HttpResult http_download_file_once(const char *url, const char *dest,
                                          const HttpOpts *opts) {
  if (!url || !dest)
    return HTTP_ERR;
  if (ensure_parent_dir(dest) != 0)
    return HTTP_ERR;

  static const HttpOpts default_opts = {0};
  const HttpOpts *o = opts ? opts : &default_opts;
  if (o->header_count < 0 || o->header_count > HTTP_MAX_HEADERS)
    return HTTP_ERR;

  HttpArgv a = {{0}, 0};
  HTTP_ARG(a, "curl", HTTP_ERR);
  if (!o->progress_bar)
    HTTP_ARG(a, "-s", HTTP_ERR);
  if (!o->no_follow_redirects)
    HTTP_ARG(a, "-L", HTTP_ERR);
  if (o->progress_bar)
    HTTP_ARG(a, "-#", HTTP_ERR);

  for (int i = 0; i < o->header_count; i++) {
    if (!o->headers || !o->headers[i])
      return HTTP_ERR;
    HTTP_ARG(a, "-H", HTTP_ERR);
    HTTP_ARG(a, o->headers[i], HTTP_ERR);
  }

  char connect_buf[16];
  char max_buf[16];
  snprintf(connect_buf, sizeof(connect_buf), "%d", connect_timeout(o));
  HTTP_ARG(a, "--connect-timeout", HTTP_ERR);
  HTTP_ARG(a, connect_buf, HTTP_ERR);
  if (o->max_time_sec > 0) {
    snprintf(max_buf, sizeof(max_buf), "%d", o->max_time_sec);
    HTTP_ARG(a, "--max-time", HTTP_ERR);
    HTTP_ARG(a, max_buf, HTTP_ERR);
  }

  if (o->fail_on_http_error)
    HTTP_ARG(a, "--fail", HTTP_ERR);
  if (o->show_error)
    HTTP_ARG(a, "--show-error", HTTP_ERR);

  HTTP_ARG(a, "-o", HTTP_ERR);
  HTTP_ARG(a, dest, HTTP_ERR);
  HTTP_ARG(a, url, HTTP_ERR);
  a.items[a.count] = NULL;

  pid_t pid = fork();
  if (pid < 0)
    return HTTP_FORK_ERR;
  if (pid == 0) {
    execvp("curl", a.items);
    _exit(127);
  }

  return wait_for_download(pid, o->cancel);
}

char *http_url_encode(const char *s) {
  if (!s)
    return NULL;

  size_t len = strlen(s);
  char *out = malloc(len * 3 + 1);
  if (!out)
    return NULL;

  static const char hex[] = "0123456789ABCDEF";
  size_t j = 0;
  for (size_t i = 0; i < len; i++) {
    unsigned char c = (unsigned char)s[i];
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' ||
        c == '~') {
      out[j++] = (char)c;
    } else {
      out[j++] = '%';
      out[j++] = hex[c >> 4];
      out[j++] = hex[c & 0x0f];
    }
  }
  out[j] = '\0';
  return out;
}

// ======================== BMCLAPI 镜像 ========================
//
// 配置为 BMCLAPI 时优先请求镜像地址；镜像没有对应端点（mirror_rewrite 返回
// 0）或请求失败，再回退官方地址。账号 API、Mod 站等不在映射表里的 URL 行为
// 不变，POST 不映射（账号 / 认证接口没有镜像端点）。

char *http_get_memory(const char *url, const char *content_type,
                      const HttpOpts *opts) {
  char alt[2048];
  if (mirror_enabled() && mirror_rewrite(url, alt, sizeof(alt))) {
    char *body = http_get_memory_once(alt, content_type, opts);
    // 连接失败时 curl 也会返回空串（不是 NULL），空响应同样回退官方
    if (body != NULL && body[0] != '\0')
      return body;
    free(body);
  }
  return http_get_memory_once(url, content_type, opts);
}

char *http_post_memory(const char *url, const char *body,
                       const char *content_type, const HttpOpts *opts) {
  // POST 不映射镜像：账号 / 认证类接口没有镜像端点
  return http_post_memory_once(url, body, content_type, opts);
}

HttpResult http_download_file(const char *url, const char *dest,
                              const HttpOpts *opts) {
  char alt[2048];
  if (mirror_enabled() && mirror_rewrite(url, alt, sizeof(alt))) {
    HttpResult r = http_download_file_once(alt, dest, opts);
    if (r == HTTP_OK || r == HTTP_CANCELED)
      return r; // 成功或用户取消：不再回退官方
  }
  return http_download_file_once(url, dest, opts);
}
