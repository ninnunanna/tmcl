#define _GNU_SOURCE

#include "common/http.h"

#include <curl/curl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common/file.h"
#include "common/mirror.h"

#define HTTP_MAX_HEADERS 24
#define HTTP_MAX_REDIRS 50
#define HTTP_MEM_INITIAL_CAP 4096

// 调用方没指定时用的连接超时。DNS 被污染或主机不可达时，curl 默认会等很久
// （IPv6 连接超时默认 300s），表现为界面卡死；这里兜底 15s。
#define HTTP_DEFAULT_CONNECT_TIMEOUT 15

typedef struct {
  char *data;
  size_t len;
  size_t cap;
} MemBuf;

typedef struct {
  FILE *fp;
  const volatile sig_atomic_t *cancel;
} FileSink;

static pthread_once_t g_init_once = PTHREAD_ONCE_INIT;
static int g_init_ok = 0;
static pthread_key_t g_handle_key;
static int g_key_ok = 0;
static pthread_mutex_t g_share_locks[CURL_LOCK_DATA_LAST];
static CURLSH *g_share = NULL;

// 线程内句柄复用可以保留连接、DNS 与 TLS 会话缓存，省掉每次请求的重新建连
// 和握手。g_share 再让进程内各线程共享 DNS 与 TLS session；连接缓存仍归
// 各自的 easy handle。以后如果并行下载的线程数成为瓶颈，批量下载可以改用
// libcurl multi（方案 B）进一步合并连接与事件循环。

static void share_lock_cb(CURL *handle, curl_lock_data data,
                          curl_lock_access access, void *userptr) {
  (void)handle;
  (void)access;
  (void)userptr;
  if (data >= 0 && data < CURL_LOCK_DATA_LAST)
    pthread_mutex_lock(&g_share_locks[data]);
}

static void share_unlock_cb(CURL *handle, curl_lock_data data,
                            void *userptr) {
  (void)handle;
  (void)userptr;
  if (data >= 0 && data < CURL_LOCK_DATA_LAST)
    pthread_mutex_unlock(&g_share_locks[data]);
}

static void init_share(void) {
  for (int i = 0; i < CURL_LOCK_DATA_LAST; i++) {
    if (pthread_mutex_init(&g_share_locks[i], NULL) != 0) {
      for (int j = 0; j < i; j++)
        pthread_mutex_destroy(&g_share_locks[j]);
      return;
    }
  }
  CURLSH *share = curl_share_init();
  if (!share)
    return;
  if (curl_share_setopt(share, CURLSHOPT_LOCKFUNC, share_lock_cb) !=
          CURLSHE_OK ||
      curl_share_setopt(share, CURLSHOPT_UNLOCKFUNC, share_unlock_cb) !=
          CURLSHE_OK ||
      curl_share_setopt(share, CURLSHOPT_SHARE, CURL_LOCK_DATA_DNS) !=
          CURLSHE_OK ||
      curl_share_setopt(share, CURLSHOPT_SHARE,
                        CURL_LOCK_DATA_SSL_SESSION) != CURLSHE_OK) {
    curl_share_cleanup(share);
    return;
  }
  g_share = share;
}

static void handle_destructor(void *ptr) {
  if (ptr)
    curl_easy_cleanup((CURL *)ptr);
}

static void global_init_once(void) {
  if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK)
    return;
  if (pthread_key_create(&g_handle_key, handle_destructor) == 0) {
    g_key_ok = 1;
    g_init_ok = 1;
    init_share();
  }
}

static int curl_init(void) {
  pthread_once(&g_init_once, global_init_once);
  return g_init_ok;
}

static CURL *thread_handle(void) {
  if (!g_key_ok)
    return NULL;
  CURL *handle = pthread_getspecific(g_handle_key);
  if (!handle) {
    handle = curl_easy_init();
    if (!handle)
      return NULL;
    if (pthread_setspecific(g_handle_key, handle) != 0) {
      curl_easy_cleanup(handle);
      return NULL;
    }
  }
  curl_easy_reset(handle);
  return handle;
}

// 有效连接超时：调用方给了正数就用它，否则用默认值。
static int connect_timeout(const HttpOpts *o) {
  return o->connect_timeout_sec > 0 ? o->connect_timeout_sec
                                    : HTTP_DEFAULT_CONNECT_TIMEOUT;
}

