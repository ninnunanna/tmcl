// account.c — 账户管理
#include "account.h"
#include "common/file.h"
#include "common/http.h"
#include "common/json.h"
#include <cjson/cJSON.h>
#include <langinfo.h>
#include <ncurses.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

// ------函数声明------
void no_microsoft(void);
// Yggdrasil 刷新/选角色（定义在文件后半部分，登录流程里也要用）
static cJSON *ygg_refresh_req(const char *server, const char *access_token,
                              const char *client_token, const char *uuid,
                              const char *name, int mode, int *status_out);
static int ygg_take_token(cJSON *j, char *token_out, size_t token_sz,
                          char *client_token_out, size_t ct_sz);

/* ── Microsoft OAuth constants ── */
#define MICROSOFT_CLIENT_ID "00000000402b5328"
#define MS_DEVICECODE_URL "https://login.live.com/oauth20_connect.srf"
#define MS_TOKEN_URL "https://login.live.com/oauth20_token.srf"
#define MS_ENTITLEMENTS_URL                                                    \
  "https://api.minecraftservices.com/entitlements/mcstore"
// Minecraft 官方 Java 版在 live.com 旧端点上使用的 scope（MinecraftAuth 同款）
#define MS_SCOPE "service::user.auth.xboxlive.com::MBI_SSL"

// ======================== HTTP 辅助 ========================
// 统一走 common/http：POST/GET 返回响应体（动态分配，调用者 free）。
// 保留旧辅助函数的语义：空响应返回 NULL（Yggdrasil validate 的 204 走
// 刷新分支），非空错误 JSON 原样返回给调用方解析。
// status_out 非 NULL 时写入 HTTP 状态码：0 = 网络层失败（DNS/连不上/超时）。
// 网络错误、429 与 5xx 会重试（认证接口抖动很常见），401/403/404 直接返回。
// 超时：连接 10s、整请求 30s，避免认证界面上永久卡死。
static char *account_http_fetch(const char *url, const char *post_data,
                                const char *auth_header,
                                const char *content_type, int *status_out) {
  const char *headers[1] = {0};
  HttpOpts opts = {0};
  int status = 0;
  opts.status_out = &status;
  opts.max_time_sec = 30;
  opts.connect_timeout_sec = 10;
  if (auth_header) {
    headers[0] = auth_header;
    opts.headers = headers;
    opts.header_count = 1;
  }

  char *body = NULL;
  for (int attempt = 0; attempt < 3; attempt++) {
    if (attempt > 0)
      sleep(attempt); // 重试前等 1s、2s
    body = post_data ? http_post_memory(url, post_data, content_type, &opts)
                     : http_get_memory(url, content_type, &opts);
    // 0 = 没拿到响应；429/5xx = 服务端忙，这两种值得重试
    if (status != 0 && status != 429 && status < 500)
      break;
    free(body);
    body = NULL;
  }

  if (status_out)
    *status_out = status;
  if (body && body[0] == '\0') {
    free(body);
    return NULL;
  }
  return body;
}

// 状态码 → 简短可读文本，用于界面提示
static const char *http_status_text(int status, char *buf, size_t size) {
  if (status == 0)
    snprintf(buf, size, "network error");
  else
    snprintf(buf, size, "HTTP %d", status);
  return buf;
}

// ======================== 离线 UUID 生成 (UUID v3) ========================
// 使用系统 md5sum 计算标准 Minecraft 离线 UUID：
// UUID.nameUUIDFromBytes(("OfflinePlayer:" + username).getBytes("UTF-8"))
static void offline_uuid(const char *username, char *out, size_t size) {
  char cmd[320];
  snprintf(cmd, sizeof(cmd), "echo -n 'OfflinePlayer:%s' | md5sum", username);
  FILE *p = popen(cmd, "r");
  if (!p) {
    snprintf(out, size, "00000000-0000-0000-0000-000000000000");
    return;
  }
  char hash[33] = {0};
  fgets(hash, sizeof(hash), p);
  pclose(p);

  // md5sum 输出 32 字符 MD5 hex + 空格
  if (strlen(hash) < 32) {
    snprintf(out, size, "00000000-0000-0000-0000-000000000000");
    return;
  }

  // 解析为 16 字节，设置 UUID v3 version + variant bits
  unsigned char h[16];
  for (int i = 0; i < 16; i++) {
    unsigned int b;
    sscanf(hash + i * 2, "%02x", &b);
    h[i] = (unsigned char)b;
  }
  h[6] = (h[6] & 0x0f) | 0x30; // version 3
  h[8] = (h[8] & 0x3f) | 0x80; // variant

  snprintf(
      out, size,
      "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
      h[0], h[1], h[2], h[3], h[4], h[5], h[6], h[7], h[8], h[9], h[10], h[11],
      h[12], h[13], h[14], h[15]);
}

// 从保存的 JSON 中提取字段
static char *js_get_str(cJSON *j, const char *key) {
  cJSON *v = cJSON_GetObjectItem(j, key);
  return (v && cJSON_IsString(v)) ? strdup(v->valuestring) : NULL;
}

// Step 3: Xbox Live 认证
static char *ms_xbox_auth(const char *ms_token, int *status_out) {
  char *post = NULL;
  if (asprintf(
          &post,
          "{\"Properties\":{\"AuthMethod\":\"RPS\",\"SiteName\":\"user.auth."
          "xboxlive.com\","
          "\"RpsTicket\":\"d=%s\"},\"RelyingParty\":\"http://"
          "auth.xboxlive.com\","
          "\"TokenType\":\"JWT\"}",
          ms_token) < 0)
    post = NULL;
  if (!post)
    return NULL;
  int status = 0;
  char *resp =
      account_http_fetch("https://user.auth.xboxlive.com/user/authenticate",
                         post, NULL, "application/json", &status);
  free(post);
  if (status_out)
    *status_out = status;
  if (!resp)
    return NULL;
  cJSON *j = cJSON_Parse(resp);
  free(resp);
  if (!j)
    return NULL;
  char *token = js_get_str(j, "Token");
  cJSON_Delete(j);
  return token;
}

// Step 4: XSTS 认证 → 返回 {token, uhs} JSON
// XSTS 的业务失败（封禁 / 无 Xbox 账号 / 儿童账号）走 401 + {"XErr":...}，
// 所以先解析 XErr，再决定是否取 Token，否则调用方永远看不到具体原因。
static char *ms_xsts_auth(const char *xbox_token, int *status_out,
                          long *xerr_out) {
  if (xerr_out)
    *xerr_out = 0;
  char *post = NULL;
  asprintf(&post,
           "{\"Properties\":{\"SandboxId\":\"RETAIL\",\"UserTokens\":[\"%s\"]},"
           "\"RelyingParty\":\"rp://api.minecraftservices.com/\","
           "\"TokenType\":\"JWT\"}",
           xbox_token);
  if (!post)
    return NULL;
  int status = 0;
  char *resp =
      account_http_fetch("https://xsts.auth.xboxlive.com/xsts/authorize", post,
                         NULL, "application/json", &status);
  free(post);
  if (status_out)
    *status_out = status;
  if (!resp)
    return NULL;
  cJSON *j = cJSON_Parse(resp);
  free(resp);
  if (!j)
    return NULL;
  cJSON *xerr = cJSON_GetObjectItem(j, "XErr");
  if (xerr && xerr_out)
    *xerr_out = (long)xerr->valuedouble;
  cJSON *token = cJSON_GetObjectItem(j, "Token");
  cJSON *dc = cJSON_GetObjectItem(j, "DisplayClaims");
  char *result = NULL;
  if (!xerr && status == 200 && token && dc) {
    cJSON *xui_arr = cJSON_GetObjectItem(dc, "xui");
    cJSON *xui0 = cJSON_GetArrayItem(xui_arr, 0);
    cJSON *uhs = xui0 ? cJSON_GetObjectItem(xui0, "uhs") : NULL;
    if (uhs && cJSON_IsString(uhs)) {
      cJSON *save = cJSON_CreateObject();
      cJSON_AddStringToObject(save, "token", token->valuestring);
      cJSON_AddStringToObject(save, "uhs", uhs->valuestring);
      result = cJSON_PrintUnformatted(save);
      cJSON_Delete(save);
    }
  }
  cJSON_Delete(j);
  return result;
}

// Step 5: XSTS → Minecraft token
static char *ms_mc_login(const char *xsts_json, int *status_out) {
  cJSON *xj = cJSON_Parse(xsts_json);
  if (!xj)
    return NULL;
  char *xsts = js_get_str(xj, "token");
  char *uhs = js_get_str(xj, "uhs");
  cJSON_Delete(xj);
  if (!xsts || !uhs) {
    free(xsts);
    free(uhs);
    return NULL;
  }

  char *post = NULL;
  asprintf(&post, "{\"identityToken\":\"XBL3.0 x=%s;%s\"}", uhs, xsts);
  free(xsts);
  free(uhs);
  if (!post)
    return NULL;

  int status = 0;
  char *resp = account_http_fetch(
      "https://api.minecraftservices.com/authentication/login_with_xbox", post,
      NULL, "application/json", &status);
  free(post);
  if (status_out)
    *status_out = status;
  if (!resp)
    return NULL;
  cJSON *j = cJSON_Parse(resp);
  free(resp);
  if (!j)
    return NULL;
  char *token = js_get_str(j, "access_token");
  cJSON_Delete(j);
  return token;
}

