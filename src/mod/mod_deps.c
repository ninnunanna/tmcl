#include "mod_deps.h"

#include "common/http.h"
#include "common/json.h"
#include "common/log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ==================== 模块内状态 ====================
// 已解析过的 project_id（防环/去重）；mod_deps_run 开头重置并预置主模组 id
static char g_resolved[MOD_MAX_DEP_ENTRIES][64];
static int g_resolved_count;
// 与 set->entries 平行：每条必需依赖由谁引入（Task 4 拼 "required by X" 用）
static char g_parents[MOD_MAX_DEP_ENTRIES][128];

static void reset_dep_tracking(void) {
  g_resolved_count = 0;
  for (int i = 0; i < MOD_MAX_DEP_ENTRIES; i++) {
    g_resolved[i][0] = '\0';
    g_parents[i][0] = '\0';
  }
}

static void mark_resolved(const char *project_id) {
  if (g_resolved_count >= MOD_MAX_DEP_ENTRIES)
    return;
  snprintf(g_resolved[g_resolved_count], sizeof(g_resolved[g_resolved_count]),
           "%s", project_id);
  g_resolved_count++;
}

static bool already_resolved(const char *project_id) {
  for (int i = 0; i < g_resolved_count; i++) {
    if (strcmp(g_resolved[i], project_id) == 0)
      return true;
  }
  return false;
}

// ==================== 版本解析 ====================
// 下载该 project 的版本 JSON → mod_api_parse_versions 过滤 →
// pinned 精确命中优先 → 否则第一条 release；失败返回 false、out 置零。
bool resolve_version(const char *project_id, const char *pinned_version_id,
                     int source, const char *mc_version,
                     const char *modloader, ModDepEntry *out) {
  memset(out, 0, sizeof(*out));

  char url[2048];
  char api_header[256];
  const char *headers[1] = {0};
  int header_count = 0;
  char tmp_file[96];
  HttpOpts opts = {0};
  opts.max_time_sec = 20;

  snprintf(tmp_file, sizeof(tmp_file), "/tmp/tmcl_dep_%s.json", project_id);

  if (source == SOURCE_MODRINTH) {
    snprintf(url, sizeof(url), "https://api.modrinth.com/v2/project/%s/version",
             project_id);
  } else { // CurseForge（参数拼接与 mod_version_page.c 一致）
    char gameVer_param[96] = "";
    if (mc_version[0])
      snprintf(gameVer_param, sizeof(gameVer_param), "gameVersion=%s",
               mc_version);
    int lt = curseforge_loader_id(modloader);
    char loader_param[32] = "";
    if (lt > 0)
      snprintf(loader_param, sizeof(loader_param), "%smodLoaderType=%d",
               gameVer_param[0] ? "&" : "", lt);
    snprintf(api_header, sizeof(api_header), "x-api-key: %s",
             CURSEFORGE_API_KEY);
    headers[header_count++] = api_header;
    snprintf(url, sizeof(url),
             "https://api.curseforge.com/v1/mods/%s/files?%s%s",
             project_id, gameVer_param, loader_param);
  }
  opts.headers = headers;
  opts.header_count = header_count;

  if (http_download_file(url, tmp_file, &opts) != HTTP_OK)
    return false;

  cJSON *root = json_read_file(tmp_file);
  if (!root)
    return false;

  ModVersion *vers = NULL;
  int n = mod_api_parse_versions(root, source, mc_version, modloader, &vers);
  cJSON_Delete(root);
  if (n <= 0)
    return false;

  // pinned 精确命中（MR 特有；CF 的 pinned_version_id 恒空）
  int idx = -1;
  if (source == SOURCE_MODRINTH && pinned_version_id && pinned_version_id[0]) {
    for (int i = 0; i < n; i++) {
      if (strcmp(vers[i].version_id, pinned_version_id) == 0) {
        idx = i;
        break;
      }
    }
  }
  // 未钉 / 未命中：取第一条 release；未命中且回退成功 → 黄字提示
  if (idx < 0) {
    for (int i = 0; i < n; i++) {
      if (vers[i].release_type == 0) {
        idx = i;
        break;
      }
    }
    if (idx >= 0 && source == SOURCE_MODRINTH && pinned_version_id &&
        pinned_version_id[0])
      log_phase(LOG_WARN,
                "pinned version %s doesn't support %s/%s, using %s",
                pinned_version_id, mc_version, modloader,
                vers[idx].version_number);
  }
  if (idx < 0) {
    free(vers);
    return false;
  }

  ModVersion *mv = &vers[idx];
  snprintf(out->project_id, sizeof(out->project_id), "%s", project_id);
  snprintf(out->filename, sizeof(out->filename), "%s", mv->filename);
  snprintf(out->download_url, sizeof(out->download_url), "%s",
           mv->download_url);
  snprintf(out->version_number, sizeof(out->version_number), "%s",
           mv->version_number);
  snprintf(out->date, sizeof(out->date), "%s", mv->date);
  out->dep_type = DEP_REQUIRED;
  out->source = source;
  memcpy(out->deps, mv->deps, sizeof(ModDependency) * mv->dep_count);
  out->dep_count = mv->dep_count;

  free(vers);
  return true;
}