static int xferinfo_cb(void *clientp, curl_off_t dltotal, curl_off_t dlnow,
                       curl_off_t ultotal, curl_off_t ulnow) {
  (void)dltotal;
  (void)dlnow;
  (void)ultotal;
  (void)ulnow;
  const volatile sig_atomic_t *cancel = clientp;
  return (cancel && *cancel) ? 1 : 0;
}

static size_t mem_write_cb(char *ptr, size_t size, size_t nmemb,
                           void *userdata) {
  MemBuf *buf = userdata;
  if (size != 0 && nmemb > (size_t)-1 / size)
    return 0;
  size_t bytes = size * nmemb;
  if (bytes > (size_t)-1 - buf->len - 1)
    return 0;
  size_t need = buf->len + bytes + 1;
  if (need > buf->cap) {
    size_t new_cap = buf->cap ? buf->cap : HTTP_MEM_INITIAL_CAP;
    while (new_cap < need) {
      if (new_cap > (size_t)-1 / 2) {
        new_cap = need;
        break;
      }
      new_cap *= 2;
    }
    char *new_data = realloc(buf->data, new_cap);
    if (!new_data)
      return 0;
    buf->data = new_data;
    buf->cap = new_cap;
  }
  memcpy(buf->data + buf->len, ptr, bytes);
  buf->len += bytes;
  buf->data[buf->len] = '\0';
  return bytes;
}

static size_t file_write_cb(char *ptr, size_t size, size_t nmemb,
                            void *userdata) {
  FileSink *sink = userdata;
  if (sink->cancel && *sink->cancel)
    return 0;
  if (size != 0 && nmemb > (size_t)-1 / size)
    return 0;
  size_t bytes = size * nmemb;
  return fwrite(ptr, 1, bytes, sink->fp);
}

// 拼 "Content-Type: ..." 与用户 header；返回 0 成功，-1 表示无效或分配失败。
static int build_headers(const char *content_type, const HttpOpts *o,
                         struct curl_slist **out) {
  *out = NULL;
  if (o->header_count < 0 || o->header_count > HTTP_MAX_HEADERS)
    return -1;
  if (o->header_count > 0 && !o->headers)
    return -1;

  struct curl_slist *list = NULL;
  if (content_type) {
    char line[512];
    int n = snprintf(line, sizeof(line), "Content-Type: %s", content_type);
    if (n < 0 || (size_t)n >= sizeof(line))
      return -1;
    list = curl_slist_append(list, line);
    if (!list)
      return -1;
  }
  for (int i = 0; i < o->header_count; i++) {
    if (!o->headers[i]) {
      curl_slist_free_all(list);
      return -1;
    }
    struct curl_slist *next = curl_slist_append(list, o->headers[i]);
    if (!next) {
      curl_slist_free_all(list);
      return -1;
    }
    list = next;
  }
  *out = list;
  return 0;
}

static void set_common_opts(CURL *handle, const HttpOpts *o) {
  if (g_share)
    curl_easy_setopt(handle, CURLOPT_SHARE, g_share);
  curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION,
                   o->no_follow_redirects ? 0L : 1L);
  curl_easy_setopt(handle, CURLOPT_MAXREDIRS, (long)HTTP_MAX_REDIRS);
  curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT,
                   (long)connect_timeout(o));
  if (o->max_time_sec > 0)
    curl_easy_setopt(handle, CURLOPT_TIMEOUT, (long)o->max_time_sec);
  curl_easy_setopt(handle, CURLOPT_FAILONERROR,
                   o->fail_on_http_error ? 1L : 0L);
  if (o->cancel) {
    curl_easy_setopt(handle, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(handle, CURLOPT_XFERINFOFUNCTION, xferinfo_cb);
    curl_easy_setopt(handle, CURLOPT_XFERINFODATA, (void *)o->cancel);
  }
}

static int mem_buf_init(MemBuf *buf) {
  buf->data = malloc(HTTP_MEM_INITIAL_CAP);
  if (!buf->data)
    return -1;
  buf->len = 0;
  buf->cap = HTTP_MEM_INITIAL_CAP;
  buf->data[0] = '\0';
  return 0;
}

