#ifndef MOD_DEPS_H
#define MOD_DEPS_H

#include "mod_api.h"

// 依赖解析上限：列表条目数与递归深度（超出即截断/停止，防止恶意依赖图撑爆）
#define MOD_MAX_DEP_ENTRIES 64
#define MOD_MAX_DEP_DEPTH 8
#define MOD_MAX_INSTALLED 256

// ---------- 依赖条目（已解析出可下载版本的依赖）----------
typedef struct {
  char project_id[64];
  char name[128];              // 项目名（fetch_project_name 填入，失败回退 project_id）
  char filename[256];          // 下载文件名
  char download_url[1024];     // 可直接下载的 URL
  char version_number[64];     // 显示的版本号
  char date[32];               // ISO 字符串，版本冲突取较新时比较用
  int version_flag;            // 0=release 1=beta 2=alpha（列表标 (beta)/(alpha) 用）
  int dep_type;                // DEP_REQUIRED / DEP_OPTIONAL
  int source;                  // SOURCE_MODRINTH / SOURCE_CURSEFORGE
  char slug[128];              // 项目 slug（detail 填入），已装比对用
  int installed;               // 0=未装 1=同版本(目标文件名已存在) 2=旧版本(将替换)
  char old_file[256];          // 旧文件名（installed==2 时有效，空串=无）
  ModDependency deps[MOD_MAX_DEPS]; // 该版本自身的依赖声明（递归与补算用）
  int dep_count;
} ModDepEntry;

// ---------- 一次安装的依赖计算结果 ----------
typedef struct {
  ModDepEntry entries[MOD_MAX_DEP_ENTRIES];
  int count;                   // 列表条目总数（可选在前 opt_n 条，必需在后）
  int opt_n;                   // entries[0..opt_n) = 可选，[opt_n..count) = 必需
  char conflicts[8][512];      // 每条 "X is incompatible with Y"
  int conflict_count;
  int unresolved;              // 必需依赖解析失败计数（等同冲突，默认翻 Cancel）
  int selected[MOD_MAX_DEP_ENTRIES]; // 下载集（entries 下标，升序）
  int selected_count;
  char reasons[MOD_MAX_DEP_ENTRIES][160]; // 与 selected 平行（selected/required/required by X）
} ModDepSet;

// 依赖处理总入口：计算依赖 → 列表 → 选择 → 下载。
// 返回 0=全部下载成功，-1=用户取消，1=存在下载失败（已打印计数）
int mod_deps_run(const char *mods_dir, const char *mc_version,
                 const char *modloader, int source,
                 const char *main_project_id, const char *main_title,
                 const char *main_filename, const char *main_dest,
                 const char *main_url,
                 const ModDependency *main_deps, int main_dep_count);

// 解析某依赖的可下载版本：过滤内 pinned 优先 → release → beta → alpha 三级回退。
// 失败返回 false
bool resolve_version(const char *project_id, const char *pinned_version_id,
                     int source, const char *mc_version,
                     const char *modloader, ModDepEntry *out);

// 拉取项目名（MR /v2/project/{id} / CF /v1/mods/{id}）与 slug。
// slug 可为 NULL 跳过。失败返回 false
bool fetch_project_name(const char *project_id, int source,
                        char *name, size_t name_size, char *slug,
                        size_t slug_size);

// 提取 jar 内 mod id：依次试 fabric/quilt/neoforge/forge/mcmod 元数据，
// fork/exec unzip -p 解出后解析。失败返回 false
bool jar_mod_id(const char *jar_path, char *out, size_t out_size);

// 扫 mods 目录建已装集合（*.jar 与 *.jar.disabled，按 id 去重，大小写不敏感）。
// 返回存储条数并写 *count；目录打不开返回 0
int build_installed(const char *mods_dir, char ids[][128], char files[][256],
                    int max, int *count);

// 给 set 里每个可解析条目填 installed/old_file（按 slug 与 jar 内 id 比对）
void mark_installed(ModDepSet *set, const char *mods_dir);

// 递归收集必需依赖闭包进 set->entries（防环、版本冲突取较新、上限截断）
void collect_required_closure(ModDepSet *set, const ModDependency *deps, int n,
                              const char *parent_name, int depth, int source,
                              const char *mc_version, const char *modloader);

// 收集 deps 里的 incompatible 声明进 set->conflicts（只收集不下载）
void collect_conflicts(ModDepSet *set, const ModDependency *deps, int n,
                       const char *parent_name, int source);

// ---------- 交互与下载（mod_deps.c 内部流程，非 static 免 -Wunused-function）----------

// 打印依赖列表（可选在上、编号自底向上）与冲突区
void print_dep_list(const ModDepSet *set);

// 选择交互：0=已选定（结果在 selected/reasons），-1=取消
int prompt_choice(ModDepSet *set, const char *main_title);

// 补算选中可选的必需闭包并入下载集；新引入冲突且用户拒绝 → 回滚返回 -1
int expand_selected_optionals(ModDepSet *set, const char *mc_version,
                              const char *modloader);

// 下载前原因清单
void print_download_summary(const ModDepSet *set, const char *main_filename);

// 主模组 → 依赖逐个下载；0=全部成功，1=有失败
int download_all(const ModDepSet *set, const char *mods_dir,
                 const char *main_filename, const char *main_dest,
                 const char *main_url);

#endif /* MOD_DEPS_H */
