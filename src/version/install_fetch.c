#define _GNU_SOURCE
// install_fetch.c — 并行下载、JAR 校验与失败重试
#include "install_internal.h"
#include <cjson/cJSON.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "common/http.h"
#include "common/json.h"
#include "common/log.h"

volatile sig_atomic_t g_cancel = 0;
void on_sigint(int sig) { g_cancel = 1; }

// ======================== 下载辅助 ========================

static DlTask *g_tasks = NULL;
static int g_task_count = 0;
static int g_task_idx = 0;
static int g_task_done = 0; // 已完成条数，用于 (n/total) 计数
static pthread_mutex_t g_mutex = PTHREAD_MUTEX_INITIALIZER;

// dl_one 的返回码：0 成功，非 0 失败（retry_failed 依赖 != 0 判失败）
enum { DL_OK = 0, DL_FAIL = 1, DL_CANCEL = 2, DL_FORK = 3, DL_WAIT = 4, DL_CORRUPT = 5 };

int dl_one(const char *url, const char *dest, const char *label) {
  (void)label;
  // 已取消 → 不启动新下载
  if (g_cancel) return DL_CANCEL;

  // 创建父目录、fork/exec curl、waitpid 轮询都交给公共层
  HttpOpts opts = {0};
  opts.connect_timeout_sec = 15;
  opts.max_time_sec = 120;
  opts.fail_on_http_error = 1;
  // 并行下载时 curl 的 stderr 会和别的线程日志交错，失败统一由调用方打 FAIL
  opts.cancel = &g_cancel;

  HttpResult r = http_download_file(url, dest, &opts);
  if (r == HTTP_CANCELED) return DL_CANCEL;
  if (r == HTTP_FORK_ERR) return DL_FORK;
  if (r == HTTP_WAIT_ERR) return DL_WAIT;
  if (r != HTTP_OK) return DL_FAIL;

  {
    // 对 .jar 文件验证 zip 完整性
    size_t dlen = strlen(dest);
    if (dlen > 4 && strcmp(dest + dlen - 4, ".jar") == 0) {
      FILE *vf = fopen(dest, "rb");
      int valid = 0;
      if (vf) {
        unsigned char magic[2];
        if (fread(magic, 1, 2, vf) == 2 && magic[0] == 'P' && magic[1] == 'K') {
          fseek(vf, -22, SEEK_END);
          unsigned char end[4];
          if (fread(end, 1, 4, vf) == 4 && end[0] == 0x50 && end[1] == 0x4b &&
              end[2] == 0x05 && end[3] == 0x06)
            valid = 1;
        }
        fclose(vf);
      }
      if (!valid) {
        remove(dest);
        return DL_CORRUPT;
      }
    }
    return DL_OK;
  }
}

static void *dl_worker(void *arg) {
  (void)arg;
  while (!g_cancel) {
    pthread_mutex_lock(&g_mutex);
    if (g_task_idx >= g_task_count) {
      pthread_mutex_unlock(&g_mutex);
      break;
    }
    int i = g_task_idx++;
    int total = g_task_count;
    pthread_mutex_unlock(&g_mutex);

    int rc = dl_one(g_tasks[i].url, g_tasks[i].dest, g_tasks[i].label);
    g_tasks[i].result = rc;
    if (rc == DL_CANCEL) continue;

    // 计数器是「已完成条数」，多线程下按完成顺序递增
    pthread_mutex_lock(&g_mutex);
    int done = ++g_task_done;
    pthread_mutex_unlock(&g_mutex);

    log_item(done, total, g_tasks[i].label, rc != DL_OK);
    if (rc == DL_FORK)
      log_phase(LOG_ERR, "ERROR: fork curl failed: %s", g_tasks[i].label);
    else if (rc == DL_WAIT)
      log_phase(LOG_ERR, "ERROR: wait curl failed: %s", g_tasks[i].label);
    else if (rc == DL_CORRUPT)
      log_phase(LOG_ERR, "ERROR: corrupt jar: %s", g_tasks[i].label);
  }
  return NULL;
}

