#define _GNU_SOURCE
// install_vanilla.c — vanilla / Fabric 安装主流程
#include "install_internal.h"
#include <cjson/cJSON.h>
#include <errno.h>
#include <ncurses.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "common/http.h"
#include "common/json.h"

void do_install(ConfigState *cstate, const char *version_id,
                       const char *version_url, const char *custom_name,
                       const char *modloader, const char *type,
                       const char *fabric_loader_ver) {
  struct sigaction sa = {.sa_handler = on_sigint, .sa_flags = 0};
  sigemptyset(&sa.sa_mask);
  sigaction(SIGINT, &sa, NULL);
  g_cancel = 0;
  endwin();

  int num_threads = atoi(cstate->items[6].value);
  if (num_threads < 1)
    num_threads = 96;
  int asset_threads = atoi(cstate->items[7].value);
  if (asset_threads < 1)
    asset_threads = 96;
  char *mcdir = cstate->items[2].value;

  // Fabric 安装：使用用户选择的 loader 版本构建 profile JSON URL
  char *fabric_url = NULL;
  if (strcmp(modloader, "fabric") == 0) {
    if (!fabric_loader_ver || !fabric_loader_ver[0]) {
      printf("ERROR: No Fabric loader version selected for %s\n", version_id);
      goto done;
    }
    asprintf(&fabric_url,
             "https://meta.fabricmc.net/v2/versions/loader/%s/%s/profile/json",
             version_id, fabric_loader_ver);
  }

  printf("\n=== Installing %s (%s) ===\n", custom_name, version_id);
  printf("    Threads: %d (libs) / %d (assets)\n\n", num_threads,
         asset_threads);

  char version_dir[512];
  snprintf(version_dir, sizeof(version_dir), "%s/versions/%s", mcdir,
           custom_name);
  mkdir(version_dir, 0755);

  // 1) 下载原版版本 JSON（作为基础）
  char json_path[600];
  snprintf(json_path, sizeof(json_path), "%s/%s.json", version_dir,
           custom_name);
  if (dl_one(version_url, json_path, "version JSON") != 0) {
    printf("\nFailed to download version JSON. Aborting.\n");
    free(fabric_url);
    goto done;
  }

  // 对于 Fabric：下载 Fabric profile JSON，合并到原版 JSON 中，
  // 生成自包含的 JSON（CMCL 风格：无 inheritsFrom，mainClass 直接指向 Fabric）
  if (strcmp(modloader, "fabric") == 0) {
    // loader 版本已由用户在安装前选择
    char loader_ver[64];
    snprintf(loader_ver, sizeof(loader_ver), "%s",
             fabric_loader_ver ? fabric_loader_ver : "unknown");

    // 下载 Fabric profile JSON 到内存
    char *fabric_raw = http_get_memory(fabric_url, NULL, NULL);
    free(fabric_url);
    fabric_url = NULL;

    cJSON *fprofile = NULL;
    if (fabric_raw) {
      fprofile = cJSON_Parse(fabric_raw);
      free(fabric_raw);
    }
    if (!fprofile) {
      printf("ERROR: Failed to parse Fabric profile JSON.\n");
      goto done;
    }

    // 读取已下载的原版 JSON
    cJSON *vanilla = json_read_file(json_path);
    if (!vanilla) {
      printf("ERROR: Failed to parse vanilla JSON.\n");
      cJSON_Delete(fprofile);
      goto done;
    }

    // --- 合并操作 ---
    // a) 改 mainClass
    cJSON *fb_main = cJSON_GetObjectItem(fprofile, "mainClass");
    if (fb_main && cJSON_IsString(fb_main)) {
      cJSON_DeleteItemFromObject(vanilla, "mainClass");
      cJSON_AddStringToObject(vanilla, "mainClass", fb_main->valuestring);
    }

    // b) 去重 + 追加 Fabric libraries
    // Fabric 带了自己的 ASM 等库，如果原版已有同名 library（同
    // groupId:artifactId）， 移除原版的旧版本，否则 Fabric Loader
    // 检测到重复类会拒绝启动
    cJSON *fb_libs = cJSON_GetObjectItem(fprofile, "libraries");
    cJSON *v_libs = cJSON_GetObjectItem(vanilla, "libraries");
    if (fb_libs && cJSON_IsArray(fb_libs) && v_libs && cJSON_IsArray(v_libs)) {
      // 先收集 Fabric libraries 的 groupId:artifactId
      int fb_count = cJSON_GetArraySize(fb_libs);
      char **fb_ga = malloc(fb_count * sizeof(char *));
      for (int i = 0; i < fb_count; i++) {
        fb_ga[i] = NULL;
        cJSON *lib = cJSON_GetArrayItem(fb_libs, i);
        cJSON *nm = cJSON_GetObjectItem(lib, "name");
        if (nm && cJSON_IsString(nm)) {
          char *ns = strdup(nm->valuestring);
          char *first_colon = strchr(ns, ':');
          if (first_colon) {
            char *second_colon = strchr(first_colon + 1, ':');
            if (second_colon)
              *second_colon = '\0'; // 截断到 groupId:artifactId
          }
          fb_ga[i] = ns;
        }
      }
      // 移除原版中重复的 library（从后往前遍历以免索引错位）
      int v_count = cJSON_GetArraySize(v_libs);
      for (int i = v_count - 1; i >= 0; i--) {
        cJSON *lib = cJSON_GetArrayItem(v_libs, i);
        cJSON *nm = cJSON_GetObjectItem(lib, "name");
        if (nm && cJSON_IsString(nm)) {
          char *ns = strdup(nm->valuestring);
          char *fc = strchr(ns, ':');
          if (fc) {
            char *sc = strchr(fc + 1, ':');
            if (sc)
              *sc = '\0';
          }
          for (int j = 0; j < fb_count; j++) {
            if (fb_ga[j] && strcmp(ns, fb_ga[j]) == 0) {
              cJSON_DeleteItemFromArray(v_libs, i);
              break;
            }
          }
          free(ns);
        }
      }
      for (int i = 0; i < fb_count; i++)
        free(fb_ga[i]);
      free(fb_ga);
      // 追加 Fabric libraries
      cJSON *lib;
      cJSON_ArrayForEach(lib, fb_libs) {
        cJSON_AddItemToArray(v_libs, cJSON_Duplicate(lib, 1));
      }
    }

    // c) 合并 arguments（Fabric 可能有额外的 JVM 参数，跳过 -DFabric.*）
    cJSON *fb_args = cJSON_GetObjectItem(fprofile, "arguments");
    cJSON *v_args = cJSON_GetObjectItem(vanilla, "arguments");
    if (fb_args && v_args) {
      cJSON *fb_jvm = cJSON_GetObjectItem(fb_args, "jvm");
      cJSON *v_jvm = cJSON_GetObjectItem(v_args, "jvm");
      if (fb_jvm && cJSON_IsArray(fb_jvm) && v_jvm && cJSON_IsArray(v_jvm)) {
        cJSON *jv;
        cJSON_ArrayForEach(jv, fb_jvm) {
          if (cJSON_IsString(jv)) {
            if (strncmp(jv->valuestring, "-DFabric", 8) == 0)
              continue;
          }
          cJSON_AddItemToArray(v_jvm, cJSON_Duplicate(jv, 1));
        }
      }
    }

    // d) 添加元数据（init_versions 用 fabric / gameVersion 字段检测）
    cJSON_AddStringToObject(vanilla, "gameVersion", version_id);
    cJSON *fabric_meta = cJSON_CreateObject();
    cJSON_AddStringToObject(fabric_meta, "loaderVersion",
                            loader_ver[0] ? loader_ver : "unknown");
    cJSON_AddItemToObject(vanilla, "fabric", fabric_meta);

    // e) 移除 inheritsFrom（现在是自包含 JSON）
    cJSON_DeleteItemFromObject(vanilla, "inheritsFrom");

    // f) 改 id
    cJSON_DeleteItemFromObject(vanilla, "id");
    cJSON_AddStringToObject(vanilla, "id", custom_name);

    // 写回合并后的 JSON
    json_write_file(json_path, vanilla);
    printf("  OK  merged Fabric + vanilla JSON\n");

    cJSON_Delete(vanilla);
    cJSON_Delete(fprofile);
  } else {
    free(fabric_url);
  }
  fabric_url = NULL;

  // 2) 解析版本 JSON（原版为直接下载的，Fabric 为合并后的自包含 JSON）
  cJSON *root = json_read_file(json_path);
  if (!root) {
    printf("Failed to parse version JSON.\n");
    goto done;
  }

  // ---- Phase 1: 收集所有下载任务 ----
  DlTask *tasks = malloc(8192 * sizeof(DlTask));
  int tcount = 0;
  // 8192 slots is far beyond practical max (~200 files), so no bounds check
  // needed

  // a) client.jar（合并后的 JSON 自带 downloads.client）
  cJSON *downloads = cJSON_GetObjectItem(root, "downloads");
  if (downloads) {
    cJSON *client = cJSON_GetObjectItem(downloads, "client");
    if (client) {
      cJSON *jar_url = cJSON_GetObjectItem(client, "url");
      if (jar_url && cJSON_IsString(jar_url)) {
        snprintf(tasks[tcount].url, sizeof(tasks[tcount].url), "%s",
                 jar_url->valuestring);
        snprintf(tasks[tcount].dest, sizeof(tasks[tcount].dest), "%s/%s.jar",
                 version_dir, custom_name);
        snprintf(tasks[tcount].label, sizeof(tasks[tcount].label),
                 "client.jar");
        tcount++;
      }
    }
  }

  // b) libraries（合并后的 JSON 已包含 vanilla + Fabric 全部 libraries）
  cJSON *libraries = cJSON_GetObjectItem(root, "libraries");
  int lib_match = 0;
  if (libraries && cJSON_IsArray(libraries)) {
    cJSON *lib;
    cJSON_ArrayForEach(lib, libraries) {
      cJSON *rules = cJSON_GetObjectItem(lib, "rules");
      if (lib_rules_ok(rules))
        lib_match++;
    }

    int cur = 0;
    cJSON_ArrayForEach(lib, libraries) {
      cJSON *rules = cJSON_GetObjectItem(lib, "rules");
      if (!lib_rules_ok(rules))
        continue;
      cur++;
      DlTask *t = &tasks[tcount];
      if (build_lib_task(t, lib, mcdir)) {
        char lbl[350]; // 前缀(≤26) + label(299) 最坏 326
        snprintf(lbl, sizeof(lbl), "[%d/%d] %s", cur, lib_match, t->label);
        snprintf(t->label, sizeof(t->label), "%.*s",
                 (int)sizeof(t->label) - 1, lbl); // lbl 可长于 label，按 label 容量截断
        tcount++;
      }
    }
  }

  // c) asset index（合并后的 JSON 自带 assetIndex）
  char ai_url[1024] = {0};
  char ai_path[512] = {0};
  cJSON *assetIndex = cJSON_GetObjectItem(root, "assetIndex");
  if (assetIndex) {
    cJSON *ai_u = cJSON_GetObjectItem(assetIndex, "url");
    cJSON *ai_id = cJSON_GetObjectItem(assetIndex, "id");
    if (ai_u && cJSON_IsString(ai_u) && ai_id && cJSON_IsString(ai_id)) {
      snprintf(ai_url, sizeof(ai_url), "%s", ai_u->valuestring);
      snprintf(ai_path, sizeof(ai_path), "%s/assets/indexes/%s.json", mcdir,
               ai_id->valuestring);
      snprintf(tasks[tcount].url, sizeof(tasks[tcount].url), "%s", ai_url);
      snprintf(tasks[tcount].dest, sizeof(tasks[tcount].dest), "%s", ai_path);
      snprintf(tasks[tcount].label, sizeof(tasks[tcount].label), "asset index");
      tcount++;
    }
  }

  // ---- Phase 2: 并行下载 ----
  printf("  Downloading %d files...\n\n", tcount);
  dl_parallel(tasks, tcount, num_threads);

  // 重试失败的文件（最多 MAX_RETRIES 次）
  cJSON_Delete(root);
  root = NULL;
  char **failed_names = NULL;
  int failed_count = 0;
  if (g_cancel) {
    printf("\n  Cancelled by user, skipping retries.\n");
    goto cancelled;
  }
  for (int rtry = 0; rtry < MAX_RETRIES && !g_cancel; rtry++) {
    int f = retry_failed(tasks, tcount, 8, &failed_names, &failed_count);
    if (f == 0)
      break;
  }

  // ---- Phase 3: 下载 asset 文件 ----
  if (ai_path[0] && !g_cancel)
    download_assets(mcdir, ai_path, asset_threads, &failed_names,
                    &failed_count);

  free(tasks);

cancelled:
  // ---- 打印失败总结 ----
  if (failed_count > 0 && !g_cancel) {
    printf("\n=== %d file(s) failed to download ===\n\n", failed_count);
    for (int i = 0; i < failed_count; i++) {
      printf("  FAILED: %s\n", failed_names[i]);
      free(failed_names[i]);
    }
    free(failed_names);
    printf("\nYou may run the installer again to retry missing files.\n");
  }

  printf("\n=== Installation complete: %s ===\n", custom_name);
  if (g_cancel)
    printf("  (cancelled by user)\n");
  printf("Press Enter to return...\n");
  while (getchar() != '\n') {
  }

done:
  if (root)
    cJSON_Delete(root);
  sa.sa_handler = SIG_DFL;
  sigaction(SIGINT, &sa, NULL);
}