// Step 6: 获取 Minecraft Profile
// 返回 1 = 取到档案，0 = 服务端确实没有档案（404），-1 =
// 其它失败（网络/401/5xx）。 404 是「账号还没有 Java
// 档案」的正常业务状态，不能和网络故障混为一谈。
static int ms_profile(const char *mc_token, char *uuid_out, size_t uuid_sz,
                      char *name_out, size_t name_sz, int *status_out) {
  int status = 0;
  char *ah = NULL;
  asprintf(&ah, "Authorization: Bearer %s", mc_token);
  if (!ah) {
    if (status_out)
      *status_out = 0;
    return -1;
  }
  char *resp =
      account_http_fetch("https://api.minecraftservices.com/minecraft/profile",
                         NULL, ah, "application/json", &status);
  free(ah);
  if (status_out)
    *status_out = status;
  cJSON *j = resp ? cJSON_Parse(resp) : NULL;
  free(resp);
  int ok = 0;
  if (j) {
    cJSON *id = cJSON_GetObjectItem(j, "id");
    cJSON *name = cJSON_GetObjectItem(j, "name");
    if (id && name && cJSON_IsString(id) && cJSON_IsString(name)) {
      strncpy(uuid_out, id->valuestring, uuid_sz - 1);
      uuid_out[uuid_sz - 1] = '\0';
      strncpy(name_out, name->valuestring, name_sz - 1);
      name_out[name_sz - 1] = '\0';
      ok = 1;
    }
    cJSON_Delete(j);
  }
  if (ok)
    return 1;
  return status == 404 ? 0 : -1;
}

/* ── Microsoft 登录错误页 ── */
typedef struct {
  char hint[512];  // 可操作提示
  char code[128];  // Microsoft 返回的 error
  char desc[1024]; // Microsoft 返回的 error_description
} MsLoginError;

static void ms_error_set(MsLoginError *err, const char *hint) {
  memset(err, 0, sizeof(*err));
  if (hint)
    snprintf(err->hint, sizeof(err->hint), "%s", hint);
}

static void ms_copy_json_string(cJSON *j, const char *key, char *out,
                                size_t size) {
  if (!out || size == 0)
    return;
  out[0] = '\0';
  cJSON *v = cJSON_GetObjectItem(j, key);
  if (v && cJSON_IsString(v) && v->valuestring)
    snprintf(out, size, "%s", v->valuestring);
}

// 在 max_y 之前按终端宽度折行显示，超出行数的内容直接截断
static void ms_print_wrapped(int *yp, int x, int width, int max_y,
                             const char *text) {
  if (!text || !*text || width < 1)
    return;
  const char *p = text;
  int y = *yp;
  while (*p && y <= max_y) {
    while (*p == '\n' || *p == '\r' || *p == ' ' || *p == '\t')
      p++;
    if (!*p)
      break;
    int remaining = (int)strlen(p);
    int n = remaining < width ? remaining : width;
    if (n < remaining) {
      // 尽量在空格处断行，避免把单词拆得太过分
      int cut = n;
      while (cut > 0 && p[cut] != ' ' && p[cut] != '\n' && p[cut] != '\r')
        cut--;
      if (cut > width / 2)
        n = cut;
    }
    mvaddnstr(y, x, p, n);
    p += n;
    y++;
  }
  *yp = y;
}

static void ms_show_login_error(const MsLoginError *err) {
  int row, col;
  getmaxyx(stdscr, row, col);
  clear();
  nodelay(stdscr, FALSE);
  if (row < 8 || col < 20) {
    mvprintw(0, 0, "Microsoft Login");
    if (row > 1)
      mvprintw(1, 0, "%s", err->hint[0] ? err->hint : "Login failed.");
    mvprintw(row > 2 ? row - 2 : 0, 0, "Press any key to return...");
    refresh();
    getch();
    clear();
    return;
  }

  int width = col - 8;
  int max_y = row - 4;
  int y = 2;
  mvprintw(y, 4, "Microsoft Login");
  y += 2;
  ms_print_wrapped(&y, 4, width, max_y,
                   err->hint[0] ? err->hint : "Login failed.");
  if (err->code[0]) {
    if (y <= max_y)
      mvprintw(y, 4, "Error: %s", err->code);
    y++;
  }
  if (err->desc[0]) {
    y++;
    ms_print_wrapped(&y, 4, width, max_y, err->desc);
  }
  mvprintw(row - 3, 2, "Press any key to return...");
  refresh();
  getch();
  clear();
}

static const char *ms_error_hint_for_code(const char *code) {
  if (!code || !*code)
    return NULL;
  if (strcmp(code, "expired_token") == 0)
    return "The device code expired. Please start the login again.";
  if (strcmp(code, "authorization_declined") == 0 ||
      strcmp(code, "access_denied") == 0)
    return "You declined the authorization request.";
  if (strcmp(code, "bad_verification_code") == 0)
    return "The code you entered was not recognized. Please start again and "
           "enter the new code carefully.";
  if (strcmp(code, "invalid_grant") == 0)
    return "The authorization is no longer valid. Please start the login "
           "again.";
  return NULL;
}

/* ── Microsoft Device Code 请求 ── */
static char *ms_device_code_req(char **user_code_out, char **verify_uri_out,
                                int *interval_out, int *expires_out,
                                int *status_out, char *err_out, size_t err_sz,
                                char *desc_out, size_t desc_sz) {
  if (err_out && err_sz)
    err_out[0] = '\0';
  if (desc_out && desc_sz)
    desc_out[0] = '\0';
  char *post = NULL;
  asprintf(&post, "client_id=%s&scope=%s&response_type=device_code",
           MICROSOFT_CLIENT_ID, MS_SCOPE);
  if (!post)
    return NULL;
  int status = 0;
  char *resp = account_http_fetch(MS_DEVICECODE_URL, post, NULL,
                                  "application/x-www-form-urlencoded", &status);
  free(post);
  if (status_out)
    *status_out = status;
  if (!resp)
    return NULL;

  cJSON *j = cJSON_Parse(resp);
  free(resp);
  if (!j)
    return NULL;

  ms_copy_json_string(j, "error", err_out, err_sz);
  ms_copy_json_string(j, "error_description", desc_out, desc_sz);

  cJSON *dc = cJSON_GetObjectItem(j, "device_code");
  cJSON *uc = cJSON_GetObjectItem(j, "user_code");
  cJSON *vu = cJSON_GetObjectItem(j, "verification_uri");
  cJSON *it = cJSON_GetObjectItem(j, "interval");
  cJSON *ex = cJSON_GetObjectItem(j, "expires_in");

  char *device_code = NULL;
  if (dc && uc && vu && it && ex && cJSON_IsString(dc) && cJSON_IsString(uc) &&
      cJSON_IsString(vu)) {
    device_code = strdup(dc->valuestring);
    *user_code_out = strdup(uc->valuestring);
    *verify_uri_out = strdup(vu->valuestring);
    *interval_out = it->valueint;
    *expires_out = ex->valueint;
  }
  cJSON_Delete(j);
  return device_code;
}

/* ── Minecraft 正版拥有权检查 ── */
// 返回 1 = 拥有 Java 版，0 = 确认不拥有，-1 = 查询失败（网络 / 非 200）
static int ms_check_ownership(const char *mc_token, int *status_out) {
  char *auth = NULL;
  asprintf(&auth, "Authorization: Bearer %s", mc_token);
  if (!auth)
    return -1;

  int status = 0;
  char *resp = account_http_fetch(MS_ENTITLEMENTS_URL, NULL, auth,
                                  "application/json", &status);
  free(auth);
  if (status_out)
    *status_out = status;
  if (status != 200) {
    free(resp);
    return -1;
  }

  cJSON *j = resp ? cJSON_Parse(resp) : NULL;
  free(resp);
  if (!j)
    return -1;

  int owns = 0;
  cJSON *items = cJSON_GetObjectItem(j, "items");
  if (items && cJSON_IsArray(items)) {
    int n = cJSON_GetArraySize(items);
    for (int i = 0; i < n; i++) {
      cJSON *item = cJSON_GetArrayItem(items, i);
      cJSON *name = cJSON_GetObjectItem(item, "name");
      if (name && cJSON_IsString(name) &&
          (strcmp(name->valuestring, "product_minecraft") == 0 ||
           strcmp(name->valuestring, "game_minecraft") == 0)) {
        owns = 1;
        break;
      }
    }
  }
  cJSON_Delete(j);
  return owns;
}

// ======================== LittleSkin / Yggdrasil 登录 ========================
#define LITTLESKIN_ROOT "https://littleskin.cn/api/yggdrasil"
#define LITTLESKIN_AUTH LITTLESKIN_ROOT "/authserver/authenticate"

// 生成随机 UUID v4 形式的 clientToken。
// Yggdrasil 规定 refresh 时必须带上 authenticate 时用的 clientToken，
// 所以这个值必须落盘；不传的话由服务端生成，客户端之后就无从得知了。
static void gen_client_token(char *out, size_t size) {
  unsigned char b[16];
  FILE *f = fopen("/dev/urandom", "rb");
  size_t n = f ? fread(b, 1, sizeof(b), f) : 0;
  if (f)
    fclose(f);
  if (n == sizeof(b)) {
    b[6] = (unsigned char)((b[6] & 0x0f) | 0x40); // version 4
    b[8] = (unsigned char)((b[8] & 0x3f) | 0x80); // variant RFC 4122
    snprintf(out, size,
             "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-"
             "%02x%02x%02x%02x%02x%02x",
             b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10],
             b[11], b[12], b[13], b[14], b[15]);
    return;
  }
  // 拿不到随机源时退化成进程级唯一值，作 clientToken 够用
  snprintf(out, size, "tmcl-%ld-%d", (long)time(NULL), (int)getpid());
}

// 执行 Yggdrasil 认证，返回 JSON 响应（调用者 cJSON_Delete）
// 请求体用 cJSON 拼：密码里可能出现引号 / 反斜杠，手写 JSON 会被破坏
static cJSON *ygg_auth(const char *server, const char *email,
                       const char *password, const char *client_token) {
  cJSON *body = cJSON_CreateObject();
  if (!body)
    return NULL;
  cJSON *agent = cJSON_AddObjectToObject(body, "agent");
  if (!agent) {
    cJSON_Delete(body);
    return NULL;
  }
  cJSON_AddStringToObject(agent, "name", "Minecraft");
  cJSON_AddNumberToObject(agent, "version", 1);
  cJSON_AddStringToObject(body, "username", email);
  cJSON_AddStringToObject(body, "password", password);
  cJSON_AddStringToObject(body, "clientToken", client_token);
  char *post = cJSON_PrintUnformatted(body);
  cJSON_Delete(body);
  if (!post)
    return NULL;
  char *resp = account_http_fetch(server, post, NULL, "application/json", NULL);
  free(post);
  if (!resp)
    return NULL;
  cJSON *j = cJSON_Parse(resp);
  free(resp);
  return j;
}

