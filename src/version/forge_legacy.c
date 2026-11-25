#define _GNU_SOURCE
// forge_legacy.c — 旧版 Forge（1.7.10–1.12.2）安装主流程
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

#include "common/json.h"
#include "common/log.h"

void do_legacy_forge_install(ConfigState *cstate, const char *mc_version,
                             const char *vanilla_url, const char *custom_name,
                             const char *modloader, const char *type,
                             const ForgeConfig *fcfg,
                             const char *forge_version) {
  (void)modloader;
  (void)type;
  struct sigaction sa = {.sa_handler = on_sigint, .sa_flags = 0};
  sigemptyset(&sa.sa_mask);
  sigaction(SIGINT, &sa, NULL);
  g_cancel = 0;
  endwin();

  int num_threads = atoi(cstate->items[6].value);
  if (num_threads < 1)
    num_threads = 96;
  char *mcdir = cstate->items[2].value;

  int asset_threads = atoi(cstate->items[7].value);
  if (asset_threads < 1)
    asset_threads = 96;

  // 收尾行据此三态打印：0 = 成功，1 = 用户取消，2 = 失败
  int rc = 0;

  log_task_open(LOG_INFO, "Installing " B("%s") " (%s / forge legacy)",
                custom_name, mc_version);
  log_note("Threads: " B("%d") " (libs) / " B("%d") " (assets)", num_threads,
           asset_threads);

  // 创建版本目录
  char version_dir[512];
  snprintf(version_dir, sizeof(version_dir), "%s/versions/%s", mcdir,
           custom_name);
  mkdir(version_dir, 0755);

  char json_path[600];
  snprintf(json_path, sizeof(json_path), "%s/%s.json", version_dir,
           custom_name);

  cJSON *vanilla =
      NULL; // 原版 JSON，Phase 2 解析，Phase 4 合并，clean_tasks 释放
  cJSON *install_profile = NULL; // Phase 1 解析，done 统一释放
  int vi_owned = 0;              // version_info 是否来自独立的 version.json

  // ---- Phase 0: 确认 forge 版本（已在 install_page 中预选） ----
  char *chosen_forge_ver = NULL;
  if (forge_version && forge_version[0]) {
    chosen_forge_ver = strdup(forge_version);
  }
  if (!chosen_forge_ver) {
    log_step(LOG_ERR, "ERROR: no forge version specified");
    rc = 2;
    goto done;
  }

  // 构建 Maven 路径
  char group_path[256];
  snprintf(group_path, sizeof(group_path), "%s", fcfg->group_id);
  for (char *p = group_path; *p; p++)
    if (*p == '.')
      *p = '/';

  // ---- Phase 1: 下载 installer jar 并提取 install_profile.json ----
  char installer_path[600];
  if (forge_download_installer(fcfg, group_path, chosen_forge_ver,
                               "/tmp/tmcl_forge_legacy_installer_",
                               installer_path, sizeof(installer_path)) != 0) {
    rc = 2;
    goto done;
  }

  log_step(LOG_INFO, "Extracting " B("install_profile.json"));
  install_profile = forge_extract_install_profile(installer_path);
  if (!install_profile) {
    remove(installer_path);
    rc = 2;
    goto done;
  }

  cJSON *version_info = cJSON_GetObjectItem(install_profile, "versionInfo");

  // 新版 legacy installer（如 Forge 1.12.2 的 2025 重发版）不再内嵌
  // versionInfo，改为用 "json" 指向 jar 内的独立 version.json
  if (!version_info) {
    cJSON *jpath = cJSON_GetObjectItem(install_profile, "json");
    if (jpath && cJSON_IsString(jpath)) {
      const char *inner_path = jpath->valuestring;
      while (*inner_path == '/')
        inner_path++;
      log_step(LOG_INFO, "Extracting " B("%s") " from installer", inner_path);
      char vext[1536];
      snprintf(vext, sizeof(vext), "unzip -p '%s' '%s' 2>/dev/null",
               installer_path, inner_path);
      FILE *vp = popen(vext, "r");
      if (vp) {
        char *ver_raw = NULL;
        size_t vcap = 0, vlen = 0;
        char vchunk[4096];
        while (fgets(vchunk, sizeof(vchunk), vp)) {
          size_t vcl = strlen(vchunk);
          if (vlen + vcl + 1 > vcap) {
            vcap = vcap ? vcap * 2 : 16384;
            void *nv = realloc(ver_raw, vcap);
            if (!nv) {
              free(ver_raw);
              ver_raw = NULL;
              break;
            }
            ver_raw = nv;
          }
          memcpy(ver_raw + vlen, vchunk, vcl);
          vlen += vcl;
          ver_raw[vlen] = '\0';
        }
        pclose(vp);
        if (ver_raw) {
          version_info = cJSON_Parse(ver_raw);
          free(ver_raw);
          if (version_info)
            vi_owned = 1;
        }
      }
    }
  }

  remove(installer_path);

  if (!version_info) {
    log_step(LOG_ERR, "ERROR: install_profile.json missing 'versionInfo'");
    rc = 2;
    goto done;
  }

  // ---- Phase 2: 下载原版 JSON（仅用于解析，不写入 versions 目录） ----
  log_step(LOG_INFO, "Downloading vanilla JSON for " B("%s"), mc_version);
  {
    char tmp_vanilla[600];
    snprintf(tmp_vanilla, sizeof(tmp_vanilla), "/tmp/tmcl_vanilla_%s.json",
             mc_version);
    if (dl_one(vanilla_url, tmp_vanilla, "vanilla JSON") != 0) {
      log_step(LOG_ERR, "ERROR: failed to download vanilla JSON");
      rc = 2;
      goto done;
    }

    vanilla = json_read_file(tmp_vanilla);
    remove(tmp_vanilla);
    if (!vanilla) {
      log_step(LOG_ERR, "ERROR: failed to parse vanilla JSON");
      rc = 2;
      goto done;
    }
  }

  // ---- Phase 3: 收集并下载所有文件 ----

  // 构建下载任务数组
  DlTask *tasks = malloc(8192 * sizeof(DlTask));
  if (!tasks) {
    cJSON_Delete(vanilla);
    log_step(LOG_ERR, "ERROR: out of memory");
    rc = 2;
    goto done;
  }
  int tcount = 0;

  // a) 原版 libraries（从 vanilla JSON）
  cJSON *v_libs = cJSON_GetObjectItem(vanilla, "libraries");
  if (v_libs && cJSON_IsArray(v_libs)) {
    cJSON *lib;
    cJSON_ArrayForEach(lib, v_libs) {
      if (!lib_rules_ok(cJSON_GetObjectItem(lib, "rules")))
        continue;
      DlTask *t = &tasks[tcount];
      if (build_lib_task(t, lib, mcdir))
        tcount++;
      // 处理旧版 MC（1.7.10 等）的 downloads.classifiers 原生库：
      // 原版 JSON 中，原生库使用 downloads.classifiers 指定各平台的 jar，
      // 而非在 name/maven 坐标中包含 classifier。需为 native jars
      // 创建下载任务。
      {
        cJSON *dl = cJSON_GetObjectItem(lib, "downloads");
        cJSON *clsfrs = dl ? cJSON_GetObjectItem(dl, "classifiers") : NULL;
        if (clsfrs && cJSON_IsObject(clsfrs)) {
          cJSON *clsfr = clsfrs->child;
          while (clsfr) {
            if (cJSON_IsObject(clsfr) &&
                strncmp(clsfr->string, "natives-", 8) == 0) {
              cJSON *cl_path = cJSON_GetObjectItem(clsfr, "path");
              cJSON *cl_url = cJSON_GetObjectItem(clsfr, "url");
              if (cl_path && cJSON_IsString(cl_path) && cl_url &&
                  cJSON_IsString(cl_url)) {
                DlTask *nt = &tasks[tcount];
                snprintf(nt->dest, sizeof(nt->dest), "%s/libraries/%s", mcdir,
                         cl_path->valuestring);
                snprintf(nt->url, sizeof(nt->url), "%s", cl_url->valuestring);
                snprintf(nt->label, sizeof(nt->label), "[natives] %s",
                         cl_path->valuestring);
                tcount++;
              }
            }
            clsfr = clsfr->next;
          }
        }
      }
    }
  }
  int vanilla_lib_count = tcount;

  // b) Forge libraries（从 install_profile 的 versionInfo.libraries）
  cJSON *vi_libs = cJSON_GetObjectItem(version_info, "libraries");
  if (vi_libs && cJSON_IsArray(vi_libs)) {
    cJSON *lib;
    cJSON_ArrayForEach(lib, vi_libs) {
      // 旧版 Forge 的 universal jar 在 Maven 上带有 -universal 后缀，
      // 但 install_profile.json 的 library name 可能不含 :universal classifier
      {
        cJSON *nm = cJSON_GetObjectItem(lib, "name");
        if (nm && cJSON_IsString(nm)) {
          const char *ns = nm->valuestring;
          int colons = 0;
          for (const char *p = ns; *p; p++)
            if (*p == ':')
              colons++;
          if (colons == 2 &&
              strncmp(ns, "net.minecraftforge:forge:", 24) == 0) {
            char newname[256];
            snprintf(newname, sizeof(newname), "%s:universal", ns);
            cJSON_ReplaceItemInObject(lib, "name", cJSON_CreateString(newname));
            // 2025 重发版的 downloads.artifact.url 为空，回退到 name 坐标时
            // 需要显式指定 Forge Maven，否则会落到 Mojang libraries
            cJSON_DeleteItemFromObject(lib, "url");
            cJSON_AddStringToObject(lib, "url",
                                    "https://maven.minecraftforge.net/");
          }
        }
      }
      DlTask *t = &tasks[tcount];
      if (build_lib_task(t, lib, mcdir))
        tcount++;
    }
  }
  int forge_lib_count = tcount - vanilla_lib_count;
  log_step(LOG_INFO, B("%d") " vanilla + " B("%d") " forge = " B("%d")
                      " libraries",
           vanilla_lib_count, forge_lib_count, tcount);

  // c) 原版 client.jar（放到当前版本目录，命名为 custom_name.jar）
  {
    char client_jar_path[600];
    snprintf(client_jar_path, sizeof(client_jar_path), "%s/%s.jar", version_dir,
             custom_name);
    cJSON *downloads = cJSON_GetObjectItem(vanilla, "downloads");
    if (downloads) {
      cJSON *client = cJSON_GetObjectItem(downloads, "client");
      if (client) {
        cJSON *jar_url = cJSON_GetObjectItem(client, "url");
        if (jar_url && cJSON_IsString(jar_url)) {
          snprintf(tasks[tcount].url, sizeof(tasks[tcount].url), "%s",
                   jar_url->valuestring);
          snprintf(tasks[tcount].dest, sizeof(tasks[tcount].dest), "%s",
                   client_jar_path);
          snprintf(tasks[tcount].label, sizeof(tasks[tcount].label),
                   "vanilla client.jar");
          tcount++;
        }
      }
    }
  }

  // d) Asset index
  char ai_path[512] = {0};
  {
    cJSON *assetIndex = cJSON_GetObjectItem(vanilla, "assetIndex");
    if (assetIndex) {
      cJSON *ai_u = cJSON_GetObjectItem(assetIndex, "url");
      cJSON *ai_id = cJSON_GetObjectItem(assetIndex, "id");
      if (ai_u && cJSON_IsString(ai_u) && ai_id && cJSON_IsString(ai_id)) {
        snprintf(ai_path, sizeof(ai_path), "%s/assets/indexes/%s.json", mcdir,
                 ai_id->valuestring);
        snprintf(tasks[tcount].url, sizeof(tasks[tcount].url), "%s",
                 ai_u->valuestring);
        snprintf(tasks[tcount].dest, sizeof(tasks[tcount].dest), "%s", ai_path);
        snprintf(tasks[tcount].label, sizeof(tasks[tcount].label),
                 "asset index");
        tcount++;
      }
    }
  }

  // ---- Phase 3b: 并行下载 ----
  log_step(LOG_INFO, "Downloading " B("%d") " libraries", tcount);
  dl_parallel(tasks, tcount, 8);

  // 重试失败
  char **failed_names = NULL;
  int failed_count = 0;
  if (g_cancel) {
    log_step(LOG_WARN, "warning: cancelled by user, skipping retries");
    rc = 1;
    goto clean_tasks;
  }
  for (int rtry = 0; rtry < MAX_RETRIES && !g_cancel; rtry++) {
    int f = retry_failed(tasks, tcount, 8, &failed_names, &failed_count);
    if (f == 0)
      break;
  }

  if (failed_count > 0 && !g_cancel) {
    log_step(LOG_ERR, "ERROR: " B("%d") " file(s) failed to download",
             failed_count);
    for (int i = 0; i < failed_count; i++) {
      log_phase(LOG_ERR, "%s", failed_names[i]);
      free(failed_names[i]);
    }
    free(failed_names);
    failed_names = NULL;
    failed_count = 0;
    rc = 2;
  }
  // ---- Phase 3c: 提取原生库 (.so/.dll/.dylib) 到 versions/<name>/natives/
  // ----
  {
    char ndir[1024]; // version_dir(511) + "/natives"(8) + NUL = 520
    snprintf(ndir, sizeof(ndir), "%s/natives", version_dir);
    mkdir(ndir, 0755);
    int extracted = 0;
    for (int i = 0; i < tcount; i++) {
      if (tasks[i].result != 0)
        continue;
      if (strstr(tasks[i].dest, "natives-") != NULL) {
        char cmd[4096]; // dest(1023) + ndir(1023) + 命令字面量
        snprintf(
            cmd, sizeof(cmd),
            "unzip -q -j -o '%s' '*.so' '*.dll' '*.dylib' -d '%s' 2>/dev/null",
            tasks[i].dest, ndir);
        if (!extracted) {
          log_step(LOG_INFO, "Extracting native libraries");
          extracted = 1;
        }
        log_phase(LOG_INFO, "%s", tasks[i].label);
        if (system(cmd) != 0) {
          log_phase(LOG_WARN, "warning: native extraction failed for " B("%s"),
                    tasks[i].label);
        }
      }
    }
  }

  // ---- Phase 4: 合并原版 + Forge 生成自包含版本 JSON（无 inheritsFrom） ----
  if (!g_cancel) {
    log_step(LOG_INFO, "Writing self-contained version JSON");
    // 以原版 vanilla JSON 为基础
    cJSON_ReplaceItemInObject(vanilla, "id", cJSON_CreateString(custom_name));
    // 从 forge versionInfo 覆盖 mainClass
    {
      cJSON *fmc = cJSON_GetObjectItem(version_info, "mainClass");
      if (fmc && cJSON_IsString(fmc)) {
        cJSON_ReplaceItemInObject(vanilla, "mainClass",
                                  cJSON_CreateString(fmc->valuestring));
      }
    }
    // 从 forge versionInfo 覆盖 minecraftArguments
    {
      cJSON *fma = cJSON_GetObjectItem(version_info, "minecraftArguments");
      if (fma && cJSON_IsString(fma)) {
        cJSON_ReplaceItemInObject(vanilla, "minecraftArguments",
                                  cJSON_CreateString(fma->valuestring));
      }
    }
    // 合并 libraries：forge 优先，按 group:artifact 去重
    {
      cJSON *vlibs = cJSON_GetObjectItem(vanilla, "libraries");
      cJSON *flibs = cJSON_GetObjectItem(version_info, "libraries");
      if (flibs && cJSON_IsArray(flibs) && vlibs && cJSON_IsArray(vlibs)) {
        // 1) 先从 forge 库列表构建新数组（forge 版本优先）
        cJSON *merged = cJSON_Duplicate(flibs, 1);
        // 2) 添加原版库中与 forge 不冲突的（按 group:artifact 匹配）
        cJSON *vl;
        cJSON_ArrayForEach(vl, vlibs) {
          cJSON *vn = cJSON_GetObjectItem(vl, "name");
          if (!vn || !cJSON_IsString(vn))
            continue;
          // 提取 group:artifact（忽略版本）
          const char *vfull = vn->valuestring;
          const char *last_colon = strrchr(vfull, ':');
          if (!last_colon)
            continue;
          size_t ga_len = (size_t)(last_colon - vfull);
          // 检查是否与任何 forge 库的 group:artifact 冲突
          int dup = 0;
          cJSON *fl;
          cJSON_ArrayForEach(fl, flibs) {
            cJSON *fn = cJSON_GetObjectItem(fl, "name");
            if (!fn || !cJSON_IsString(fn))
              continue;
            const char *ffull = fn->valuestring;
            const char *flast = strrchr(ffull, ':');
            if (flast && (size_t)(flast - ffull) == ga_len &&
                strncmp(vfull, ffull, ga_len) == 0) {
              dup = 1;
              break;
            }
          }
          if (!dup) {
            cJSON_AddItemToArray(merged, cJSON_Duplicate(vl, 1));
          }
        }
        // 3) 替换原版 libraries 为合并结果
        cJSON_ReplaceItemInObject(vanilla, "libraries", merged);
      }
    }
    // 移除 inheritsFrom
    cJSON_DeleteItemFromObject(vanilla, "inheritsFrom");
    // 添加 forge 元数据
    {
      cJSON *forge_meta = cJSON_CreateObject();
      cJSON_AddStringToObject(forge_meta, "version", chosen_forge_ver);
      cJSON_AddItemToObject(vanilla, "forge", forge_meta);
    }
    // 添加 gameVersion 供 init_versions 版本扫描时检测
    cJSON_AddStringToObject(vanilla, "gameVersion", mc_version);
    // 写入文件
    json_write_file(json_path, vanilla);
  }

  // ---- Phase 5: 下载 assets ----
  if (ai_path[0] && !g_cancel)
    download_assets(mcdir, ai_path, asset_threads, &failed_names,
                    &failed_count);

clean_tasks:
  cJSON_Delete(vanilla);
  free(tasks);

  // 打印失败总结
  if (failed_count > 0 && !g_cancel) {
    log_step(LOG_ERR, "ERROR: " B("%d") " file(s) failed to download",
             failed_count);
    for (int i = 0; i < failed_count; i++) {
      log_phase(LOG_ERR, "%s", failed_names[i]);
      free(failed_names[i]);
    }
    free(failed_names);
    log_note("run the installer again to retry missing files");
    rc = 2;
  }

done:
  if (vi_owned)
    cJSON_Delete(version_info);
  cJSON_Delete(install_profile);
  free(chosen_forge_ver);

  // 收尾行三态：完成 / 失败 / 取消
  if (g_cancel && rc != 2)
    log_task(LOG_WARN, "Installation cancelled: " B("%s"), custom_name);
  else if (rc != 0 || g_cancel)
    log_task(LOG_ERR, "ERROR: Installation failed: " B("%s"), custom_name);
  else
    log_task(LOG_OK, "Installation complete: " B("%s"), custom_name);

  printf("Press Enter to return...\n");
  while (getchar() != '\n') {
  }

  sa.sa_handler = SIG_DFL;
  sigaction(SIGINT, &sa, NULL);
}
