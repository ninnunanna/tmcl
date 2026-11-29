#include "mod_jar.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "common/json.h"

// ==================== 内部辅助 ====================

// 按固定缓冲复制字符串，空/NULL 记为 ""
static void meta_copy(char *dst, size_t dst_size, const char *src) {
  if (!src || !src[0]) {
    dst[0] = '\0';
    return;
  }
  snprintf(dst, dst_size, "%s", src);
}

// cJSON 对象取字符串字段；缺失或非字符串返回 NULL
static const char *json_str(cJSON *obj, const char *key) {
  if (!obj)
    return NULL;
  cJSON *v = cJSON_GetObjectItem(obj, key);
  return (v && cJSON_IsString(v)) ? v->valuestring : NULL;
}

// 用 fork/exec unzip -p 把 jar 内 candidate 解到临时文件。
// 临时文件路径在 fork 前由父进程生成，父子共用；O_EXCL 防止符号链接抢占。
// stdin/stderr 都指向 /dev/null，避免 unzip 交互提示阻塞 TUI。
// 失败时清理临时文件并返回 false。
static bool unzip_to_temp(const char *jar_path, const char *candidate,
                          const char *tmp) {
  remove(tmp);
  pid_t pid = fork();
  if (pid == 0) {
    // 子进程：stdout 指向临时文件；O_EXCL 保证不会跟着别人放好的符号链接走
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_EXCL,
                  0600);
    if (fd < 0 || dup2(fd, STDOUT_FILENO) < 0)
      _exit(1);
    if (fd != STDOUT_FILENO)
      close(fd);
    // stdin/stderr 丢弃：unzip 需要密码时读到 EOF 直接失败而不是阻塞
    int devnull = open("/dev/null", O_RDWR);
    if (devnull < 0)
      _exit(1);
    if (dup2(devnull, STDIN_FILENO) < 0 ||
        dup2(devnull, STDERR_FILENO) < 0)
      _exit(1);
    if (devnull > STDERR_FILENO)
      close(devnull);
    execlp("unzip", "unzip", "-p", jar_path, candidate, (char *)NULL);
    _exit(1);
  }
  if (pid < 0)
    return false;
  int status = 0;
  pid_t waited;
  do {
    waited = waitpid(pid, &status, 0);
  } while (waited == -1 && errno == EINTR);
  // 被信号打断且重试后仍失败、或子进程非 0 退出：都视为该候选失败
  if (waited != pid || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
    remove(tmp);
    return false;
  }
  if (access(tmp, F_OK) != 0) {
    remove(tmp);
    return false;
  }
  return true;
}

// ==================== 候选解析 ====================

// fabric.mod.json：根 id / name / version，name 空回退 id
static bool parse_fabric(const char *path, ModMeta *out) {
  cJSON *root = json_read_file(path);
  if (!root)
    return false;
  const char *id = json_str(root, "id");
  const char *name = json_str(root, "name");
  meta_copy(out->id, sizeof(out->id), id);
  meta_copy(out->name, sizeof(out->name), (name && name[0]) ? name : id);
  meta_copy(out->version, sizeof(out->version), json_str(root, "version"));
  cJSON_Delete(root);
  return true;
}

// quilt.mod.json：quilt_loader.id / version / metadata.name，name 空回退 id
static bool parse_quilt(const char *path, ModMeta *out) {
  cJSON *root = json_read_file(path);
  if (!root)
    return false;
  cJSON *ql = cJSON_GetObjectItem(root, "quilt_loader");
  if (!cJSON_IsObject(ql)) {
    cJSON_Delete(root);
    return false;
  }
  const char *id = json_str(ql, "id");
  const char *name = json_str(cJSON_GetObjectItem(ql, "metadata"), "name");
  meta_copy(out->id, sizeof(out->id), id);
  meta_copy(out->name, sizeof(out->name), (name && name[0]) ? name : id);
  meta_copy(out->version, sizeof(out->version), json_str(ql, "version"));
  cJSON_Delete(root);
  return true;
}

// mcmod.info：根数组首项或根对象，modid / name / version，name 空回退 modid
static bool parse_mcmod(const char *path, ModMeta *out) {
  cJSON *root = json_read_file(path);
  if (!root)
    return false;
  cJSON *entry = cJSON_IsArray(root) ? cJSON_GetArrayItem(root, 0) : root;
  if (!cJSON_IsObject(entry)) {
    cJSON_Delete(root);
    return false;
  }
  const char *id = json_str(entry, "modid");
  const char *name = json_str(entry, "name");
  meta_copy(out->id, sizeof(out->id), id);
  meta_copy(out->name, sizeof(out->name), (name && name[0]) ? name : id);
  meta_copy(out->version, sizeof(out->version), json_str(entry, "version"));
  cJSON_Delete(root);
  return true;
}

// Forge/NeoForge TOML 候选占位，Task 2 补齐
static bool parse_toml(const char *path, ModMeta *out) {
  (void)path;
  (void)out;
  return false;
}

// ==================== 候选表 ====================

typedef bool (*MetaParser)(const char *path, ModMeta *out);

typedef struct {
  const char *file;
  MetaParser parse;
} MetaCandidate;

// 顺序固定：命中任一非空字段即停
static const MetaCandidate candidates[] = {
    {"fabric.mod.json", parse_fabric},
    {"quilt.mod.json", parse_quilt},
    {"META-INF/neoforge.mods.toml", parse_toml},
    {"META-INF/mods.toml", parse_toml},
    {"mcmod.info", parse_mcmod},
};

// ==================== 对外接口 ====================

bool mod_jar_read(const char *jar_path, ModMeta *out) {
  if (!out)
    return false;
  memset(out, 0, sizeof(*out));
  if (!jar_path || !jar_path[0])
    return false;

  char tmp[96];
  snprintf(tmp, sizeof(tmp), "/tmp/tmcl_modmeta_%d.tmp", (int)getpid());

  for (size_t c = 0; c < sizeof(candidates) / sizeof(candidates[0]); c++) {
    if (!unzip_to_temp(jar_path, candidates[c].file, tmp)) {
      remove(tmp);
      continue;
    }
    ModMeta meta;
    memset(&meta, 0, sizeof(meta));
    bool parsed = candidates[c].parse(tmp, &meta);
    remove(tmp);
    if (!parsed)
      continue;
    if (!meta.id[0] && !meta.name[0] && !meta.version[0])
      continue;
    *out = meta;
    return true;
  }
  return false;
}
