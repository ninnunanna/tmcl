#define _GNU_SOURCE
// forge_modern.c — Forge/NeoForge 现代安装主流程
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

#include "common/file.h"
#include "common/http.h"
#include "common/json.h"

// Forge processor 执行期间，installer jar 和 MC 版本信息
char g_installer_path[1024];
char g_mc_version[64];

// ======================== Forge/NeoForge 安装主函数 ========================
//
// 未来工作——BMCLAPI 镜像支持：
// 当用户配置的 download_cource（cstate->items[4]）为 "BMCLAPI" 时，
// 应将 Maven base 替换为 https://bmclapi2.bangbang93.com/maven/ 以加速下载。
// 当前使用官方 Maven（maven.minecraftforge.net / maven.neoforged.net），
// 对于中国大陆用户可能较慢，后续可参照普通安装中 BMCLAPI 下载源的实现方式。
void do_forge_install(ConfigState *cstate, const char *mc_version,
                      const char *vanilla_url, const char *custom_name,
                      const char *modloader, const char *type,
                      const ForgeConfig *fcfg, const char *forge_version) {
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

  printf("\n=== Installing %s (%s / %s) ===\n", custom_name, mc_version,
         fcfg->artifact_id);
  printf("    Threads: %d (libs) / %d (assets)\n\n", num_threads,
         asset_threads);

  // 创建版本目录
  char version_dir[512];
  snprintf(version_dir, sizeof(version_dir), "%s/versions/%s", mcdir,
           custom_name);
  mkdir(version_dir, 0755);

  char json_path[600];
  snprintf(json_path, sizeof(json_path), "%s/%s.json", version_dir,
           custom_name);

  // 构建 Maven 路径：将 group_id 中的 . 替换为 /（供 Phase 0/1 使用）
  char group_path[256];
  snprintf(group_path, sizeof(group_path), "%s", fcfg->group_id);
  for (char *p = group_path; *p; p++)
    if (*p == '.')
      *p = '/';

  // ---- Phase 0: 确定 Forge/NeoForge 版本 ----
  char *chosen_forge_ver = NULL;
  if (forge_version && forge_version[0]) {
    // 版本已在 install_page 中预先选定
    chosen_forge_ver = strdup(forge_version);
    if (!chosen_forge_ver)
      goto done;
    printf("  %s version: %s (pre-selected)\n", fcfg->artifact_id,
           chosen_forge_ver);
  } else {
    // 拉取 Maven metadata，让用户选择版本
    char meta_url[1024];
    snprintf(meta_url, sizeof(meta_url), "https://%s/%s/%s/maven-metadata.xml",
             fcfg->maven_base, group_path, fcfg->artifact_id);

    printf("  Fetching %s versions...\n", fcfg->artifact_id);
    HttpOpts opts = {0};
    if (http_download_file(meta_url, "/tmp/tmcl_forge_meta.xml", &opts) !=
        HTTP_OK) {
      printf("ERROR: Failed to fetch Maven metadata.\n");
      goto done;
    }

    char *mdata = file_read_all("/tmp/tmcl_forge_meta.xml");
    if (!mdata) {
      remove("/tmp/tmcl_forge_meta.xml");
      printf("ERROR: Failed to read Maven metadata.\n");
      goto done;
    }

    int fver_count = 0;
    char **fversions = parse_maven_xml(
        mdata, mc_version, &fver_count,
        /*neoforge_mode=*/(strcmp(modloader, "neoforge") == 0), type);
    free(mdata);
    remove("/tmp/tmcl_forge_meta.xml");
    if (!fversions || fver_count == 0) {
      printf("ERROR: No %s versions found for MC %s\n", fcfg->artifact_id,
             mc_version);
      goto done;
    }

    chosen_forge_ver = pick_forge_version(fversions, fver_count, fcfg);
    for (int i = 0; i < fver_count; i++)
      free(fversions[i]);
    free(fversions);
    if (!chosen_forge_ver) {
      printf("  Cancelled by user.\n");
      goto done;
    }
    printf("  Selected: %s %s\n", fcfg->artifact_id, chosen_forge_ver);
  }

  // ---- Phase 1: 下载 installer jar 并提取 install_profile.json ----
  char installer_path[600];
  if (forge_download_installer(fcfg, group_path, chosen_forge_ver,
                               "/tmp/tmcl_forge_installer_",
                               installer_path, sizeof(installer_path)) != 0) {
    free(chosen_forge_ver);
    goto done;
  }
  // 保存到全局变量，供 resolve_data_value 的 {INSTALLER} / jar 内部文件提取使用
  snprintf(g_installer_path, sizeof(g_installer_path), "%s", installer_path);
  snprintf(g_mc_version, sizeof(g_mc_version), "%s", mc_version);

  printf("  Extracting install_profile.json...\n");
  cJSON *install_profile = forge_extract_install_profile(installer_path);
  if (!install_profile) {
    remove(installer_path);
    free(chosen_forge_ver);
    goto done;
  }

  cJSON *version_info = cJSON_GetObjectItem(install_profile, "versionInfo");
  cJSON *profile_libs = cJSON_GetObjectItem(install_profile, "libraries");
  cJSON *processors = cJSON_GetObjectItem(install_profile, "processors");
  cJSON *data = cJSON_GetObjectItem(install_profile, "data");
  int vi_owned = 0; // version_info 是否需要单独释放

  // 新格式（Forge 1.20+）：versionInfo 在 jar 内独立文件中，通过 "json"
  // 键指定路径
  if (!version_info) {
    cJSON *jpath = cJSON_GetObjectItem(install_profile, "json");
    if (jpath && cJSON_IsString(jpath)) {
      printf("  New installer format: extracting %s...\n", jpath->valuestring);
      // zip 内部路径不以 / 开头，去掉前导 /
      const char *inner_path = jpath->valuestring;
      while (*inner_path == '/')
        inner_path++;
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
    if (!version_info) {
      printf("ERROR: install_profile.json missing 'versionInfo'.\n");
      remove(installer_path);
      cJSON_Delete(install_profile);
      free(chosen_forge_ver);
      goto done;
    }
  }

  // ---- Phase 2: 下载原版 vanilla JSON ----
  printf("  Downloading vanilla JSON...\n");
  char vanilla_json_path[600];
  snprintf(vanilla_json_path, sizeof(vanilla_json_path),
           "/tmp/tmcl_vanilla_%s.json", mc_version);
  if (dl_one(vanilla_url, vanilla_json_path, "vanilla JSON") != 0) {
    printf("ERROR: Failed to download vanilla JSON.\n");
    goto forge_cancelled;
  }

  // 读取 vanilla JSON 到内存
  cJSON *vanilla = json_read_file(vanilla_json_path);
  if (!vanilla) {
    printf("ERROR: Failed to parse vanilla JSON.\n");
    goto forge_cancelled;
  }

  // ---- Phase 3: 收集所有下载任务 ----
  DlTask *tasks = malloc(8192 * sizeof(DlTask));
  int tcount = 0;
  // 8192 slots is far beyond practical max (~200 files), so no bounds check
  // needed

  // a) 原版 libraries（从 vanilla JSON）
  cJSON *v_libs = cJSON_GetObjectItem(vanilla, "libraries");
  int vlib_count = 0;
  if (v_libs && cJSON_IsArray(v_libs)) {
    cJSON *lib;
    cJSON_ArrayForEach(lib, v_libs) {
      if (lib_rules_ok(cJSON_GetObjectItem(lib, "rules")))
        vlib_count++;
    }
    int cur = 0;
    cJSON_ArrayForEach(lib, v_libs) {
      if (!lib_rules_ok(cJSON_GetObjectItem(lib, "rules")))
        continue;
      cur++;
      DlTask *t = &tasks[tcount];
      if (build_lib_task(t, lib, mcdir)) {
        char lbl[350]; // 前缀(≤26) + label(299) 最坏 326
        snprintf(lbl, sizeof(lbl), "[%d/%d] %s", cur, vlib_count, t->label);
        snprintf(t->label, sizeof(t->label), "%.*s",
                 (int)sizeof(t->label) - 1, lbl); // lbl 可长于 label，按 label 容量截断
        tcount++;
      }
    }
  }

  // b) 原版 client.jar
  cJSON *downloads = cJSON_GetObjectItem(vanilla, "downloads");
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
                 "vanilla client.jar");
        tcount++;
      }
    }
  }

  // c) install_profile 顶层 libraries（processor 依赖）
  if (profile_libs && cJSON_IsArray(profile_libs)) {
    cJSON *lib;
    cJSON_ArrayForEach(lib, profile_libs) {
      // 强制设置 Maven URL 为 Forge/NeoForge 的仓库
      cJSON *existing_url = cJSON_GetObjectItem(lib, "url");
      if (!existing_url || !cJSON_IsString(existing_url) ||
          !existing_url->valuestring[0]) {
        char lib_url[512];
        snprintf(lib_url, sizeof(lib_url), "https://%s/", fcfg->maven_base);
        cJSON_AddStringToObject(lib, "url", lib_url);
      }
      DlTask *t = &tasks[tcount];
      if (build_lib_task(t, lib, mcdir)) {
        char lbl[350]; // 前缀(≤26) + label(299) 最坏 326
        snprintf(lbl, sizeof(lbl), "[%s] %s", fcfg->artifact_id, t->label);
        snprintf(t->label, sizeof(t->label), "%.*s",
                 (int)sizeof(t->label) - 1, lbl); // lbl 可长于 label，按 label 容量截断
        tcount++;
      }
    }
  }

  // d) versionInfo libraries（运行时）
  cJSON *vi_libs = cJSON_GetObjectItem(version_info, "libraries");
  if (vi_libs && cJSON_IsArray(vi_libs)) {
    cJSON *lib;
    cJSON_ArrayForEach(lib, vi_libs) {
      cJSON *existing_url = cJSON_GetObjectItem(lib, "url");
      if (!existing_url || !cJSON_IsString(existing_url) ||
          !existing_url->valuestring[0]) {
        char lib_url[512];
        snprintf(lib_url, sizeof(lib_url), "https://%s/", fcfg->maven_base);
        cJSON_AddStringToObject(lib, "url", lib_url);
      }
      DlTask *t = &tasks[tcount];
      if (build_lib_task(t, lib, mcdir)) {
        char lbl[350]; // 前缀(≤26) + label(299) 最坏 326
        snprintf(lbl, sizeof(lbl), "[%s] %s", fcfg->artifact_id, t->label);
        snprintf(t->label, sizeof(t->label), "%.*s",
                 (int)sizeof(t->label) - 1, lbl); // lbl 可长于 label，按 label 容量截断
        tcount++;
      }
    }
  }

  // e) asset index
  char ai_url[1024] = {0};
  char ai_path[512] = {0};
  cJSON *assetIndex = cJSON_GetObjectItem(vanilla, "assetIndex");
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

  // ---- Phase 4: 并行下载所有文件 ----
  printf("  Downloading %d files...\n\n", tcount);
  dl_parallel(tasks, tcount, 8);

  // 重试失败的文件
  char **failed_names = NULL;
  int failed_count = 0;
  if (g_cancel) {
    printf("\n  Cancelled by user, skipping retries.\n");
    goto forge_cancelled;
  }
  for (int rtry = 0; rtry < MAX_RETRIES && !g_cancel; rtry++) {
    if (failed_names) {
      for (int k = 0; k < failed_count; k++)
        free(failed_names[k]);
      free(failed_names);
      failed_names = NULL;
      failed_count = 0;
    }
    int f = retry_failed(tasks, tcount, 8, &failed_names, &failed_count);
    if (f == 0)
      break;
  }

  if (failed_count > 0 && !g_cancel) {
    printf("\n=== %d file(s) failed to download ===\n\n", failed_count);
    for (int i = 0; i < failed_count; i++) {
      printf("  FAILED: %s\n", failed_names[i]);
      free(failed_names[i]);
    }
    free(failed_names);
    failed_names = NULL;
    failed_count = 0;
  }

  // ---- Phase 5: 顺序执行 processors ----
  if (!g_cancel && processors && cJSON_IsArray(processors)) {
    int ptotal = cJSON_GetArraySize(processors);
    printf("\n  Running %d processor(s)...\n\n", ptotal);
    cJSON *outputs = NULL;
    cJSON *proc;
    int pi = 0;
    cJSON_ArrayForEach(proc, processors) {
      if (g_cancel)
        break;
      pi++;
      printf("  [%d/%d]", pi, ptotal);
      if (run_forge_processor(proc, mcdir, version_dir, custom_name, data,
                              &outputs) != 0) {
        printf("  ERROR: Processor %d failed.\n", pi);
        if (outputs)
          cJSON_Delete(outputs);
        // 继续执行后续 processor（有些 processor 可选）
        outputs = NULL;
      }
    }
    if (outputs)
      cJSON_Delete(outputs);
  }

  // installer jar 现在可以安全清理（processor 需要的文件已提取到 /tmp）
  remove(installer_path);

  // ---- Phase 6: 生成自包含 version JSON ----
  if (!g_cancel) {
    printf("\n  Merging version JSON...\n");
    if (merge_forge_version_json(vanilla, version_info, custom_name, mc_version,
                                 modloader, chosen_forge_ver, json_path) != 0) {
      printf("ERROR: Failed to merge version JSON.\n");
    }
  }

  // ---- Phase 7: 下载 assets ----
  if (ai_path[0] && !g_cancel)
    download_assets(mcdir, ai_path, asset_threads, &failed_names,
                    &failed_count);

forge_cancelled:
  // 清理
  free(tasks);
  cJSON_Delete(vanilla);
  if (vi_owned)
    cJSON_Delete(version_info);
  cJSON_Delete(install_profile);
  free(chosen_forge_ver);
  remove(vanilla_json_path);

  // 打印失败总结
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
  sa.sa_handler = SIG_DFL;
  sigaction(SIGINT, &sa, NULL);
}