// LittleSkin / Yggdrasil 登录流程：返回 access_token + clientToken + 选中的
// profile 如果有多个 profile，让用户选择；单个则自动选择
static int ygg_login(const char *server, const char *email,
                     const char *password, char *uuid_out, size_t uuid_sz,
                     char *name_out, size_t name_sz, char *token_out,
                     size_t token_sz, char *client_token_out, size_t ct_sz,
                     char *err_out, size_t err_sz) {
  if (err_out && err_sz)
    err_out[0] = '\0';

  // clientToken 由客户端生成并随 authenticate 发出，之后 refresh 要原样回传
  char client_token[64] = {0};
  gen_client_token(client_token, sizeof(client_token));

  cJSON *j = ygg_auth(server, email, password, client_token);
  if (!j)
    return 0;

  cJSON *err = cJSON_GetObjectItem(j, "error");
  if (err) {
    cJSON_Delete(j);
    return 0; // 认证失败
  }

  cJSON *at = cJSON_GetObjectItem(j, "accessToken");
  cJSON *ap = cJSON_GetObjectItem(j, "availableProfiles");

  if (!at || !cJSON_IsString(at)) {
    cJSON_Delete(j);
    return 0;
  }

  // 单个 profile 自动选择；多个则弹出选择器
  int count = ap ? cJSON_GetArraySize(ap) : 0;
  const char *uuid = NULL, *name = NULL;

  if (count == 0) {
    cJSON_Delete(j);
    return 0;
  } else if (count == 1) {
    cJSON *p = cJSON_GetArrayItem(ap, 0);
    cJSON *pid = cJSON_GetObjectItem(p, "id");
    cJSON *pname = cJSON_GetObjectItem(p, "name");
    uuid = pid && cJSON_IsString(pid) ? pid->valuestring : NULL;
    name = pname && cJSON_IsString(pname) ? pname->valuestring : NULL;
  } else {
    // 多 profile 选择器
    clear();
    mvprintw(3, 4, "Select a character:");
    int sel = 0;
    while (1) {
      for (int i = 0; i < count; i++) {
        cJSON *p = cJSON_GetArrayItem(ap, i);
        cJSON *pn = cJSON_GetObjectItem(p, "name");
        if (i == sel)
          attron(A_REVERSE);
        mvprintw(5 + i, 6, "%s",
                 pn && cJSON_IsString(pn) ? pn->valuestring : "?");
        if (i == sel)
          attroff(A_REVERSE);
      }
      // mvprintw(7 + count, 4, "j/k: move  Enter: confirm");
      int c = getch();
      if ((c == 'j' || c == KEY_DOWN) && sel < count - 1)
        sel++;
      if ((c == 'k' || c == KEY_UP) && sel > 0)
        sel--;
      if (c == '\n')
        break;
    }
    cJSON *p = cJSON_GetArrayItem(ap, sel);
    cJSON *pid = cJSON_GetObjectItem(p, "id");
    cJSON *pname = cJSON_GetObjectItem(p, "name");
    uuid = pid && cJSON_IsString(pid) ? pid->valuestring : NULL;
    name = pname && cJSON_IsString(pname) ? pname->valuestring : NULL;
    clear();
  }

  if (!uuid || !name) {
    cJSON_Delete(j);
    return 0;
  }

  // 令牌可能没有绑定到选中的角色：LittleSkin 的 Yggdrasil Connect 令牌在
  // authenticate 里返回 selectedProfile: null。未绑定角色的令牌过不了
  // validate、也进不了服务器，这里补一次带 selectedProfile 的 refresh。
  cJSON *sp = cJSON_GetObjectItem(j, "selectedProfile");
  int bound = 0;
  if (sp && cJSON_IsObject(sp)) {
    cJSON *sid = cJSON_GetObjectItem(sp, "id");
    bound = sid && cJSON_IsString(sid) && strcmp(sid->valuestring, uuid) == 0;
  }
  char bound_token[2048] = {0};
  const char *final_token = at->valuestring;
  if (!bound) {
    for (int mode = 1; mode <= 2 && !bound_token[0]; mode++) {
      int st = 0;
      cJSON *rj = ygg_refresh_req(server, at->valuestring, client_token, uuid,
                                  name, mode, &st);
      if (!rj) {
        if (st == 0)
          break; // 网络不通，换 selectedProfile 的形式也没用
        continue;
      }
      ygg_take_token(rj, bound_token, sizeof(bound_token), client_token,
                     sizeof(client_token));
      cJSON_Delete(rj);
      if (!bound_token[0] && (st == 401 || st == 403))
        break; // 令牌本身被拒
    }
    if (bound_token[0])
      final_token = bound_token;
  }
  // 绑定失败、但服务端已经绑了别的角色：跟着服务端走，否则 uuid 和令牌对不上，
  // 联机会被 sessionserver 拒绝
  if (sp && cJSON_IsObject(sp) && !bound_token[0]) {
    cJSON *sid = cJSON_GetObjectItem(sp, "id");
    cJSON *snm = cJSON_GetObjectItem(sp, "name");
    if (sid && cJSON_IsString(sid) && sid->valuestring[0]) {
      uuid = sid->valuestring;
      if (snm && cJSON_IsString(snm) && snm->valuestring[0])
        name = snm->valuestring;
    }
  }

  // 存不下就报错，不能静默截断（截断的 token 联机时必然 401）
  if (strlen(final_token) >= token_sz) {
    if (err_out && err_sz)
      snprintf(err_out, err_sz, "Access token too long (%zu bytes).",
               strlen(final_token));
    cJSON_Delete(j);
    return 0;
  }

  strncpy(uuid_out, uuid, uuid_sz - 1);
  uuid_out[uuid_sz - 1] = '\0';
  strncpy(name_out, name, name_sz - 1);
  name_out[name_sz - 1] = '\0';
  strncpy(token_out, final_token, token_sz - 1);
  token_out[token_sz - 1] = '\0';

  // clientToken：绑定成功时用（可能被轮换的）本地值，否则用服务端回传值
  cJSON *ct = cJSON_GetObjectItem(j, "clientToken");
  const char *ct_val = client_token;
  if (!bound_token[0] && ct && cJSON_IsString(ct) && ct->valuestring[0])
    ct_val = ct->valuestring;
  if (client_token_out && ct_sz > 0) {
    strncpy(client_token_out, ct_val, ct_sz - 1);
    client_token_out[ct_sz - 1] = '\0';
  }
  cJSON_Delete(j);
  return 1;
}

// ---- Token 刷新（启动前调用，失败则保留旧 token）----

