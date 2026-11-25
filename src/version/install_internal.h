#ifndef INSTALL_INTERNAL_H
#define INSTALL_INTERNAL_H

#include "install.h"
#include <cjson/cJSON.h>
#include <pthread.h>
#include <signal.h>

#define MANIFEST_URL                                                           \
  "https://piston-meta.mojang.com/mc/game/version_manifest_v2.json"
#define MAX_VERSIONS 2000
#define MAX_RETRIES 2

typedef struct {
  char url[1024];
  char dest[1024]; // version_dir(511) + "/" + ".jar" + NUL = 517 需要 >512
  char label[300];
  int result;
} DlTask;

extern volatile sig_atomic_t g_cancel;
void on_sigint(int sig);

int dl_one(const char *url, const char *dest, const char *label);
void dl_parallel(DlTask *tasks, int count, int num_threads);
int retry_failed(DlTask *tasks, int count, int num_threads,
                 char ***failed_names, int *failed_count);
int lib_rules_ok(cJSON *rules);
int build_lib_task(DlTask *t, cJSON *lib, const char *mcdir);
void download_assets(const char *mcdir, const char *ai_path, int threads,
                     char ***failed, int *failed_count);

void cleanup_install(InstallState *s);
void show_modloader_page(int sel, const char *status);
int pick_modloader(int cur);
int pick_type(int cur);
int fetch_versions(InstallState *s, const char *type_filter);
int pick_version(InstallState *s);
void input_name(char *buf, size_t size);

void do_install(ConfigState *cstate, const char *version_id,
                const char *version_url, const char *custom_name,
                const char *modloader, const char *type,
                const char *fabric_loader_ver);

extern char g_installer_path[1024];
extern char g_mc_version[64];

int get_jar_main_class(const char *jar_path, char *out, size_t out_size);
char *resolve_data_value(const char *raw, const char *mcdir,
                         const char *version_dir, const char *custom_name,
                         cJSON *data, cJSON *outputs);
int run_forge_processor(cJSON *proc, const char *mcdir,
                        const char *version_dir, const char *custom_name,
                        cJSON *data, cJSON **outputs);
int merge_forge_version_json(cJSON *vanilla, cJSON *version_info,
                             const char *custom_name, const char *mc_version,
                             const char *modloader, const char *forge_version,
                             const char *json_path);

int forge_download_installer(const ForgeConfig *fcfg, const char *group_path,
                             const char *forge_ver, const char *tmp_prefix,
                             char *out_path, size_t out_size);
cJSON *forge_extract_install_profile(const char *installer_path);

extern const ForgeConfig FORGE_CFG;
extern const ForgeConfig NEOFORGE_CFG;

int is_legacy_forge(const char *mc_version);
char **fabric_loader_versions(const char *mc_version, int *count_out);
char *pick_fabric_loader(char **versions, int count);
char *pick_forge_version(char **versions, int count, const ForgeConfig *fcfg);
char **parse_maven_xml(const char *xml_data, const char *mc_version,
                       int *count_out, int neoforge_mode, const char *mc_type);

#endif