static char *memory_request(const char *url, const char *body,
                            const char *content_type, const HttpOpts *o) {
  if (!url)
    return NULL;
  if (o->status_out)
    *o->status_out = 0;
  if (!curl_init())
    return NULL;

  struct curl_slist *headers = NULL;
  if (build_headers(content_type, o, &headers) != 0)
    return NULL;

  CURL *handle = thread_handle();
  if (!handle) {
    curl_slist_free_all(headers);
    return NULL;
  }

  MemBuf buf;
  if (mem_buf_init(&buf) != 0) {
    curl_slist_free_all(headers);
    return NULL;
  }

  set_common_opts(handle, o);
  curl_easy_setopt(handle, CURLOPT_URL, url);
  curl_easy_setopt(handle, CURLOPT_ACCEPT_ENCODING, "");
  curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, mem_write_cb);
  curl_easy_setopt(handle, CURLOPT_WRITEDATA, &buf);
  curl_easy_setopt(handle, CURLOPT_HTTPHEADER, headers);
  if (body) {
    curl_easy_setopt(handle, CURLOPT_POST, 1L);
    curl_easy_setopt(handle, CURLOPT_POSTFIELDS, body);
    curl_easy_setopt(handle, CURLOPT_POSTFIELDSIZE_LARGE,
                     (curl_off_t)strlen(body));
  }

  CURLcode rc = curl_easy_perform(handle);
  long code = 0;
  if (curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &code) != CURLE_OK)
    code = 0;
  if (o->status_out)
    *o->status_out = (int)code;
  curl_easy_reset(handle);
  curl_slist_free_all(headers);

  if (rc != CURLE_OK) {
    free(buf.data);
    return NULL;
  }
  return buf.data;
}

static char *http_get_memory_once(const char *url, const char *content_type,
                                  const HttpOpts *opts) {
  static const HttpOpts default_opts = {0};
  return memory_request(url, NULL, content_type,
                        opts ? opts : &default_opts);
}

static char *http_post_memory_once(const char *url, const char *body,
                                   const char *content_type,
                                   const HttpOpts *opts) {
  static const HttpOpts default_opts = {0};
  if (!url || !body)
    return NULL;
  return memory_request(url, body, content_type,
                        opts ? opts : &default_opts);
}

static HttpResult http_download_file_once(const char *url, const char *dest,
                                          const HttpOpts *opts) {
  static const HttpOpts default_opts = {0};
  const HttpOpts *o = opts ? opts : &default_opts;
  if (!url || !dest)
    return HTTP_ERR;
  if (ensure_parent_dir(dest) != 0)
    return HTTP_ERR;
  if (!curl_init())
    return HTTP_ERR;
  if (o->header_count < 0 || o->header_count > HTTP_MAX_HEADERS)
    return HTTP_ERR;
  if (o->header_count > 0 && !o->headers)
    return HTTP_ERR;
  if (o->cancel && *o->cancel)
    return HTTP_CANCELED;

  struct curl_slist *headers = NULL;
  if (build_headers(NULL, o, &headers) != 0)
    return HTTP_ERR;

  FILE *fp = fopen(dest, "wb");
  if (!fp) {
    curl_slist_free_all(headers);
    return HTTP_ERR;
  }

  FileSink sink = {fp, o->cancel};
  CURL *handle = thread_handle();
  if (!handle) {
    fclose(fp);
    remove(dest);
    curl_slist_free_all(headers);
    return HTTP_ERR;
  }

  set_common_opts(handle, o);
  curl_easy_setopt(handle, CURLOPT_URL, url);
  curl_easy_setopt(handle, CURLOPT_BUFFERSIZE, 65536L);
  curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, file_write_cb);
  curl_easy_setopt(handle, CURLOPT_WRITEDATA, &sink);
  curl_easy_setopt(handle, CURLOPT_HTTPHEADER, headers);

  CURLcode rc = curl_easy_perform(handle);
  curl_easy_reset(handle);
  int close_rc = fclose(fp);
  curl_slist_free_all(headers);

  if (rc != CURLE_OK || close_rc != 0) {
    remove(dest);
    return (o->cancel && *o->cancel) ? HTTP_CANCELED : HTTP_ERR;
  }
  return HTTP_OK;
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
// 配置为 BMCLAPI 时，命中 mirror_rewrite() 的 URL 只请求镜像地址：镜像失败
// 就按失败返回，不再回退官方。镜像没有对应端点（mirror_rewrite 返回 0）的
// URL 仍直连官方；账号 API、Mod 站等不在映射表里，POST 也不映射（账号 / 认证
// 接口没有镜像端点）。

char *http_get_memory(const char *url, const char *content_type,
                      const HttpOpts *opts) {
  char alt[2048];
  if (mirror_enabled() && mirror_rewrite(url, alt, sizeof(alt)))
    return http_get_memory_once(alt, content_type, opts);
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
  if (mirror_enabled() && mirror_rewrite(url, alt, sizeof(alt)))
    return http_download_file_once(alt, dest, opts);
  return http_download_file_once(url, dest, opts);
}