/* ── Microsoft 完整登录流程 ── */
static int ms_full_login(char *name_out, size_t name_sz, char *uuid_out,
                         size_t uuid_sz, char *mc_token_out, size_t mt_sz,
                         char *refresh_token_out, size_t rt_sz) {
  int row, col;
  getmaxyx(stdscr, row, col);
  (void)col; // row 用于底部提示行定位，col 未使用

  clear();
  mvprintw(2, 3, "Microsoft Login");
  mvprintw(4, 3, "Requesting device code...");
  refresh();

  char *user_code = NULL, *verify_uri = NULL, *device_code = NULL;
  char *access_token = NULL, *refresh_token = NULL;
  char *xbl_token = NULL, *xsts_json = NULL, *mc_token = NULL;
  int interval = 5, expires = 900;
  int status = 0;
  char sbuf[32];
  char dev_err[128] = {0}, dev_desc[1024] = {0};
  MsLoginError err = {0};
  int ok = 0;

  device_code =
      ms_device_code_req(&user_code, &verify_uri, &interval, &expires, &status,
                         dev_err, sizeof(dev_err), dev_desc, sizeof(dev_desc));
  if (!device_code) {
    snprintf(err.hint, sizeof(err.hint), "Cannot request device code (%s).",
             http_status_text(status, sbuf, sizeof(sbuf)));
    snprintf(err.code, sizeof(err.code), "%s", dev_err);
    snprintf(err.desc, sizeof(err.desc), "%s", dev_desc);
    goto cleanup;
  }

  clear();
  mvprintw(2, 3, "Microsoft Login");
  mvprintw(4, 3, "Please open:  %s", verify_uri ? verify_uri : "");
  mvprintw(5, 3, "Enter code:   %s", user_code ? user_code : "");
  mvprintw(8, 3, "Press q to cancel");
  refresh();

  nodelay(stdscr, TRUE);
  int poll_elapsed = 0, poll_attempts = 0;
  int next_poll = interval;

  while (poll_elapsed < expires) {
    int c = getch();
    if (c == 'q' || c == 'Q') {
      nodelay(stdscr, FALSE);
      ms_error_set(&err, "Login cancelled.");
      goto cleanup;
    }

    sleep(1);
    poll_elapsed++;

    if (poll_elapsed < next_poll)
      continue;

    char *post = NULL;
    if (asprintf(&post, "grant_type=device_code&client_id=%s&device_code=%s",
                 MICROSOFT_CLIENT_ID, device_code) < 0)
      post = NULL;
    if (!post) {
      nodelay(stdscr, FALSE);
      ms_error_set(&err, "Cannot build token request.");
      goto cleanup;
    }

    char *resp = account_http_fetch(MS_TOKEN_URL, post, NULL,
                                    "application/x-www-form-urlencoded", NULL);
    free(post);
    poll_attempts++;
    next_poll = poll_elapsed + interval;

    if (!resp) {
      move(row - 3, 0);
      clrtoeol();
      mvprintw(row - 3, 3, "Checking... [%d attempts, %ds elapsed]",
               poll_attempts, poll_elapsed);
      refresh();
      continue;
    }

    cJSON *j = cJSON_Parse(resp);
    free(resp);
    if (!j)
      continue;

    cJSON *at = cJSON_GetObjectItem(j, "access_token");
    cJSON *rt = cJSON_GetObjectItem(j, "refresh_token");

    if (at && cJSON_IsString(at) && at->valuestring) {
      access_token = strdup(at->valuestring);
      if (rt && cJSON_IsString(rt) && rt->valuestring)
        refresh_token = strdup(rt->valuestring);
      cJSON_Delete(j);
      break;
    }

    char ecl[128] = {0}, edesc[1024] = {0};
    ms_copy_json_string(j, "error", ecl, sizeof(ecl));
    ms_copy_json_string(j, "error_description", edesc, sizeof(edesc));
    cJSON_Delete(j);

    if (strcmp(ecl, "authorization_pending") == 0) {
      move(row - 3, 0);
      clrtoeol();
      mvprintw(row - 3, 3, "Checking... [%d attempts, %ds elapsed]",
               poll_attempts, poll_elapsed);
      refresh();
      continue;
    }
    if (strcmp(ecl, "slow_down") == 0) {
      interval += 5;
      next_poll = poll_elapsed + interval;
      move(row - 3, 0);
      clrtoeol();
      mvprintw(row - 3, 3, "Slow down requested; retrying in %ds...", interval);
      refresh();
      continue;
    }

    // 错误全屏显示。
    const char *hint = ms_error_hint_for_code(ecl);
    if (hint)
      snprintf(err.hint, sizeof(err.hint), "%s", hint);
    else if (ecl[0])
      snprintf(err.hint, sizeof(err.hint), "Authorization failed: %s.", ecl);
    else
      snprintf(err.hint, sizeof(err.hint),
               "Authorization failed: unexpected response.");
    snprintf(err.code, sizeof(err.code), "%s", ecl);
    snprintf(err.desc, sizeof(err.desc), "%s", edesc);
    nodelay(stdscr, FALSE);
    goto cleanup;
  }

  nodelay(stdscr, FALSE);

  if (!access_token) {
    ms_error_set(&err, "Authorization timed out.");
    goto cleanup;
  }

  move(row - 3, 0);
  clrtoeol();
  mvprintw(row - 3, 3, "Approved. Authenticating with Xbox Live...");
  refresh();

  xbl_token = ms_xbox_auth(access_token, &status);
  if (!xbl_token) {
    snprintf(err.hint, sizeof(err.hint), "Xbox Live login failed (%s).",
             http_status_text(status, sbuf, sizeof(sbuf)));
    goto cleanup;
  }

  move(row - 3, 0);
  clrtoeol();
  mvprintw(row - 3, 3, "Approved. Authenticating with XSTS...");
  refresh();

  long xerr = 0;
  xsts_json = ms_xsts_auth(xbl_token, &status, &xerr);
  free(xbl_token);
  xbl_token = NULL;
  if (!xsts_json) {
    if (xerr) {
      const char *msg = "Unknown Xbox error.";
      if (xerr == 2148916227)
        msg = "Account is banned from Xbox.";
      else if (xerr == 2148916233)
        msg = "No Xbox account.";
      else if (xerr == 2148916238)
        msg = "Child account needs parental consent.";
      snprintf(err.hint, sizeof(err.hint), "%s (XErr: %ld)", msg, xerr);
    } else {
      snprintf(err.hint, sizeof(err.hint), "XSTS authorization failed (%s).",
               http_status_text(status, sbuf, sizeof(sbuf)));
    }
    goto cleanup;
  }

  move(row - 3, 0);
  clrtoeol();
  mvprintw(row - 3, 3, "Approved. Authenticating with Minecraft...");
  refresh();

  mc_token = ms_mc_login(xsts_json, &status);
  free(xsts_json);
  xsts_json = NULL;
  if (!mc_token) {
    snprintf(err.hint, sizeof(err.hint), "Minecraft login failed (%s).",
             http_status_text(status, sbuf, sizeof(sbuf)));
    goto cleanup;
  }

  move(row - 3, 0);
  clrtoeol();
  mvprintw(row - 3, 3, "Approved. Checking game license...");
  refresh();

  int owns = ms_check_ownership(mc_token, &status);
  if (owns < 0) {
    snprintf(err.hint, sizeof(err.hint), "Cannot check game license (%s).",
             http_status_text(status, sbuf, sizeof(sbuf)));
    goto cleanup;
  }
  if (!owns) {
    ms_error_set(&err, "This Microsoft account does not own Minecraft Java "
                       "Edition.");
    goto cleanup;
  }

  move(row - 3, 0);
  clrtoeol();
  mvprintw(row - 3, 3, "Approved. Loading profile...");
  refresh();

  char ms_uuid[64] = {0}, ms_name[32] = {0};
  int prof = ms_profile(mc_token, ms_uuid, sizeof(ms_uuid), ms_name,
                        sizeof(ms_name), &status);
  if (prof != 1) {
    if (prof == 0) {
      // 拥有授权但没建档案：这是账号侧状态，不要报成网络错误
      ms_error_set(&err,
                   "This account owns Java Edition but has no Java profile "
                   "yet. Start Java Edition once in the official launcher to "
                   "create it.");
    } else if (status == 401) {
      ms_error_set(&err, "Minecraft session expired (HTTP 401). Please log in "
                         "again.");
    } else {
      snprintf(err.hint, sizeof(err.hint),
               "Cannot load Minecraft profile (%s).",
               http_status_text(status, sbuf, sizeof(sbuf)));
    }
    goto cleanup;
  }

  // MC access token 是约 1078 字节的 JWT，存不下就必须报错，不能静默截断
  if (strlen(mc_token) >= mt_sz) {
    snprintf(err.hint, sizeof(err.hint),
             "Minecraft token too long to store (%zu bytes).",
             strlen(mc_token));
    goto cleanup;
  }
  strncpy(name_out, ms_name, name_sz - 1);
  name_out[name_sz - 1] = '\0';
  strncpy(uuid_out, ms_uuid, uuid_sz - 1);
  uuid_out[uuid_sz - 1] = '\0';
  strncpy(mc_token_out, mc_token, mt_sz - 1);
  mc_token_out[mt_sz - 1] = '\0';
  if (refresh_token) {
    strncpy(refresh_token_out, refresh_token, rt_sz - 1);
    refresh_token_out[rt_sz - 1] = '\0';
    free(refresh_token);
    refresh_token = NULL;
  }
  ok = 1;

cleanup:
  nodelay(stdscr, FALSE);
  free(access_token);
  free(refresh_token);
  free(device_code);
  free(user_code);
  free(verify_uri);
  free(xbl_token);
  free(xsts_json);
  free(mc_token);
  if (ok) {
    clear();
    return 1;
  }
  ms_show_login_error(&err);
  return 0;
}

/* ── Microsoft Token 刷新 ── */
// 返回 1 = 成功，0 = refresh_token 被拒（需要重新登录），-1 = 网络失败
static int ms_refresh(const char *refresh_token, char *mc_token_out,
                      size_t mc_token_sz) {
  char *post = NULL;
  if (asprintf(&post,
               "grant_type=refresh_token&client_id=%s&refresh_token=%s"
               "&scope=%s",
               MICROSOFT_CLIENT_ID, refresh_token, MS_SCOPE) < 0)
    post = NULL;
  if (!post)
    return -1;

  int status = 0;
  char *resp = account_http_fetch(MS_TOKEN_URL, post, NULL,
                                  "application/x-www-form-urlencoded", &status);
  free(post);
  if (!resp)
    return status ? 0 : -1;

  cJSON *j = cJSON_Parse(resp);
  free(resp);
  if (!j)
    return 0;

  cJSON *at = cJSON_GetObjectItem(j, "access_token");
  if (!at || !cJSON_IsString(at)) {
    cJSON_Delete(j);
    return 0;
  }
  char *ms_access = strdup(at->valuestring);
  cJSON_Delete(j);

  char *xbl_token = ms_xbox_auth(ms_access, NULL);
  free(ms_access);
  if (!xbl_token)
    return 0;

  char *xsts_json = ms_xsts_auth(xbl_token, NULL, NULL);
  free(xbl_token);
  if (!xsts_json)
    return 0;

  char *mc_token = ms_mc_login(xsts_json, NULL);
  free(xsts_json);
  if (!mc_token)
    return 0;

  // 存不下就报错，不静默截断（截断的 token 联机时必然 401）
  if (strlen(mc_token) >= mc_token_sz) {
    free(mc_token);
    return 0;
  }
  snprintf(mc_token_out, mc_token_sz, "%s", mc_token);
  free(mc_token);
  return 1;
}

// 发一次 /authserver/refresh 请求。mode 决定 selectedProfile 的形式：
//   0 = 不带（经典刷新）
//   1 = {"id","name"} 对象（LittleSkin / Yggdrasil Connect 要求这种）
//   2 = 字符串 id（经典 Yggdrasil 选角色）
// 返回解析后的 JSON（调用者 cJSON_Delete），失败返回 NULL，HTTP 状态写进
// status_out
static cJSON *ygg_refresh_req(const char *server, const char *access_token,
                              const char *client_token, const char *uuid,
                              const char *name, int mode, int *status_out) {
  cJSON *body = cJSON_CreateObject();
  if (!body)
    return NULL;
  cJSON_AddStringToObject(body, "accessToken", access_token);
  if (client_token && client_token[0])
    cJSON_AddStringToObject(body, "clientToken", client_token);
  if (uuid && uuid[0] && mode == 1) {
    cJSON *sp = cJSON_AddObjectToObject(body, "selectedProfile");
    if (sp) {
      cJSON_AddStringToObject(sp, "id", uuid);
      if (name && name[0])
        cJSON_AddStringToObject(sp, "name", name);
    }
  } else if (uuid && uuid[0] && mode == 2) {
    cJSON_AddStringToObject(body, "selectedProfile", uuid);
  }
  char *post = cJSON_PrintUnformatted(body);
  cJSON_Delete(body);
  if (!post)
    return NULL;

  char url[512];
  snprintf(url, sizeof(url), "%s/authserver/refresh", server);
  char *resp =
      account_http_fetch(url, post, NULL, "application/json", status_out);
  free(post);
  if (!resp)
    return NULL;
  cJSON *j = cJSON_Parse(resp);
  free(resp);
  return j;
}