// ==================== 项目名 ====================
bool fetch_project_name(const char *project_id, int source,
                        char *name, size_t name_size) {
  char url[2048];
  char api_header[256];
  const char *headers[1] = {0};
  int header_count = 0;
  char tmp_file[96];
  HttpOpts opts = {0};
  opts.max_time_sec = 20;

  snprintf(tmp_file, sizeof(tmp_file), "/tmp/tmcl_dep_name_%s.json",
           project_id);

  if (source == SOURCE_MODRINTH) {
    snprintf(url, sizeof(url), "https://api.modrinth.com/v2/project/%s",
             project_id);
  } else {
    snprintf(url, sizeof(url), "https://api.curseforge.com/v1/mods/%s",
             project_id);
    snprintf(api_header, sizeof(api_header), "x-api-key: %s",
             CURSEFORGE_API_KEY);
    headers[header_count++] = api_header;
  }
  opts.headers = headers;
  opts.header_count = header_count;

  if (http_download_file(url, tmp_file, &opts) != HTTP_OK)
    return false;

  cJSON *root = json_read_file(tmp_file);
  if (!root)
    return false;

  ModDetail detail;
  memset(&detail, 0, sizeof(detail));
  bool ok = mod_api_parse_detail(root, source, &detail);
  cJSON_Delete(root);
  if (!ok)
    return false;

  snprintf(name, name_size, "%s", detail.title);
  return true;
}

// ==================== 必需依赖闭包 ====================
void collect_required_closure(ModDepSet *set, const ModDependency *deps, int n,
                              const char *parent_name, int depth, int source,
                              const char *mc_version, const char *modloader) {
  for (int i = 0; i < n; i++) {
    if (deps[i].dep_type != DEP_REQUIRED)
      continue;
    if (already_resolved(deps[i].project_id))
      continue;

    ModDepEntry entry;
    if (!resolve_version(deps[i].project_id, deps[i].version_id, source,
                         mc_version, modloader, &entry)) {
      set->unresolved++;
      log_phase(LOG_ERR, "ERROR: cannot resolve required dependency %s",
                deps[i].project_id);
      mark_resolved(deps[i].project_id); // 不再反复报错
      continue;
    }

    if (!fetch_project_name(deps[i].project_id, source, entry.name,
                            sizeof(entry.name)))
      snprintf(entry.name, sizeof(entry.name), "%s", deps[i].project_id);

    // 与已收集的必需依赖同 project 时比对版本（只在必需区 [opt_n..count) 查）
    int dup = -1;
    for (int j = set->opt_n; j < set->count; j++) {
      if (strcmp(set->entries[j].project_id, deps[i].project_id) == 0) {
        dup = j;
        break;
      }
    }
    if (dup >= 0) {
      if (strcmp(set->entries[dup].version_number, entry.version_number) == 0) {
        mark_resolved(deps[i].project_id);
        continue;
      }
      // 同一依赖被要求两个版本：黄字提示，取 date 较新者
      int use_new = strcmp(entry.date, set->entries[dup].date) > 0;
      log_phase(LOG_WARN, "version conflict: %s (%s vs %s), using %s",
                entry.name, set->entries[dup].version_number,
                entry.version_number,
                use_new ? entry.version_number
                        : set->entries[dup].version_number);
      if (use_new)
        set->entries[dup] = entry;
      mark_resolved(deps[i].project_id);
      continue; // 该 project 此前已递归过，不重复递归
    }

    // 追加进必需区
    if (set->count >= MOD_MAX_DEP_ENTRIES) {
      log_phase(LOG_WARN,
                "dependency list exceeds %d entries, ignoring %s",
                MOD_MAX_DEP_ENTRIES, entry.name);
      mark_resolved(deps[i].project_id);
      continue;
    }
    entry.dep_type = DEP_REQUIRED;
    set->entries[set->count] = entry;
    snprintf(g_parents[set->count], sizeof(g_parents[set->count]), "%s",
             parent_name ? parent_name : "");
    set->count++;
    mark_resolved(deps[i].project_id);

    // 该节点自身的 incompatible 声明也收集（评审定稿：闭包每个节点都收集）
    collect_conflicts(set, entry.deps, entry.dep_count, entry.name, source);

    // 递归收集它的必需依赖（深度上限防恶意依赖图）
    if (depth + 1 <= MOD_MAX_DEP_DEPTH)
      collect_required_closure(set, entry.deps, entry.dep_count, entry.name,
                               depth + 1, source, mc_version, modloader);
  }
}

// ==================== 冲突收集 ====================
void collect_conflicts(ModDepSet *set, const ModDependency *deps, int n,
                       const char *parent_name, int source) {
  for (int i = 0; i < n; i++) {
    if (deps[i].dep_type != DEP_INCOMPATIBLE)
      continue;
    if (set->conflict_count >= 8)
      return;
    char name[128];
    if (!fetch_project_name(deps[i].project_id, source, name, sizeof(name)))
      snprintf(name, sizeof(name), "%s", deps[i].project_id);
    snprintf(set->conflicts[set->conflict_count],
             sizeof(set->conflicts[set->conflict_count]),
             "%s is incompatible with %s", name, parent_name);
    set->conflict_count++;
  }
}

// ==================== 总入口（Task 4 实现）====================
int mod_deps_run(const char *mods_dir, const char *mc_version,
                 const char *modloader, int source,
                 const char *main_project_id, const char *main_title,
                 const char *main_filename, const char *main_url,
                 const ModDependency *main_deps, int main_dep_count) {
  (void)mods_dir;
  (void)mc_version;
  (void)modloader;
  (void)source;
  (void)main_project_id;
  (void)main_title;
  (void)main_filename;
  (void)main_url;
  (void)main_deps;
  (void)main_dep_count;
  reset_dep_tracking();
  return -1; /* Task 4 实现 */
}