void dl_parallel(DlTask *tasks, int count, int num_threads) {
  if (count <= 0 || num_threads < 1)
    return;
  g_tasks = tasks;
  g_task_count = count;
  g_task_idx = 0;
  g_task_done = 0;

  int nth = num_threads;
  if (nth > count)
    nth = count;
  pthread_t *threads = malloc(nth * sizeof(pthread_t));
  for (int i = 0; i < nth; i++)
    pthread_create(&threads[i], NULL, dl_worker, NULL);
  for (int i = 0; i < nth; i++)
    pthread_join(threads[i], NULL);
  free(threads);
}

// ---- library rules 检查（支持多条 rules，正确处理 allow/disallow）----
int lib_rules_ok(cJSON *rules) {
  if (!rules || !cJSON_IsArray(rules))
    return 1;      // 无规则 → 全平台
  int allowed = 0; // 默认不允许
  cJSON *rule;
  cJSON_ArrayForEach(rule, rules) {
    cJSON *action = cJSON_GetObjectItem(rule, "action");
    cJSON *os = cJSON_GetObjectItem(rule, "os");
    cJSON *features = cJSON_GetObjectItem(rule, "features");

    if (!os && !features) {
      // 全局规则
      if (action && strcmp(action->valuestring, "allow") == 0)
        allowed = 1;
      if (action && strcmp(action->valuestring, "disallow") == 0)
        allowed = 0;
    } else if (os && !features) {
      cJSON *os_name = cJSON_GetObjectItem(os, "name");
      if (os_name && cJSON_IsString(os_name) &&
          strcmp(os_name->valuestring, "linux") == 0) {
        if (action && strcmp(action->valuestring, "allow") == 0)
          allowed = 1;
        if (action && strcmp(action->valuestring, "disallow") == 0)
          allowed = 0;
      }
    }
    // features 规则 → 忽略（TMCL 不支持自定义分辨率/demo 等特性）
  }
  return allowed;
}