// 从 refresh 响应里取 accessToken（可能还有轮换后的 clientToken）
// 返回 1 = 拿到令牌；0 = 响应里没有可用令牌
static int ygg_take_token(cJSON *j, char *token_out, size_t token_sz,
                          char *client_token_out, size_t ct_sz) {
  if (!j)
    return 0;
  cJSON *at = cJSON_GetObjectItem(j, "accessToken");
  if (!at || !cJSON_IsString(at) || !at->valuestring[0])
    return 0;
  // 存不下就报错，不静默截断
  if (strlen(at->valuestring) >= token_sz)
    return 0;
  snprintf(token_out, token_sz, "%s", at->valuestring);
  cJSON *ct = cJSON_GetObjectItem(j, "clientToken");
  if (client_token_out && ct_sz > 0 && ct && cJSON_IsString(ct) &&
      ct->valuestring[0] && strlen(ct->valuestring) < ct_sz)
    snprintf(client_token_out, ct_sz, "%s", ct->valuestring);
  return 1;
}

// 刷新 Yggdrasil token（启动前调用）。
// 返回 1 = 仍然有效或已刷新；0 = 确定失效（需要重新登录）；-1 =
// 网络失败，状态未知
static int ygg_refresh_token(AccountInfo *a) {
  if (!a || !a->access_token[0] || !a->auth_server[0])
    return -1;

  // Step 1: 验证当前 token —— 200/204 表示仍然有效，无需刷新
  cJSON *vbody = cJSON_CreateObject();
  cJSON_AddStringToObject(vbody, "accessToken", a->access_token);
  char *vp = cJSON_PrintUnformatted(vbody);
  cJSON_Delete(vbody);
  if (!vp)
    return -1;

  char validate_url[512];
  snprintf(validate_url, sizeof(validate_url), "%s/authserver/validate",
           a->auth_server);
  int vstatus = 0;
  char *v_resp =
      account_http_fetch(validate_url, vp, NULL, "application/json", &vstatus);
  free(vp);
  free(v_resp);
  if (vstatus == 200 || vstatus == 204)
    return 1;
  if (vstatus == 0)
    return -1; // 网络问题，不能据此判定 token 失效

  // 旧版本账户没记 clientToken，refresh 必然过不了服务端校验
  if (!a->client_token[0])
    return 0;

  // Step 2: 刷新 token —— clientToken 必须是 authenticate 时那一个。
  // 有的实现（LittleSkin 的 Yggdrasil Connect 令牌）会返回未绑定角色的令牌，
  // 这种令牌不带 selectedProfile 刷新会被 400 拒绝，得逐个形式重试。
  char new_token[sizeof(a->access_token)];
  char new_ct[sizeof(a->client_token)];
  int have = 0, network_fail = 0;
  for (int mode = 0; mode <= 2 && !have; mode++) {
    if (mode > 0 && (!a->uuid[0] || !a->username[0]))
      break; // 不知道是哪个角色就没法指定
    int st = 0;
    cJSON *j = ygg_refresh_req(a->auth_server, a->access_token, a->client_token,
                               a->uuid, a->username, mode, &st);
    if (!j) {
      if (st == 0) {
        network_fail = 1; // 网络不通，换形式也没用
        break;
      }
      continue;
    }
    have =
        ygg_take_token(j, new_token, sizeof(new_token), new_ct, sizeof(new_ct));
    cJSON_Delete(j);
    // 401/403 = 令牌本身被拒，指定角色也救不回来
    if (!have && (st == 401 || st == 403))
      break;
  }
  if (!have)
    return network_fail ? -1 : 0;
  snprintf(a->access_token, sizeof(a->access_token), "%s", new_token);
  snprintf(a->client_token, sizeof(a->client_token), "%s", new_ct);
  return 1;
}

// ======================== 账户管理 ========================

AccountState *g_account_state = NULL;

void account_init(AccountState *state, ConfigState *cstate) {
  g_account_state = state;
  snprintf(state->accounts_file, sizeof(state->accounts_file),
           "%s/.tmcl/accounts.json", cstate->home_dir);
  state->account_count = 0;
  state->accounts = NULL;
  state->selected_account = 0;
  state->scroll_offset = 0;

  cJSON *arr = json_read_file(state->accounts_file);
  if (!arr || !cJSON_IsArray(arr)) {
    cJSON_Delete(arr);
    return;
  }

  int count = cJSON_GetArraySize(arr);
  if (count == 0) {
    cJSON_Delete(arr);
    return;
  }

  state->accounts = malloc(count * sizeof(AccountInfo));
  if (!state->accounts) {
    cJSON_Delete(arr);
    return;
  }

  for (int i = 0; i < count; i++) {
    cJSON *obj = cJSON_GetArrayItem(arr, i);
    AccountInfo *a = &state->accounts[i];
    memset(a, 0, sizeof(*a));

    cJSON *j;
    j = cJSON_GetObjectItem(obj, "username");
    if (j && cJSON_IsString(j))
      strncpy(a->username, j->valuestring, sizeof(a->username) - 1);
    j = cJSON_GetObjectItem(obj, "uuid");
    if (j && cJSON_IsString(j))
      strncpy(a->uuid, j->valuestring, sizeof(a->uuid) - 1);
    j = cJSON_GetObjectItem(obj, "type");
    if (j && cJSON_IsString(j))
      strncpy(a->type, j->valuestring, sizeof(a->type) - 1);
    j = cJSON_GetObjectItem(obj, "access_token");
    if (j && cJSON_IsString(j))
      strncpy(a->access_token, j->valuestring, sizeof(a->access_token) - 1);
    j = cJSON_GetObjectItem(obj, "refresh_token");
    if (j && cJSON_IsString(j))
      strncpy(a->refresh_token, j->valuestring, sizeof(a->refresh_token) - 1);
    j = cJSON_GetObjectItem(obj, "client_token");
    if (j && cJSON_IsString(j))
      strncpy(a->client_token, j->valuestring, sizeof(a->client_token) - 1);
    j = cJSON_GetObjectItem(obj, "auth_server");
    if (j && cJSON_IsString(j))
      strncpy(a->auth_server, j->valuestring, sizeof(a->auth_server) - 1);
    j = cJSON_GetObjectItem(obj, "skin_path");
    if (j && cJSON_IsString(j))
      strncpy(a->skin_path, j->valuestring, sizeof(a->skin_path) - 1);
    j = cJSON_GetObjectItem(obj, "selected");
    a->selected = (j && cJSON_IsTrue(j));
    if (a->selected)
      state->selected_account = i;
  }
  state->account_count = count;
  cJSON_Delete(arr);
}

void account_write(AccountState *state) {
  cJSON *arr = cJSON_CreateArray();
  for (int i = 0; i < state->account_count; i++) {
    AccountInfo *a = &state->accounts[i];
    cJSON *obj = cJSON_CreateObject();
    cJSON_AddStringToObject(obj, "username", a->username);
    cJSON_AddStringToObject(obj, "uuid", a->uuid);
    cJSON_AddStringToObject(obj, "type", a->type);
    cJSON_AddStringToObject(obj, "access_token", a->access_token);
    cJSON_AddStringToObject(obj, "refresh_token", a->refresh_token);
    cJSON_AddStringToObject(obj, "client_token", a->client_token);
    cJSON_AddStringToObject(obj, "auth_server", a->auth_server);
    cJSON_AddStringToObject(obj, "skin_path", a->skin_path);
    cJSON_AddBoolToObject(obj, "selected", a->selected ? 1 : 0);
    cJSON_AddItemToArray(arr, obj);
  }
  ensure_parent_dir(state->accounts_file);
  json_write_file(state->accounts_file, arr);
  cJSON_Delete(arr);
}

// 启动前刷新选中账户的 token。
// 返回 1 = token 可用（无需刷新或已刷新），0 = 刷新失败（已失效，需要重新登录）
int account_refresh_token(AccountInfo *a) {
  if (!a)
    return 1;

  if (strcmp(a->type, "microsoft") == 0) {
    if (!a->access_token[0] || !a->refresh_token[0])
      return 1;
    char new_token[2048] = {0};
    int r = ms_refresh(a->refresh_token, new_token, sizeof(new_token));
    if (r < 0)
      return 1; // 网络层失败：不能据此判定令牌失效
    if (r == 0)
      return 0;
    snprintf(a->access_token, sizeof(a->access_token), "%s", new_token);
    if (g_account_state)
      account_write(g_account_state);
    return 1;
  }

  // 离线账户没有 token
  if (strcmp(a->type, "littleskin") != 0 && strcmp(a->type, "third_party") != 0)
    return 1;
  if (!a->access_token[0])
    return 1;

  int r = ygg_refresh_token(a);
  if (r < 0)
    return 1; // 网络层失败：不误报
  if (r == 0)
    return 0;
  if (g_account_state)
    account_write(g_account_state);
  return 1;
}

AccountInfo *account_get_selected(AccountState *state) {
  for (int i = 0; i < state->account_count; i++) {
    if (state->accounts[i].selected)
      return &state->accounts[i];
  }
  return NULL;
}

void account_cleanup(AccountState *state) {
  if (state->accounts) {
    free(state->accounts);
    state->accounts = NULL;
  }
  state->account_count = 0;
}

