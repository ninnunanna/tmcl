#include "mod_deps.h"

#include "common/http.h"
#include "common/json.h"
#include "common/log.h"
#include "mod_jar.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

// ==================== 模块内状态 ====================
// 已解析过的 project_id（防环/去重）；mod_deps_run 开头重置并预置主模组 id
static char g_resolved[MOD_MAX_DEP_ENTRIES][64];
static int g_resolved_count;
// 与 set->entries 平行：每条必需依赖由谁引入（Task 4 拼 "required by X" 用）
static char g_parents[MOD_MAX_DEP_ENTRIES][128];
// 已安装模组（mod id + 文件名），incompatible 冲突只在对方已装时报告
static char g_installed_ids[MOD_MAX_INSTALLED][128];
static char g_installed_files[MOD_MAX_INSTALLED][256];
static int g_installed_count;
// 主模组 project id：闭包里其他节点声明与主模组不兼容时用于判定"将要安装"
static char g_main_project_id[64];
// 主模组依赖声明：选入可选后安装集合变化，主模组的冲突声明要重新判定
static const ModDependency *g_main_deps;
static int g_main_dep_count;
static const char *g_main_title;
static int g_main_source;

static void reset_dep_tracking(void) {
  g_resolved_count = 0;
  g_installed_count = 0;
  g_main_project_id[0] = '\0';
  g_main_deps = NULL;
  g_main_dep_count = 0;
  g_main_title = NULL;
  g_main_source = 0;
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
// pinned 精确命中优先 → 否则 release → beta → alpha 三级回退；
// 失败返回 false、out 置零。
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
    // 注意：这里用被安装版本的 modloader（语义正确——依赖要匹配目标版本），
    // 而版本页主模组列表用搜索筛选 loader（NewModState->loader，可被用户改）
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
  if (n <= 0) {
    free(vers); // parse_mr_versions 即使 0 命中也可能已分配数组
    return false;
  }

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
  // 未钉 / 未命中：release → beta → alpha 三级回退；回退成功且原本钉住 → 黄字提示
  if (idx < 0) {
    for (int tier = 0; tier < 3 && idx < 0; tier++) {
      for (int i = 0; i < n; i++) {
        if (vers[i].release_type == tier) {
          idx = i;
          break;
        }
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
  out->version_flag = mv->release_type;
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
                        char *name, size_t name_size, char *slug,
                        size_t slug_size) {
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
  if (slug)
    snprintf(slug, slug_size, "%s", detail.slug);
  return true;
}

// ==================== jar 内 mod id 提取 ====================
// 统一走 mod_jar_read；语义与旧实现一致：解析不到非空 id 即失败
bool jar_mod_id(const char *jar_path, char *out, size_t out_size) {
  ModMeta meta;
  if (!mod_jar_read(jar_path, &meta) || !meta.id[0])
    return false;
  snprintf(out, out_size, "%s", meta.id);
  return true;
}

// ==================== 已装集合 ====================
// 扫 mods 目录所有 *.jar / *.jar.disabled，提取 jar 内 mod id 建集合；
// 返回存储条数并写 *count；opendir 失败返回 0
int build_installed(const char *mods_dir, char ids[][128], char files[][256],
                    int max, int *count) {
  *count = 0;
  DIR *dir = opendir(mods_dir);
  if (!dir)
    return 0;
  struct dirent *de;
  while ((de = readdir(dir)) && *count < max) {
    size_t len = strlen(de->d_name);
    if (len < 4)
      continue;
    const char *suffix = de->d_name + len - 4; // ".jar"
    if (strcasecmp(suffix, ".jar") != 0) {
      if (len < 13)
        continue;
      suffix = de->d_name + len - 13; // ".jar.disabled"
      if (strcasecmp(suffix, ".jar.disabled") != 0)
        continue;
    }
    char path[1280];
    snprintf(path, sizeof(path), "%s/%s", mods_dir, de->d_name);
    char id[128];
    if (!jar_mod_id(path, id, sizeof(id)))
      continue;
    bool dup = false;
    for (int i = 0; i < *count; i++)
      if (strcasecmp(ids[i], id) == 0) {
        dup = true;
        break;
      }
    if (dup)
      continue;
    snprintf(ids[*count], 128, "%s", id);
    snprintf(files[*count], 256, "%s", de->d_name);
    (*count)++;
  }
  closedir(dir);
  return *count;
}

// 给每个可解析条目填 installed/old_file：
// 1=目标文件名已存在（同版本缓存）2=同 id 旧文件在（将替换）0=未装
void mark_installed(ModDepSet *set, const char *mods_dir) {
  char ids[MOD_MAX_INSTALLED][128];
  char files[MOD_MAX_INSTALLED][256];
  int n = 0;
  build_installed(mods_dir, ids, files, MOD_MAX_INSTALLED, &n);

  for (int i = 0; i < set->count; i++) {
    ModDepEntry *e = &set->entries[i];
    if (e->version_number[0] == '\0')
      continue; // 解析失败条目无已装状态
    char path[1280];
    snprintf(path, sizeof(path), "%s/%s", mods_dir, e->filename);
    if (access(path, F_OK) == 0) {
      e->installed = 1;
      continue;
    }
    // 按 slug 与 jar 内 id 比对（MR/CF 的 slug 与 jar 内 id 同源）；
    // slug 缺失（detail 拉取失败）时回退 project_id
    const char *key = e->slug[0] ? e->slug : e->project_id;
    for (int j = 0; j < n; j++) {
      if (strcasecmp(ids[j], key) == 0) {
        e->installed = 2;
        snprintf(e->old_file, sizeof(e->old_file), "%s", files[j]);
        break;
      }
    }
  }
}

// ==================== 必需依赖闭包 ====================
void collect_required_closure(ModDepSet *set, const ModDependency *deps, int n,
                              const char *parent_name, int depth, int source,
                              const char *mc_version, const char *modloader) {
  for (int i = 0; i < n; i++) {
    if (deps[i].dep_type != DEP_REQUIRED)
      continue;

    // 必需区内已有同 project：版本比对必须先于 already_resolved 短路，
    // 否则同 project 被第二条链以不同版本要求时冲突分支永远不可达
    int dup = -1;
    for (int j = set->opt_n; j < set->count; j++) {
      if (strcmp(set->entries[j].project_id, deps[i].project_id) == 0) {
        dup = j;
        break;
      }
    }
    if (dup < 0 && already_resolved(deps[i].project_id))
      continue; // 可选区/失败占位已处理过，不再解析与递归

    ModDepEntry entry;
    if (!resolve_version(deps[i].project_id, deps[i].version_id, source,
                         mc_version, modloader, &entry)) {
      if (dup >= 0) {
        // 已收集过可用版本，重解析失败忽略（保留现有条目）
        log_phase(LOG_WARN, "requested version %s unavailable, keeping %s",
                  deps[i].version_id[0] ? deps[i].version_id : "latest",
                  set->entries[dup].version_number);
        continue;
      }
      set->unresolved++;
      // 解析失败也拉一次名字：报错显示名字而非裸 project_id（如 CF 的 1689768）
      char dep_name[128];
      if (!fetch_project_name(deps[i].project_id, source, dep_name,
                              sizeof(dep_name), NULL, 0))
        snprintf(dep_name, sizeof(dep_name), "%s", deps[i].project_id);
      log_phase(LOG_ERR, "ERROR: cannot resolve required dependency %s",
                dep_name);
      mark_resolved(deps[i].project_id); // 不再反复报错
      continue;
    }

    if (dup >= 0) {
      // 名字与 slug 沿用已收集条目（同 project，避免多余的 detail 请求）
      snprintf(entry.name, sizeof(entry.name), "%s", set->entries[dup].name);
      snprintf(entry.slug, sizeof(entry.slug), "%s", set->entries[dup].slug);
      if (strcmp(set->entries[dup].version_number, entry.version_number) == 0)
        continue; // 版本一致且此前已递归，无需处理
      // 同一依赖被要求两个版本：黄字提示，取 date 较新者
      int use_new = strcmp(entry.date, set->entries[dup].date) > 0;
      log_phase(LOG_WARN, "version conflict: %s (%s vs %s), using %s",
                set->entries[dup].name, set->entries[dup].version_number,
                entry.version_number,
                use_new ? entry.version_number
                        : set->entries[dup].version_number);
      if (use_new) {
        set->entries[dup] = entry;
        // 新版自身的依赖声明与旧版不同：补收冲突与必需闭包。环回终止靠
        // 版本相等 continue + depth 上限（dup>=0 时仅重解析一次以比对版本）
        collect_conflicts(set, entry.deps, entry.dep_count, entry.name,
                          source);
        if (depth + 1 <= MOD_MAX_DEP_DEPTH)
          collect_required_closure(set, entry.deps, entry.dep_count,
                                   entry.name, depth + 1, source, mc_version,
                                   modloader);
      }
      continue; // 该 project 此前已递归过，旧版的闭包已收集
    }

    if (!fetch_project_name(deps[i].project_id, source, entry.name,
                            sizeof(entry.name), entry.slug, sizeof(entry.slug)))
      snprintf(entry.name, sizeof(entry.name), "%s", deps[i].project_id);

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

    // 递归收集它的必需依赖（深度上限防恶意依赖图）
    if (depth + 1 <= MOD_MAX_DEP_DEPTH)
      collect_required_closure(set, entry.deps, entry.dep_count, entry.name,
                               depth + 1, source, mc_version, modloader);
  }
}

// ==================== 冲突收集 ====================
// 归一化 mod id / slug：小写并去掉 '-' 与 '_'（如 slug sodium-dynamic-lights
// 与 jar 内 id sodium_dynamic_lights 视为同一个模组）
static void normalize_mod_key(const char *in, char *out, size_t out_size) {
  size_t pos = 0;
  for (const char *p = in; *p && pos + 1 < out_size; p++) {
    if (*p == '-' || *p == '_')
      continue;
    out[pos++] = (char)tolower((unsigned char)*p);
  }
  out[pos] = '\0';
}

// 已装模组里是否有叫 slug/project_id 的启用模组（禁用的不参与运行时冲突）
static bool target_installed(const char *slug, const char *project_id) {
  char nslug[128], npid[128];
  normalize_mod_key(slug, nslug, sizeof(nslug));
  normalize_mod_key(project_id, npid, sizeof(npid));
  for (int i = 0; i < g_installed_count; i++) {
    size_t len = strlen(g_installed_files[i]);
    if (len >= 13 &&
        strcasecmp(g_installed_files[i] + len - 13, ".jar.disabled") == 0)
      continue;
    char nid[128];
    normalize_mod_key(g_installed_ids[i], nid, sizeof(nid));
    if ((nslug[0] && strcmp(nid, nslug) == 0) ||
        (npid[0] && strcmp(nid, npid) == 0))
      return true;
  }
  return false;
}

static bool entry_matches(const ModDepEntry *e, const char *slug,
                          const char *project_id) {
  if (project_id[0] && strcmp(e->project_id, project_id) == 0)
    return true;
  return slug[0] && e->slug[0] && strcasecmp(e->slug, slug) == 0;
}

// 冲突声明的对方是否实际存在：已安装（未禁用），或本次将要安装
// （主模组 / 必需闭包 / 已选可选）
static bool conflict_target_present(const ModDepSet *set, const char *slug,
                                    const char *project_id) {
  if (target_installed(slug, project_id))
    return true;
  if (project_id[0] && strcmp(g_main_project_id, project_id) == 0)
    return true;
  for (int i = set->opt_n; i < set->count; i++)
    if (entry_matches(&set->entries[i], slug, project_id))
      return true;
  for (int k = 0; k < set->selected_count; k++) {
    int i = set->selected[k];
    if (i < set->opt_n && entry_matches(&set->entries[i], slug, project_id))
      return true;
  }
  return false;
}

void collect_conflicts(ModDepSet *set, const ModDependency *deps, int n,
                       const char *parent_name, int source) {
  for (int i = 0; i < n; i++) {
    if (deps[i].dep_type != DEP_INCOMPATIBLE)
      continue;
    if (set->conflict_count >= 8)
      return;
    char name[128];
    char slug[128] = "";
    if (!fetch_project_name(deps[i].project_id, source, name, sizeof(name),
                            slug, sizeof(slug)))
      snprintf(name, sizeof(name), "%s", deps[i].project_id);
    // incompatible 只是"不要和它一起用"的声明：对方没装也不在本次安装集合里
    // 就不算冲突（如 LambDynamicLights 声明与 RyoamicLights 不兼容）
    if (!conflict_target_present(set, slug, deps[i].project_id))
      continue;
    char line[512];
    snprintf(line, sizeof(line), "%s is incompatible with %s", name,
             parent_name);
    bool dup = false;
    for (int j = 0; j < set->conflict_count; j++)
      if (strcmp(set->conflicts[j], line) == 0) {
        dup = true;
        break;
      }
    if (dup)
      continue;
    snprintf(set->conflicts[set->conflict_count],
             sizeof(set->conflicts[set->conflict_count]), "%s", line);
    set->conflict_count++;
  }
}

// 收集本次安装集合（必需闭包 + 已选可选）各节点的 incompatible 声明
static void collect_installed_conflicts(ModDepSet *set) {
  if (g_main_deps)
    collect_conflicts(set, g_main_deps, g_main_dep_count,
                      g_main_title ? g_main_title : "", g_main_source);
  for (int i = set->opt_n; i < set->count; i++)
    collect_conflicts(set, set->entries[i].deps, set->entries[i].dep_count,
                      set->entries[i].name, set->entries[i].source);
  for (int k = 0; k < set->selected_count; k++) {
    int i = set->selected[k];
    if (i < set->opt_n)
      collect_conflicts(set, set->entries[i].deps,
                        set->entries[i].dep_count, set->entries[i].name,
                        set->entries[i].source);
  }
}

// ==================== 依赖列表 ====================
// 显示顺序自上而下 = entries[0..count-1]，编号 = count - i（底行 = 1）
void print_dep_list(const ModDepSet *set) {
  int conflicts = set->conflict_count + set->unresolved;
  if (conflicts > 0)
    log_phase(LOG_INFO, "%d dependencies, %d conflicts", set->count,
              conflicts);
  else
    log_phase(LOG_INFO, "%d dependencies", set->count);

  for (int i = 0; i < set->count; i++) {
    const ModDepEntry *e = &set->entries[i];
    int num = set->count - i;
    const char *tag = e->dep_type == DEP_OPTIONAL ? "opt" : "req";
    char vdisp[96];
    if (e->version_number[0] == '\0')
      snprintf(vdisp, sizeof(vdisp), "%s", "(no compatible release)");
    else
      snprintf(vdisp, sizeof(vdisp), "%s%s%s", e->version_number,
               e->version_flag == 1   ? " (beta)"
               : e->version_flag == 2 ? " (alpha)"
                                      : "",
               e->installed > 0 ? " (installed)" : "");
    if (e->dep_type == DEP_OPTIONAL)
      log_note2(B("%d") "  " D("%-3s  %-32s %s"), num, tag, e->name, vdisp);
    else
      log_note2(B("%d") "  %-3s  %-32s %s", num, tag, e->name, vdisp);
  }
  for (int i = 0; i < set->conflict_count; i++)
    log_phase(LOG_ERR, "ERROR: Conflict: %s", set->conflicts[i]);
  // incompatible 声明是软冲突（指向的模组本就不下载），只有必需依赖解析失败
  // （unresolved）才强烈建议取消
  if (set->unresolved > 0)
    log_phase(LOG_ERR, "It is highly recommended to cancel due to conflict");
}

// ==================== 选择交互 ====================
// 读一行并去换行；EOF 返回 NULL
static char *read_line(char *buf, size_t size) {
  if (!fgets(buf, (int)size, stdin))
    return NULL;
  char *nl = strchr(buf, '\n');
  if (nl)
    *nl = '\0';
  return buf;
}

// 危险确认（默认 N；EOF 视作拒绝）
static bool confirm_danger(const char *msg) {
  log_phase(LOG_ERR, "%s", msg);
  char buf[16];
  if (!read_line(buf, sizeof(buf)))
    return false;
  return buf[0] == 'y' || buf[0] == 'Y';
}

// 解析数字 token：N 或 A-B；合法返回 true（b>=a）
static bool parse_num_token(const char *tok, int *a, int *b) {
  const char *p = tok;
  int digits = 0;
  while (*p && isdigit((unsigned char)*p)) {
    p++;
    digits++;
  }
  if (digits == 0)
    return false;
  *a = atoi(tok);
  if (*p == '\0') {
    *b = *a;
    return true;
  }
  if (*p != '-')
    return false;
  const char *q = p + 1;
  digits = 0;
  while (*q && isdigit((unsigned char)*q)) {
    q++;
    digits++;
  }
  if (digits == 0 || *q != '\0')
    return false;
  *b = atoi(p + 1);
  return *b >= *a;
}

// 选中 entries[idx] 并写原因：可选 = (selected)；必需 = parent 是主模组
// 直接 required 记 (required)，深层记 (required by <parent>)
static void add_selection(ModDepSet *set, int idx, const char *main_title,
                          bool is_optional) {
  if (set->selected_count >= MOD_MAX_DEP_ENTRIES)
    return;
  set->selected[set->selected_count] = idx;
  char *r = set->reasons[set->selected_count];
  if (is_optional) {
    snprintf(r, sizeof(set->reasons[set->selected_count]), "(selected)");
  } else {
    const char *parent = g_parents[idx];
    if (parent[0] && strcmp(parent, main_title) != 0)
      snprintf(r, sizeof(set->reasons[set->selected_count]),
               "(required by %s)", parent);
    else
      snprintf(r, sizeof(set->reasons[set->selected_count]), "(required)");
  }
  set->selected_count++;
}

// 0=已选定（selected/reasons 就绪），-1=取消
int prompt_choice(ModDepSet *set, const char *main_title) {
  // 硬冲突 = 必需依赖解析失败（unresolved）；incompatible 声明是软冲突
  // （指向的模组本就不下载），不翻转默认项、不二次确认
  int has_conflict = set->unresolved > 0;

  for (;;) {
    log_step(LOG_INFO, "Choose what dependencies to install:");
    // 大写字母 = 默认项（回车）：无冲突默认 R，有冲突默认 C
    if (has_conflict)
      log_phase(LOG_INFO,
                "[r]equired  [a]ll  [n]one  [C]ancel  Manual(e.g. \"1 3\", \"1-3\")");
    else
      log_phase(LOG_INFO,
                "[R]equired  [a]ll  [n]one  [c]ancel  Manual(e.g. \"1 3\", \"1-3\")");

    char buf[64];
    if (!read_line(buf, sizeof(buf)))
      return -1; // EOF 视作取消
    for (char *p = buf; *p; p++)
      *p = (char)tolower((unsigned char)*p);
    if (buf[0] == '\0') // 空行 = 默认
      snprintf(buf, sizeof(buf), "%s", has_conflict ? "c" : "r");

    set->selected_count = 0;

    // 单字母选项
    if (strlen(buf) == 1 &&
        (buf[0] == 'r' || buf[0] == 'a' || buf[0] == 'n' || buf[0] == 'c')) {
      if (buf[0] == 'c')
        return -1;
      // [a] 先补可选（下标小）再补必需（下标大），selected 天然升序，
      // 与 reasons[] 平行契约保持一致（不可事后单数组排序）
      if (buf[0] == 'a') {
        for (int i = 0; i < set->opt_n; i++) {
          if (set->entries[i].version_number[0] == '\0')
            continue; // 解析失败的可选不可选
          add_selection(set, i, main_title, true);
        }
      }
      if (buf[0] == 'r' || buf[0] == 'a') {
        for (int i = set->opt_n; i < set->count; i++)
          add_selection(set, i, main_title, false);
      }
      if (!has_conflict)
        return 0;
      // 有冲突且不是取消：二次询问（含 [n]one——主模组仍会被安装）
      if (confirm_danger(
              "Are you sure you want to continue despite the conflict? [y/N]"))
        return 0;
      continue;
    }

    // 手动数字列表：空格/逗号分隔，token 形如 N 或 A-B，取值 1..count
    unsigned char sel[MOD_MAX_DEP_ENTRIES] = {0};
    bool invalid = false;
    char *saveptr = NULL;
    char *tok = strtok_r(buf, " ,", &saveptr);
    if (!tok)
      invalid = true;
    while (tok && !invalid) {
      int a, b;
      if (!parse_num_token(tok, &a, &b) || a < 1 || b > set->count)
        invalid = true;
      else
        for (int n = a; n <= b; n++)
          sel[set->count - n] = 1; // 显示编号 → entries 索引
      tok = strtok_r(NULL, " ,", &saveptr);
    }
    if (invalid) {
      log_phase(LOG_ERR, "Invalid input, try again");
      continue;
    }
    // 解析失败的可选不可选：报具体编号，与语法非法区分
    int bad = -1;
    for (int i = 0; i < set->opt_n && bad < 0; i++)
      if (sel[i] && set->entries[i].version_number[0] == '\0')
        bad = set->count - i; // 显示编号
    if (bad > 0) {
      log_phase(LOG_ERR, "dependency %d is unavailable, try again", bad);
      continue;
    }
    for (int i = 0; i < set->count; i++)
      if (sel[i])
        add_selection(set, i, main_title, i < set->opt_n);

    // 漏选必需条目：黄字提醒一次 + 确认
    bool missing = false;
    for (int i = set->opt_n; i < set->count; i++)
      if (!sel[i]) {
        missing = true;
        break;
      }
    if (missing) {
      log_phase(LOG_WARN, "Some required dependencies are not selected");
      if (!confirm_danger("Continue anyway? [y/N]"))
        continue;
    }
    if (!has_conflict)
      return 0;
    if (confirm_danger(
            "Are you sure you want to continue despite the conflict? [y/N]"))
      return 0;
  }
}

// ==================== 补算选中可选的必需闭包 ====================
// 0=继续下载，-1=新冲突且用户拒绝（已回滚，回到选择）
int expand_selected_optionals(ModDepSet *set, const char *mc_version,
                              const char *modloader) {
  int saved_count = set->count;
  int saved_conf = set->conflict_count;
  int saved_un = set->unresolved;
  int saved_resolved = g_resolved_count;

  for (int k = 0; k < set->selected_count; k++) {
    int i = set->selected[k];
    if (i >= set->opt_n)
      continue;
    const ModDepEntry *e = &set->entries[i];
    collect_required_closure(set, e->deps, e->dep_count, e->name, 1, e->source,
                             mc_version, modloader);
  }
  // 补收冲突声明：选入可选后安装集合变了，旧节点声明与可选不兼容也要算
  // （已收过的冲突按文本去重）
  collect_installed_conflicts(set);

  if (set->conflict_count > saved_conf || set->unresolved > saved_un) {
    for (int i = saved_conf; i < set->conflict_count; i++)
      log_phase(LOG_ERR, "ERROR: Conflict: %s", set->conflicts[i]);
    if (!confirm_danger("Continue despite new conflicts? [y/N]")) {
      // 回滚本次补算（g_resolved 一并回退，重新选择后可再补算）
      set->count = saved_count;
      set->conflict_count = saved_conf;
      set->unresolved = saved_un;
      g_resolved_count = saved_resolved;
      return -1;
    }
  }

  // 新增必需条目并入下载集，原因 = 引入它的可选
  for (int j = saved_count; j < set->count; j++) {
    if (set->selected_count >= MOD_MAX_DEP_ENTRIES)
      break;
    set->selected[set->selected_count] = j;
    snprintf(set->reasons[set->selected_count],
             sizeof(set->reasons[set->selected_count]), "(required by %s)",
             g_parents[j][0] ? g_parents[j] : "a selected mod");
    set->selected_count++;
  }
  return 0;
}

// ==================== 下载 ====================
void print_download_summary(const ModDepSet *set, const char *main_filename) {
  log_step(LOG_INFO, "Downloading %d mods", 1 + set->selected_count);
  log_note("%s  %s", main_filename, "(selected)");
  for (int k = 0; k < set->selected_count; k++) {
    int i = set->selected[k];
    log_note("%s  %s", set->entries[i].filename, set->reasons[k]);
  }
}

// 主模组 → selected 升序逐个下载；0=全部成功，1=有失败
int download_all(const ModDepSet *set, const char *mods_dir,
                 const char *main_filename, const char *main_dest,
                 const char *main_url) {
  int total = 1 + set->selected_count;
  int ok = 0, fail = 0;
  char dest[1280];
  HttpOpts opts = {0};
  opts.max_time_sec = 1200; // 大文件慢网络需要长时间；后续做成配置项

  log_phase(LOG_INFO, "(1/%d) %s", total, main_filename);
  if (http_download_file(main_url, main_dest, &opts) == HTTP_OK)
    ok++;
  else {
    fail++;
    log_phase(LOG_ERR, "ERROR: download failed: %s", main_filename);
  }

  for (int k = 0; k < set->selected_count; k++) {
    const ModDepEntry *e = &set->entries[set->selected[k]];
    snprintf(dest, sizeof(dest), "%s/%s", mods_dir, e->filename);
    if (access(dest, F_OK) == 0) {
      log_phase(LOG_INFO, "(%d/%d) %s (cached)", k + 2, total, e->filename);
      ok++;
      continue;
    }
    // 旧版本已装：先警告再下载，下载成功后才删旧文件（失败时旧版保留）
    bool replacing = e->old_file[0] != '\0';
    if (replacing)
      log_phase(LOG_WARN, "WARNING: %s is already installed, replacing with %s",
                e->old_file, e->filename);
    log_phase(LOG_INFO, "(%d/%d) %s", k + 2, total, e->filename);
    if (http_download_file(e->download_url, dest, &opts) == HTTP_OK) {
      ok++;
      if (replacing) {
        char old_path[1280];
        snprintf(old_path, sizeof(old_path), "%s/%s", mods_dir, e->old_file);
        remove(old_path);
        snprintf(old_path, sizeof(old_path), "%s/%s.disabled", mods_dir,
                 e->old_file);
        remove(old_path);
      }
    } else {
      fail++;
      log_phase(LOG_ERR, "ERROR: download failed: %s", e->filename);
    }
  }

  if (fail == 0)
    log_task(LOG_OK, "Download complete: %d/%d", ok, total);
  else
    log_task(LOG_ERR, "Download finished with %d error(s): %d/%d", fail, ok,
             total);
  return fail == 0 ? 0 : 1;
}

// ==================== 总入口 ====================
int mod_deps_run(const char *mods_dir, const char *mc_version,
                 const char *modloader, int source,
                 const char *main_project_id, const char *main_title,
                 const char *main_filename, const char *main_dest,
                 const char *main_url,
                 const ModDependency *main_deps, int main_dep_count) {
  ModDepSet set;
  memset(&set, 0, sizeof(set));
  reset_dep_tracking();
  mark_resolved(main_project_id); // 预置主模组，防环回
  snprintf(g_main_project_id, sizeof(g_main_project_id), "%s",
           main_project_id);
  g_main_deps = main_deps;
  g_main_dep_count = main_dep_count;
  g_main_title = main_title;
  g_main_source = source;
  build_installed(mods_dir, g_installed_ids, g_installed_files,
                  MOD_MAX_INSTALLED, &g_installed_count);

  log_step(LOG_INFO, "Calculating dependencies");

  // 主模组直接 optional → entries[0..opt_n)
  for (int i = 0; i < main_dep_count && set.count < MOD_MAX_DEP_ENTRIES; i++) {
    if (main_deps[i].dep_type != DEP_OPTIONAL)
      continue;
    ModDepEntry e;
    resolve_version(main_deps[i].project_id, main_deps[i].version_id, source,
                    mc_version, modloader, &e);
    // 解析失败：占位条目（version/filename 空），列表可见但不可选
    if (!fetch_project_name(main_deps[i].project_id, source, e.name,
                            sizeof(e.name), e.slug, sizeof(e.slug)))
      snprintf(e.name, sizeof(e.name), "%s", main_deps[i].project_id);
    e.dep_type = DEP_OPTIONAL;
    e.source = source;
    set.entries[set.count++] = e;
    mark_resolved(main_deps[i].project_id); // 闭包不重复处理同一 project
  }
  set.opt_n = set.count;

  // 必需闭包 + 主模组自身冲突
  collect_required_closure(&set, main_deps, main_dep_count, main_title, 1,
                           source, mc_version, modloader);
  // 闭包收集完再收冲突：冲突目标可能排在闭包后面才被加入
  collect_installed_conflicts(&set);

  mark_installed(&set, mods_dir); // 列表 (installed) 显示与替换状态

  print_dep_list(&set);

  for (;;) {
    if (prompt_choice(&set, main_title) < 0) {
      log_task(LOG_WARN, "Cancelled");
      return -1;
    }
    if (expand_selected_optionals(&set, mc_version, modloader) == 0)
      break;
  }

  // 补算可能新增条目：重跑一次，新条目的已装/替换状态才能被下载阶段识别
  mark_installed(&set, mods_dir);

  print_download_summary(&set, main_filename);
  // 下载失败需传回调用方（aaction_install 以非 0 留在版本页，与取消一致）
  return download_all(&set, mods_dir, main_filename, main_dest, main_url);
}