// ---- 构建 library 的下载 URL 和路径 ----
int build_lib_task(DlTask *t, cJSON *lib, const char *mcdir) {
  memset(t, 0, sizeof(*t));

  // 有 downloads.artifact → 直接用其 path 和 url
  cJSON *dl_info = cJSON_GetObjectItem(lib, "downloads");
  if (dl_info) {
    cJSON *artifact = cJSON_GetObjectItem(dl_info, "artifact");
    if (artifact) {
      cJSON *path = cJSON_GetObjectItem(artifact, "path");
      cJSON *url = cJSON_GetObjectItem(artifact, "url");
      if (path && cJSON_IsString(path) && url && cJSON_IsString(url) &&
          url->valuestring[0]) {
        snprintf(t->dest, sizeof(t->dest), "%s/libraries/%s", mcdir,
                 path->valuestring);
        snprintf(t->url, sizeof(t->url), "%s", url->valuestring);
        snprintf(t->label, sizeof(t->label), "%s", path->valuestring);
        return 1;
      }
      // artifact 的 url 为空（如 Forge 1.12.2 2025 重发版）：
      // 回退到 name 的 Maven 坐标，由库自身或调用方提供 base url
    } else {
      return 0; // 有 downloads 但无 artifact（如仅含 classifiers 的原生库）
    }
  }

  // 无 downloads → 从 name 构建 maven 路径
  cJSON *name = cJSON_GetObjectItem(lib, "name");
  if (!name || !cJSON_IsString(name))
    return 0;

  char *ns = strdup(name->valuestring);
  char *sp;
  char *group = strtok_r(ns, ":", &sp);
  char *artifact = strtok_r(NULL, ":", &sp);
  char *version = strtok_r(NULL, ":", &sp);
  char *classifier = strtok_r(NULL, ":", &sp); // 可能为 NULL
  if (!group || !artifact || !version) {
    free(ns);
    return 0;
  }

  // 处理 @ext 后缀（如 classifier@zip, version@jar）
  char ext[16] = "jar";
  {
    char *at_sign = strchr(version, '@');
    if (at_sign) {
      snprintf(ext, sizeof(ext), "%s", at_sign + 1);
      *at_sign = '\0';
    }
    if (classifier) {
      at_sign = strchr(classifier, '@');
      if (at_sign) {
        snprintf(ext, sizeof(ext), "%s", at_sign + 1);
        *at_sign = '\0';
      }
    }
  }

  char gp[256];
  snprintf(gp, sizeof(gp), "%s", group);
  for (char *p = gp; *p; p++)
    if (*p == '.')
      *p = '/';

  // 优先用 library 自带的 url（Fabric/Forge 等在自有 maven 上），
  // 否则回退到 Mojang 官方 maven
  char base_url[512];
  snprintf(base_url, sizeof(base_url), "https://libraries.minecraft.net/");
  cJSON *lib_url = cJSON_GetObjectItem(lib, "url");
  if (lib_url && cJSON_IsString(lib_url) && lib_url->valuestring[0]) {
    snprintf(base_url, sizeof(base_url), "%s", lib_url->valuestring);
    // 强制升级 http:// → https://（Maven Central 等已禁用 HTTP）
    if (strncmp(base_url, "http://", 7) == 0) {
      memmove(base_url + 8, base_url + 7, strlen(base_url + 7) + 1);
      memcpy(base_url, "https://", 8);
    }
  }

  if (classifier) {
    snprintf(t->url, sizeof(t->url), "%s%s/%s/%s/%s-%s-%s.%s", base_url, gp,
             artifact, version, artifact, version, classifier, ext);
    snprintf(t->dest, sizeof(t->dest), "%s/libraries/%s/%s/%s/%s-%s-%s.%s",
             mcdir, gp, artifact, version, artifact, version, classifier, ext);
    snprintf(t->label, sizeof(t->label), "%s:%s:%s:%s", group, artifact,
             version, classifier);
  } else {
    snprintf(t->url, sizeof(t->url), "%s%s/%s/%s/%s-%s.%s", base_url, gp,
             artifact, version, artifact, version, ext);
    snprintf(t->dest, sizeof(t->dest), "%s/libraries/%s/%s/%s/%s-%s.%s", mcdir,
             gp, artifact, version, artifact, version, ext);
    snprintf(t->label, sizeof(t->label), "%s:%s:%s", group, artifact, version);
  }
  free(ns);
  return 1;
}


// ---- 收集失败任务并进行重试 ----
int retry_failed(DlTask *tasks, int count, int num_threads,
                        char ***failed_names, int *failed_count) {
  if (g_cancel)
    return 0;
  // 第一遍：收集失败的任务
  DlTask *retry = malloc(count * sizeof(DlTask));
  int rcount = 0;
  for (int i = 0; i < count; i++) {
    if (tasks[i].result != 0) {
      memcpy(&retry[rcount], &tasks[i], sizeof(DlTask));
      rcount++;
    }
  }
  if (rcount == 0) {
    free(retry);
    return 0;
  }
  log_phase(LOG_WARN, "warning: retrying " B("%d") " failed file(s)", rcount);
  if (g_cancel) {
    free(retry);
    return 0;
  }
  dl_parallel(retry, rcount, num_threads);

  // 回写结果
  int ri = 0, still_failed = 0;
  for (int i = 0; i < count; i++) {
    if (tasks[i].result != 0 && ri < rcount) {
      tasks[i].result = retry[ri].result;
      ri++;
    }
    if (tasks[i].result != 0)
      still_failed++;
  }

  // 收集最终失败的名字
  if (still_failed > 0) {
    *failed_names = malloc(still_failed * sizeof(char *));
    *failed_count = 0;
    for (int i = 0; i < count; i++) {
      if (tasks[i].result != 0) {
        (*failed_names)[(*failed_count)++] = strdup(tasks[i].label);
      }
    }
  }
  free(retry);
  return still_failed;
}