// ======================== 离线用户名输入与校验 ========================
// Minecraft 的用户名上限是 16 个字符，离线模式允许非 ASCII（中文可用）。
// 用户名按字符而不是字节算，UTF-8 最多 4 字节/字符，username[64] 容得下
// 16 个 CJK 字符（48 字节）。

// UTF-8 首字节对应的完整长度；0 = 非法首字节（含孤立续字节）
static int utf8_seq_len(unsigned char b) {
  if (b < 0x80)
    return 1;
  if (b >= 0xC2 && b <= 0xDF)
    return 2;
  if (b >= 0xE0 && b <= 0xEF)
    return 3;
  if (b >= 0xF0 && b <= 0xF4)
    return 4;
  return 0;
}

static int consume_escape_sequence(void);

// 读一行用户名，自己按字节收而不用 getnstr：getnstr 按字节截断，中文会在
// 上限处被切成半个字符，退格也只删一个字节。这里按 UTF-8 字符收，退格删
// 整个字符，超过 16 个字符或缓冲区容量的按键直接忽略。
// 返回 1 = 有内容，0 = 取消（Esc / Ctrl-C / 直接回车）。
static int read_username(int row, int col, char *out, size_t cap) {
  size_t len = 0;       // 已收字节数
  size_t cur_start = 0; // 当前字符的起始下标（输入到一半时回退用）
  int need = 0;         // 当前字符还差几个续字节
  int chars = 0;        // 已收字符数（含正在输入的那个）

  out[0] = '\0';
  for (;;) {
    // 只画到最后一个完整字符：半个 UTF-8 序列交给 ncurses 会按裸字节输出
    size_t show = need > 0 ? cur_start : len;
    move(row, col);
    clrtoeol();
    if (show > 0)
      addnstr(out, (int)show);

    int c = getch();
    if (c == '\n' || c == '\r' || c == KEY_ENTER) {
      if (need > 0)
        len = cur_start; // 丢掉没输完的半个字符
      out[len] = '\0';
      break;
    }
    if (c == 27) { // Esc：鼠标滚轮等转义序列不算取消
      if (consume_escape_sequence())
        continue;
      out[0] = '\0';
      return 0;
    }
    if (c == 3) { // Ctrl-C
      out[0] = '\0';
      return 0;
    }
    if (c == KEY_BACKSPACE || c == 127 || c == 8) {
      if (need > 0) {
        // 正在输入的半个字符：整段退回
        len = cur_start;
        need = 0;
        chars--;
      } else if (len > 0) {
        // 退掉最后一个完整字符：先退续字节，再退首字节
        do {
          len--;
        } while (len > 0 && ((unsigned char)out[len] & 0xC0) == 0x80);
        chars--;
      }
      out[len] = '\0';
      continue;
    }
    if (c < 0 || c > 255)
      continue; // 功能键

    unsigned char b = (unsigned char)c;
    if (need > 0) {
      if ((b & 0xC0) != 0x80) {
        // 续字节缺失：丢掉这个半截字符，把当前字节当新字符重新处理
        len = cur_start;
        chars--;
        need = 0;
      } else {
        out[len++] = (char)c;
        out[len] = '\0';
        need--;
        continue;
      }
    }
    if (b < 32)
      continue; // ASCII 控制字符
    int n = utf8_seq_len(b);
    if (n == 0)
      continue; // 非法首字节
    if (chars >= 16 || len + (size_t)n >= cap)
      continue; // 超限
    cur_start = len;
    out[len++] = (char)c;
    out[len] = '\0';
    need = n - 1;
    chars++;
  }
  return len > 0;
}

// ESC 开头的鼠标滚轮等终端序列：读掉整个序列并返回 1；单独按 Esc 返回 0。
// 账户输入框里鼠标操作不应该被当成取消键。
static int consume_escape_sequence(void) {
  timeout(50);
  int c = getch();
  int has_more = (c != ERR);
  if (has_more && (c == '[' || c == 'O')) {
    while ((c = getch()) != ERR) {
      if (c >= 0x40 && c <= 0x7E)
        break;
    }
  }
  timeout(-1);
  return has_more;
}

// 读一行文本（邮箱 / 密码 / URL / 皮肤路径），自己处理 UTF-8 与退格，
// 支持密码掩码；鼠标滚轮和窗口 resize 都忽略，不会结束输入。
// 返回 1 = 回车确认，0 = 取消（Esc / Ctrl-C）。
static int read_text_line(int row, int col, char *out, size_t cap, int mask) {
  size_t len = 0, cur_start = 0;
  int need = 0;

  out[0] = '\0';
  for (;;) {
    size_t show = need > 0 ? cur_start : len;
    move(row, col);
    clrtoeol();
    if (mask) {
      for (size_t i = 0; i < show; i++)
        addch('*');
    } else if (show > 0) {
      addnstr(out, (int)show);
    }

    int c = getch();
    if (c == '\n' || c == '\r' || c == KEY_ENTER) {
      if (need > 0)
        len = cur_start;
      out[len] = '\0';
      return 1;
    }
    if (c == 27) {
      if (consume_escape_sequence())
        continue;
      out[0] = '\0';
      return 0;
    }
    if (c == 3) { // Ctrl-C
      out[0] = '\0';
      return 0;
    }
    if (c == KEY_BACKSPACE || c == 127 || c == 8) {
      if (need > 0) {
        len = cur_start;
        need = 0;
      } else if (len > 0) {
        do {
          len--;
        } while (len > 0 && ((unsigned char)out[len] & 0xC0) == 0x80);
      }
      out[len] = '\0';
      continue;
    }
    if (c < 0 || c > 255)
      continue; // 功能键 / KEY_RESIZE

    unsigned char b = (unsigned char)c;
    if (need > 0) {
      if ((b & 0xC0) != 0x80) {
        len = cur_start;
        need = 0;
      } else {
        out[len++] = (char)c;
        out[len] = '\0';
        need--;
        continue;
      }
    }
    if (b < 32)
      continue; // ASCII 控制字符
    int n = utf8_seq_len(b);
    if (n == 0 ||
        len + (size_t)n >= cap) // 非法首字节 / 超限
      continue;
    cur_start = len;
    out[len++] = (char)c;
    out[len] = '\0';
    need = n - 1;
  }
}

typedef enum {
  NAME_OK = 0,
  NAME_BAD_CHAR, // ASCII 只允许字母 / 数字 / _ / -
  NAME_BAD_UTF8, // 非 ASCII 必须是合法的 UTF-8 编码
  NAME_TOO_LONG, // 超过 16 个字符
  NAME_TOO_LONG_BYTES,
  NAME_BAD_LOCALE, // 非 UTF-8 locale，中文名传到 Java 会变乱码
} NameCheck;

// 校验并规范化离线用户名：ASCII 白名单 + 合法 UTF-8（中文等）。
// 校验同时保证名字里没有 ' 与 \，拼进 offline_uuid() 的单引号命令是安全的。
static NameCheck check_offline_name(const char *in, char *out, size_t cap) {
  const unsigned char *p = (const unsigned char *)in;
  size_t o = 0;
  int chars = 0;
  // JVM 按 locale 解码 argv：非 UTF-8 locale 下 --username 里的中文会变成乱码，
  // 服务器算出的离线 UUID 也就对不上，所以这里直接拒绝。
  int utf8_locale = strcasecmp(nl_langinfo(CODESET), "UTF-8") == 0 ||
                    strcasecmp(nl_langinfo(CODESET), "UTF8") == 0;

  out[0] = '\0';
  while (*p) {
    int n;
    if (*p < 0x80) {
      unsigned char b = *p;
      if (!((b >= 'a' && b <= 'z') || (b >= 'A' && b <= 'Z') ||
            (b >= '0' && b <= '9') || b == '_' || b == '-'))
        return NAME_BAD_CHAR;
      n = 1;
    } else {
      n = utf8_seq_len(*p);
      if (n < 2)
        return NAME_BAD_UTF8;
      if (!utf8_locale)
        return NAME_BAD_LOCALE;
      for (int i = 1; i < n; i++)
        if ((p[i] & 0xC0) != 0x80)
          return NAME_BAD_UTF8;
      // 拒绝过长编码、UTF-16 代理区与 C1 控制字符
      if (n == 2 && *p == 0xC2 && p[1] < 0xA0)
        return NAME_BAD_UTF8;
      if (n == 3 && *p == 0xE0 && p[1] < 0xA0)
        return NAME_BAD_UTF8;
      if (n == 3 && *p == 0xED && p[1] > 0x9F)
        return NAME_BAD_UTF8;
      if (n == 4 && *p == 0xF0 && p[1] < 0x90)
        return NAME_BAD_UTF8;
      if (n == 4 && *p == 0xF4 && p[1] > 0x8F)
        return NAME_BAD_UTF8;
    }
    if (o + (size_t)n >= cap)
      return NAME_TOO_LONG_BYTES;
    memcpy(out + o, p, (size_t)n);
    o += (size_t)n;
    p += n;
    if (++chars > 16)
      return NAME_TOO_LONG;
  }
  out[o] = '\0';
  return chars == 0 ? NAME_BAD_CHAR : NAME_OK;
}

// 判断是否已存在同一账户/角色：同类型 + 同 UUID；third_party 另按服务器区分
static int account_exists(const AccountState *state, const char *type,
                          const char *uuid, const char *auth_server) {
  for (int i = 0; i < state->account_count; i++) {
    const AccountInfo *a = &state->accounts[i];
    if (strcmp(a->type, type) != 0 || strcmp(a->uuid, uuid) != 0)
      continue;
    if (auth_server && strcmp(a->auth_server, auth_server) != 0)
      continue;
    return 1;
  }
  return 0;
}

static void show_duplicate_account(const char *name) {
  clear();
  mvprintw(5, 3, "Account '%s' already exists!", name);
  mvprintw(7, 3, "Press any key to return...");
  getch();
  clear();
}

