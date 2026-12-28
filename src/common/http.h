#ifndef COMMON_HTTP_H
#define COMMON_HTTP_H

#include <signal.h>

typedef enum {
  HTTP_OK = 0,
  HTTP_ERR = -1,
  HTTP_CANCELED = -2,
} HttpResult;

typedef struct {
  const char *const *headers;    // 完整 header 行，如 "Authorization: ..."
  int header_count;
  int max_time_sec;              // 0 = 不设置总超时
  int connect_timeout_sec;       // 0 = 用默认 15s（见 http.c）
  int fail_on_http_error;        // 1 = HTTP >= 400 返回错误
  int no_follow_redirects;       // 1 = 不跟随重定向
  volatile sig_atomic_t *cancel; // 非 NULL 时进度回调与写回调检查取消
  // 仅内存请求用：非 NULL 时写入 HTTP 状态码，0 表示网络层失败（DNS/超时/连不上）
  int *status_out;
} HttpOpts;

char *http_get_memory(const char *url, const char *content_type,
                     const HttpOpts *opts);
char *http_post_memory(const char *url, const char *body,
                       const char *content_type, const HttpOpts *opts);
HttpResult http_download_file(const char *url, const char *dest,
                             const HttpOpts *opts);
char *http_url_encode(const char *s);

#endif