// 下载 asset index 中缺失的 objects；失败条目追加到 *failed/*failed_count
void download_assets(const char *mcdir, const char *ai_path, int threads,
                     char ***failed, int *failed_count) {
  if (!mcdir || !ai_path || !ai_path[0] || !failed || !failed_count)
    return;
  if (g_cancel)
    return;

  cJSON *ai_root = json_read_file(ai_path);
  if (!ai_root)
    return;

  cJSON *objects = cJSON_GetObjectItem(ai_root, "objects");
  if (!objects || !cJSON_IsObject(objects)) {
    cJSON_Delete(ai_root);
    return;
  }

  // 第一遍：统计需要下载的 asset 数量
  int need_dl = 0, already = 0;
  cJSON *obj_item;
  cJSON_ArrayForEach(obj_item, objects) {
    cJSON *hash_item = cJSON_GetObjectItem(obj_item, "hash");
    if (!hash_item || !cJSON_IsString(hash_item))
      continue;
    const char *hash = hash_item->valuestring;
    char dest[600];
    snprintf(dest, sizeof(dest), "%s/assets/objects/%c%c/%s", mcdir, hash[0],
             hash[1], hash);
    if (access(dest, F_OK) == 0)
      already++;
    else
      need_dl++;
  }

  DlTask *atasks = malloc((need_dl + 1) * sizeof(DlTask));
  if (!atasks) {
    cJSON_Delete(ai_root);
    return;
  }
  int ac = 0;
  cJSON_ArrayForEach(obj_item, objects) {
    cJSON *hash_item = cJSON_GetObjectItem(obj_item, "hash");
    if (!hash_item || !cJSON_IsString(hash_item))
      continue;
    const char *hash = hash_item->valuestring;
    char first2[3] = {hash[0], hash[1], '\0'};
    char dest[600];
    snprintf(dest, sizeof(dest), "%s/assets/objects/%s/%s", mcdir, first2, hash);
    if (access(dest, F_OK) == 0)
      continue;

    snprintf(atasks[ac].url, sizeof(atasks[ac].url),
             "https://resources.download.minecraft.net/%s/%s", first2, hash);
    snprintf(atasks[ac].dest, sizeof(atasks[ac].dest), "%s", dest);
    atasks[ac].dest[sizeof(atasks[ac].dest) - 1] = '\0';
    snprintf(atasks[ac].label, sizeof(atasks[ac].label), "%s",
             obj_item->string ? obj_item->string : hash);
    ac++;
  }

  if (ac > 0) {
    log_step(LOG_INFO, "Downloading assets");
    log_phase(LOG_INFO, B("%d") " need to download, " B("%d") " already cached",
              ac, already);
    dl_parallel(atasks, ac, threads);
    // 只保留最后一轮仍失败的条目；中间轮失败但后来成功的不能进最终列表
    char **asset_fail = NULL;
    int asset_fc = 0;
    for (int rtry = 0; rtry < MAX_RETRIES && !g_cancel; rtry++) {
      char **round_fail = NULL;
      int round_fc = 0;
      int f = retry_failed(atasks, ac, threads, &round_fail, &round_fc);
      if (g_cancel) {
        for (int i = 0; i < round_fc; i++)
          free(round_fail[i]);
        free(round_fail);
        break;
      }
      for (int i = 0; i < asset_fc; i++)
        free(asset_fail[i]);
      free(asset_fail);
      asset_fail = round_fail;
      asset_fc = round_fc;
      if (f == 0)
        break;
    }
    if (asset_fc > 0) {
      char **nf = realloc(*failed, (*failed_count + asset_fc) * sizeof(char *));
      if (!nf) {
        for (int i = 0; i < asset_fc; i++)
          free(asset_fail[i]);
        log_step(LOG_WARN, "warning: failed to record " B("%d") " asset failure(s)",
                 asset_fc);
      } else {
        *failed = nf;
        for (int i = 0; i < asset_fc; i++)
          (*failed)[(*failed_count)++] = asset_fail[i];
      }
    }
    free(asset_fail);
  } else {
    log_step(LOG_INFO, "Assets already cached: " B("%d") " files", already);
  }

  free(atasks);
  cJSON_Delete(ai_root);
}