// ======================== 新建账户弹窗 ========================
static void new_account_popup(AccountState *state) {
  // ---- Step 0: 检查是否已有 Microsoft 账户 ----
  int has_microsoft = 0;
  for (int i = 0; i < state->account_count; i++) {
    if (strcmp(state->accounts[i].type, "microsoft") == 0) {
      has_microsoft = 1;
      break;
    }
  }

  // ---- Step 1: 选择账户类型 ----
  const char *types[] = {"Microsoft", "Offline", "LittleSkin",
                         "Custom Yggdrasil"};
  const char *type_keys[] = {"microsoft", "offline", "littleskin",
                             "third_party"};
  int type_count = 4;
  int sel = 0;

  while (1) {
    clear();
    mvprintw(2, 3, "Select account type:");
    for (int i = 0; i < type_count; i++) {
      if (i == sel)
        attron(A_REVERSE);
      mvprintw(4 + i, 5, "%s", types[i]);
      if (i == sel)
        attroff(A_REVERSE);
    }
    // mvprintw(11, 4, "j/k: move  Enter: confirm  q: cancel");

    int c = getch();
    if (c == 'j' || c == KEY_DOWN) {
      if (sel < type_count - 1)
        sel++;
    }
    if (c == 'k' || c == KEY_UP) {
      if (sel > 0)
        sel--;
    }
    if (c == '\n')
      break;
    if (c == 'q') {
      clear();
      return;
    }
  }

  // ---- Step 2: 账户处理 ----
  if (sel == 0) {
    // Microsoft Device Code 登录
    char ms_uuid[64] = {0}, ms_name[32] = {0};
    char ms_mc_token[2048] = {0}, ms_refresh[1024] = {0};

    if (!ms_full_login(ms_name, sizeof(ms_name), ms_uuid, sizeof(ms_uuid),
                       ms_mc_token, sizeof(ms_mc_token), ms_refresh,
                       sizeof(ms_refresh))) {
      return;
    }

    if (account_exists(state, "microsoft", ms_uuid, NULL)) {
      show_duplicate_account(ms_name);
      return;
    }

    state->account_count++;
    state->accounts =
        realloc(state->accounts, state->account_count * sizeof(AccountInfo));
    AccountInfo *a = &state->accounts[state->account_count - 1];
    memset(a, 0, sizeof(*a));
    strncpy(a->username, ms_name, sizeof(a->username) - 1);
    strncpy(a->uuid, ms_uuid, sizeof(a->uuid) - 1);
    strncpy(a->type, "microsoft", sizeof(a->type) - 1);
    strncpy(a->access_token, ms_mc_token, sizeof(a->access_token) - 1);
    strncpy(a->refresh_token, ms_refresh, sizeof(a->refresh_token) - 1);
    a->auth_server[0] = '\0';
    a->selected = 0;
    if (state->account_count == 1) {
      a->selected = 1;
      state->selected_account = 0;
    }
    account_write(state);
    clear();
    return;
  }

  // ---- 离线账户 (sel == 1) ----
  if (sel == 1) {
    if (!has_microsoft) {
      no_microsoft();
      return;
    }
    curs_set(1);
    clear();
    mvprintw(2, 3, "New offline account");
    mvprintw(4, 3, "Enter username (max 16 characters):");
    mvprintw(5, 3, "letters, digits, '_', '-' and Chinese are allowed");
    mvprintw(7, 3, "> ");

    char input[64] = {0};
    int got = read_username(7, 5, input, sizeof(input));

    curs_set(0);
    clear();

    if (!got)
      return; // 回车 / Esc 取消

    char clean[64] = {0};
    NameCheck nc = check_offline_name(input, clean, sizeof(clean));
    if (nc != NAME_OK) {
      const char *msg;
      if (nc == NAME_TOO_LONG || nc == NAME_TOO_LONG_BYTES)
        msg = "Username is too long (max 16 characters).";
      else if (nc == NAME_BAD_LOCALE)
        msg = "Chinese usernames need a UTF-8 locale (e.g. LANG=zh_CN.UTF-8).";
      else
        msg = "Invalid username: only letters, digits, '_', '-' and "
              "Chinese characters are allowed.";
      mvprintw(5, 3, "%s", msg);
      mvprintw(7, 3, "Press any key to return...");
      getch();
      clear();
      return;
    }

    // 检查重名：只比较离线账户，不同类型允许同名（例如 Microsoft 与离线同名）
    for (int i = 0; i < state->account_count; i++) {
      if (strcmp(state->accounts[i].type, "offline") == 0 &&
          strcmp(state->accounts[i].username, clean) == 0) {
        show_duplicate_account(clean);
        return;
      }
    }

    // 创建账户
    state->account_count++;
    state->accounts =
        realloc(state->accounts, state->account_count * sizeof(AccountInfo));
    AccountInfo *a = &state->accounts[state->account_count - 1];
    memset(a, 0, sizeof(*a));

    strncpy(a->username, clean, sizeof(a->username) - 1);
    offline_uuid(clean, a->uuid, sizeof(a->uuid));
    strncpy(a->type, "offline", sizeof(a->type) - 1);
    a->selected = 0;

    if (state->account_count == 1) {
      a->selected = 1;
      state->selected_account = 0;
    }

    account_write(state);
  }

  if (sel == 2) {
    // ---- LittleSkin 登录 ----
    if (!has_microsoft) {
      no_microsoft();
      return;
    }
    curs_set(1);
    clear();
    mvprintw(2, 3, "LittleSkin Login");
    mvprintw(4, 3, "Enter email:");
    mvprintw(6, 3, "> ");
    char email[64] = {0};
    if (!read_text_line(6, 5, email, sizeof(email), 0)) {
      curs_set(0);
      clear();
      return;
    }

    mvprintw(8, 3, "Enter password:");
    mvprintw(10, 3, "> ");
    char password[64] = {0};
    if (!read_text_line(10, 5, password, sizeof(password), 1)) {
      curs_set(0);
      clear();
      return;
    }
    curs_set(0);
    clear();

    if (email[0] == '\0' || password[0] == '\0')
      return;

    char ls_uuid[64] = {0}, ls_name[32] = {0}, ls_token[2048] = {0};
    char ls_client[64] = {0}, ls_err[128] = {0};
    if (!ygg_login(LITTLESKIN_AUTH, email, password, ls_uuid, sizeof(ls_uuid),
                   ls_name, sizeof(ls_name), ls_token, sizeof(ls_token),
                   ls_client, sizeof(ls_client), ls_err, sizeof(ls_err))) {
      clear();
      mvprintw(5, 3, "%s",
               ls_err[0] ? ls_err : "Login failed. Check email/password.");
      mvprintw(7, 3, "Press any key to return...");
      getch();
      clear();
      return;
    }

    if (account_exists(state, "littleskin", ls_uuid, NULL)) {
      show_duplicate_account(ls_name);
      return;
    }

    // 创建账户
    state->account_count++;
    state->accounts =
        realloc(state->accounts, state->account_count * sizeof(AccountInfo));
    AccountInfo *a = &state->accounts[state->account_count - 1];
    memset(a, 0, sizeof(*a));
    strncpy(a->username, ls_name, sizeof(a->username) - 1);
    strncpy(a->uuid, ls_uuid, sizeof(a->uuid) - 1);
    strncpy(a->type, type_keys[sel], sizeof(a->type) - 1);
    strncpy(a->access_token, ls_token, sizeof(a->access_token) - 1);
    strncpy(a->client_token, ls_client, sizeof(a->client_token) - 1);
    strncpy(a->auth_server, LITTLESKIN_ROOT, sizeof(a->auth_server) - 1);
    a->selected = 0;
    if (state->account_count == 1) {
      a->selected = 1;
      state->selected_account = 0;
    }
    account_write(state);
    clear();
    return;
  }

  if (sel == 3) {
    // ---- Custom Yggdrasil 登录 ----
    if (!has_microsoft) {
      no_microsoft();
      return;
    }
    curs_set(1);
    clear();
    mvprintw(2, 3, "Custom Yggdrasil Login");
    mvprintw(4, 3, "Enter Yggdrasil API root URL:");
    mvprintw(5, 3, "(e.g. https://example.com/api/yggdrasil)");
    mvprintw(7, 3, "> ");
    char server_url[256] = {0};
    if (!read_text_line(7, 5, server_url, sizeof(server_url), 0)) {
      curs_set(0);
      clear();
      return;
    }

    mvprintw(9, 3, "Enter email:");
    mvprintw(11, 3, "> ");
    char email[64] = {0};
    if (!read_text_line(11, 5, email, sizeof(email), 0)) {
      curs_set(0);
      clear();
      return;
    }

    mvprintw(14, 4, "Enter password:");
    mvprintw(16, 4, "> ");
    char password[64] = {0};
    if (!read_text_line(16, 6, password, sizeof(password), 1)) {
      curs_set(0);
      clear();
      return;
    }
    curs_set(0);
    clear();

    if (server_url[0] == '\0' || email[0] == '\0' || password[0] == '\0')
      return;

    char yu_uuid[64] = {0}, yu_name[32] = {0}, yu_token[2048] = {0};
    char yu_client[64] = {0}, yu_err[128] = {0};
    if (!ygg_login(server_url, email, password, yu_uuid, sizeof(yu_uuid),
                   yu_name, sizeof(yu_name), yu_token, sizeof(yu_token),
                   yu_client, sizeof(yu_client), yu_err, sizeof(yu_err))) {
      clear();
      mvprintw(5, 4, "%s",
               yu_err[0] ? yu_err : "Login failed. Check URL/email/password.");
      mvprintw(7, 4, "Press any key to return...");
      getch();
      clear();
      return;
    }

    if (account_exists(state, "third_party", yu_uuid, server_url)) {
      show_duplicate_account(yu_name);
      return;
    }

    // 创建账户
    state->account_count++;
    state->accounts =
        realloc(state->accounts, state->account_count * sizeof(AccountInfo));
    AccountInfo *a = &state->accounts[state->account_count - 1];
    memset(a, 0, sizeof(*a));
    strncpy(a->username, yu_name, sizeof(a->username) - 1);
    strncpy(a->uuid, yu_uuid, sizeof(a->uuid) - 1);
    strncpy(a->type, type_keys[sel], sizeof(a->type) - 1);
    strncpy(a->access_token, yu_token, sizeof(a->access_token) - 1);
    strncpy(a->client_token, yu_client, sizeof(a->client_token) - 1);
    strncpy(a->auth_server, server_url, sizeof(a->auth_server) - 1);
    a->selected = 0;
    if (state->account_count == 1) {
      a->selected = 1;
      state->selected_account = 0;
    }
    account_write(state);
    clear();
    return;
  }
}

//--- 没有正版错误弹窗---
void no_microsoft(void) {
  clear();
  mvprintw(3, 3, "Please login to microsoft account first.");
  mvprintw(4, 3, "Press any key to go back");
  getch();
  clear();
}
// ======================== 删除账户弹窗 ========================
static void delete_account_popup(AccountState *state, int index) {
  if (index < 0 || index >= state->account_count)
    return;

  clear();
  mvprintw(1, 3, "Delete account:");
  mvprintw(3, 3, "  %s (%s)", state->accounts[index].username,
           state->accounts[index].type);
  mvprintw(5, 3, "Are you sure? [y/N]");

  int c = getch();
  if (c != 'y' && c != 'Y') {
    clear();
    return;
  }

  // 从数组中移除
  for (int i = index; i < state->account_count - 1; i++) {
    state->accounts[i] = state->accounts[i + 1];
  }
  state->account_count--;

  if (state->account_count == 0) {
    free(state->accounts);
    state->accounts = NULL;
    state->selected_account = 0;
  } else {
    state->accounts =
        realloc(state->accounts, state->account_count * sizeof(AccountInfo));
    if (index <= state->selected_account && state->selected_account > 0) {
      state->selected_account--;
    }
    // 如果删除的是选中账户，选第一个
    if (state->accounts[state->selected_account].selected == 0) {
      int found = 0;
      for (int i = 0; i < state->account_count; i++) {
        if (state->accounts[i].selected) {
          found = 1;
          break;
        }
      }
      if (!found && state->account_count > 0) {
        state->accounts[0].selected = 1;
        state->selected_account = 0;
      }
    }
  }

  account_write(state);
  clear();
}

// 校验离线皮肤文件：存在、可读、PNG 签名和 IHDR，且尺寸为 64x64。
static int valid_skin_file(const char *path, char *err, size_t err_cap) {
  struct stat st;
  if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
    snprintf(err, err_cap, "Skin file not found or not a regular file");
    return 0;
  }
  FILE *fp = fopen(path, "rb");
  if (!fp) {
    snprintf(err, err_cap, "Cannot open skin file");
    return 0;
  }
  unsigned char head[24];
  size_t n = fread(head, 1, sizeof(head), fp);
  fclose(fp);

  static const unsigned char png_sig[8] = {0x89, 'P', 'N', 'G',
                                           0x0d, 0x0a, 0x1a, 0x0a};
  if (n < sizeof(head) || memcmp(head, png_sig, sizeof(png_sig)) != 0 ||
      memcmp(head + 12, "IHDR", 4) != 0) {
    snprintf(err, err_cap, "Not a valid PNG file");
    return 0;
  }
  unsigned width = ((unsigned)head[16] << 24) | ((unsigned)head[17] << 16) |
                   ((unsigned)head[18] << 8) | (unsigned)head[19];
  unsigned height = ((unsigned)head[20] << 24) | ((unsigned)head[21] << 16) |
                    ((unsigned)head[22] << 8) | (unsigned)head[23];
  if (width != 64 || height != 64) {
    snprintf(err, err_cap, "PNG skin must be 64x64 (got %ux%u)", width,
             height);
    return 0;
  }
  return 1;
}

// ======================== 皮肤设置弹窗 ========================
static void set_skin_popup(AccountInfo *a) {
  char err[128] = "";
  curs_set(1);
  for (;;) {
    clear();
    mvprintw(2, 3, "Set offline skin");
    mvprintw(4, 3, "Current: %s", a->skin_path[0] ? a->skin_path : "(none)");
    mvprintw(6, 3, "Enter path to PNG skin file (64x64):");
    mvprintw(8, 3, "Requires CustomSkinLoader mod to work.");
    mvprintw(9, 3, "(empty to clear, Esc to cancel)");
    if (err[0])
      mvprintw(10, 3, "%s", err);
    mvprintw(11, 3, "> ");

    char input[256] = {0};
    if (!read_text_line(11, 5, input, sizeof(input), 0))
      break; // Esc / Ctrl-C：保持当前路径
    if (input[0] == '\0') {
      a->skin_path[0] = '\0'; // 留空回车：清空皮肤路径
      break;
    }
    if (!valid_skin_file(input, err, sizeof(err)))
      continue; // 校验失败：保留原路径并重新输入
    strncpy(a->skin_path, input, sizeof(a->skin_path) - 1);
    a->skin_path[sizeof(a->skin_path) - 1] = '\0';
    break;
  }
  curs_set(0);
  clear();
}

// ======================== 账户页面 ========================
void account_page(int ch, int *middlep, AccountState *state) {
  clear();
  int row = 0, col = 0;
  getmaxyx(stdscr, row, col);

  // 处理输入
  switch (ch) {
  case 'j':
  case KEY_DOWN:
    if (state->selected_account < state->account_count - 1) {
      state->selected_account++;
      int visible = row - 10;
      if (state->selected_account >= state->scroll_offset + visible)
        state->scroll_offset++;
    }
    break;
  case 'k':
  case KEY_UP:
    if (state->selected_account > 0) {
      state->selected_account--;
      if (state->selected_account < state->scroll_offset)
        state->scroll_offset--;
    }
    break;
  case 'c': // choose
    if (state->selected_account >= 0 &&
        state->selected_account < state->account_count) {
      for (int i = 0; i < state->account_count; i++)
        state->accounts[i].selected = 0;
      state->accounts[state->selected_account].selected = 1;
      account_write(state);
    }
    *middlep = 0;
    break;
  case 'n': // new
    new_account_popup(state);
    *middlep = 1;
    break;
  case 'd': // delete
    delete_account_popup(state, state->selected_account);
    *middlep = 2;
    break;
  case 's': // skin（仅离线账户有效）
    if (state->selected_account >= 0 &&
        state->selected_account < state->account_count &&
        strcmp(state->accounts[state->selected_account].type, "offline") == 0) {
      set_skin_popup(&state->accounts[state->selected_account]);
      account_write(state);
    }
    *middlep = 3;
    break;
  case 'h':
  case KEY_LEFT:
    *middlep = (*middlep + 3) % 4;
    break;
  case 'l':
  case KEY_RIGHT:
    *middlep = (*middlep + 1) % 4;
    break;
  case '\n':
    switch (*middlep) {
    case 0:
      if (state->selected_account >= 0 &&
          state->selected_account < state->account_count) {
        for (int i = 0; i < state->account_count; i++)
          state->accounts[i].selected = 0;
        state->accounts[state->selected_account].selected = 1;
        account_write(state);
      }
      break;
    case 1:
      new_account_popup(state);
      break;
    case 2:
      delete_account_popup(state, state->selected_account);
      break;
    case 3:
      if (state->selected_account >= 0 &&
          state->selected_account < state->account_count &&
          strcmp(state->accounts[state->selected_account].type, "offline") ==
              0) {
        set_skin_popup(&state->accounts[state->selected_account]);
        account_write(state);
      }
      break;
    }
    break;
  }

  // 图标栏
  move(0, 0);
  printw("[V]ersion [C]onfig ");
  attron(A_REVERSE);
  printw("[A]ccount");
  attroff(A_REVERSE);
  mvprintw(0, col - 15, "tap [q] to quit");

  // 空状态
  if (state->account_count == 0) {
    mvprintw(3, 3, "No accounts. Press [n]ew to add one.");
    goto bottom;
  }

  // 账户列表
  mvprintw(2, 2, " Type       Name");
  mvprintw(3, 2, " ----       ----");
  int start_y = 4;
  int max_display = row - start_y - 3;

  for (int i = state->scroll_offset;
       i < state->account_count && i < state->scroll_offset + max_display;
       i++) {
    move(start_y + i - state->scroll_offset, 1);
    if (i == state->selected_account)
      attron(A_REVERSE);

    char star[4];
    strcpy(star, state->accounts[i].selected ? "*" : " ");
    printw("%s %-10s %s", star, state->accounts[i].type,
           state->accounts[i].username);

    if (i == state->selected_account)
      attroff(A_REVERSE);
  }

  if (state->scroll_offset > 0)
    mvprintw(start_y - 1, 2, "...more above...");
  if (state->scroll_offset + max_display < state->account_count)
    mvprintw(start_y + max_display, 2, "...more below...");

bottom:
  // 底部操作栏
  switch (*middlep) {
  case 0:
    attron(A_REVERSE);
    mvprintw(row - 1, 0, "[c]hoose");
    attroff(A_REVERSE);
    printw(" [n]ew [d]elete [s]kin");
    break;
  case 1:
    mvprintw(row - 1, 0, "[c]hoose ");
    attron(A_REVERSE);
    printw("[n]ew");
    attroff(A_REVERSE);
    printw(" [d]elete [s]kin");
    break;
  case 2:
    mvprintw(row - 1, 0, "[c]hoose [n]ew ");
    attron(A_REVERSE);
    printw("[d]elete");
    attroff(A_REVERSE);
    printw(" [s]kin");
    break;
  case 3:
    mvprintw(row - 1, 0, "[c]hoose [n]ew [d]elete ");
    attron(A_REVERSE);
    printw("[s]kin");
    attroff(A_REVERSE);
    break;
  }
}
