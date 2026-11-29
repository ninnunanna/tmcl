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

// 去掉行尾 \r\n
static void strip_eol(char *s) {
  size_t n = strlen(s);
  while (n > 0 && (s[n - 1] == '\r' || s[n - 1] == '\n'))
    s[--n] = '\0';
}

// 跳过行首空格与 tab
static char *skip_leading(char *s) {
  while (*s == ' ' || *s == '\t')
    s++;
  return s;
}

// 解析等号右边的 TOML 值：双/单引号取到匹配的闭引号（不处理转义），
// 裸值取到空格/tab/# 前；结果按容量截断。
static void toml_value(const char *val, char *dst, size_t dst_size) {
  while (*val == ' ' || *val == '\t')
    val++;
  if (*val == '"' || *val == '\'') {
    char quote = *val++;
    const char *end = strchr(val, quote);
    size_t n = end ? (size_t)(end - val) : strlen(val);
    snprintf(dst, dst_size, "%.*s", (int)n, val);
    return;
  }
  size_t n = 0;
  while (val[n] && val[n] != ' ' && val[n] != '\t' && val[n] != '#' &&
         val[n] != '\r' && val[n] != '\n')
    n++;
  snprintf(dst, dst_size, "%.*s", (int)n, val);
}

// 判断是否是表头行（[table] 或 [[array]]），并返回是否恰好为 [[mods]]
static bool toml_header(const char *line, bool *is_mods) {
  *is_mods = false;
  if (line[0] != '[')
    return false;
  // 截到 # 注释前，再去掉行尾空白
  char buf[128];
  snprintf(buf, sizeof(buf), "%s", line);
  char *hash = strchr(buf, '#');
  if (hash)
    *hash = '\0';
  strip_eol(buf);
  size_t n = strlen(buf);
  while (n > 0 && (buf[n - 1] == ' ' || buf[n - 1] == '\t'))
    buf[--n] = '\0';
  if (strcmp(buf, "[[mods]]") == 0) {
    *is_mods = true;
    return true;
  }
  // 其他任何 [table] / [[array]] 都结束当前段
  return true;
}

// Forge/NeoForge mods.toml：只取第一个 [[mods]] 段的 modId/displayName/version
static bool parse_toml(const char *path, ModMeta *out) {
  FILE *fp = fopen(path, "r");
  if (!fp)
    return false;
  char line[512];
  bool seen_mods = false;
  bool in_mods = false;
  while (fgets(line, sizeof(line), fp)) {
    strip_eol(line);
    char *p = skip_leading(line);
    if (!*p || *p == '#')
      continue;
    bool is_mods = false;
    if (toml_header(p, &is_mods)) {
      // 只进入第一个 [[mods]]；后续任何表头都视为段结束
      in_mods = is_mods && !seen_mods;
      if (is_mods)
        seen_mods = true;
      continue;
    }
    if (!in_mods)
      continue;

    const struct {
      const char *key;
      size_t len;
      char *dst;
      size_t dst_size;
    } fields[] = {
        {"modId", 5, out->id, sizeof(out->id)},
        {"displayName", 11, out->name, sizeof(out->name)},
        {"version", 7, out->version, sizeof(out->version)},
    };
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
      if (strncmp(p, fields[i].key, fields[i].len) != 0)
        continue;
      char *eq = p + fields[i].len;
      while (*eq == ' ' || *eq == '\t')
        eq++;
      if (*eq != '=')
        continue;
      toml_value(eq + 1, fields[i].dst, fields[i].dst_size);
      break;
    }
  }
  fclose(fp);
  if (!seen_mods)
    return false;
  // displayName 缺失时回退 modId
  if (!out->name[0])
    meta_copy(out->name, sizeof(out->name), out->id);
  return true;
}

// 从 MANIFEST.MF 找指定 header；支持 \r\n、行尾空白与续行（下一行以空格开头）
static bool manifest_find(const char *path, const char *key, char *dst,
                          size_t dst_size) {
  FILE *fp = fopen(path, "r");
  if (!fp)
    return false;
  char line[512];
  bool collecting = false;
  dst[0] = '\0';
  while (fgets(line, sizeof(line), fp)) {
    strip_eol(line);
    if (line[0] == ' ') {
      // 续行：拼到当前值后面
      if (collecting) {
        size_t used = strlen(dst);
        if (used < dst_size - 1)
          snprintf(dst + used, dst_size - used, "%s", skip_leading(line));
      }
      continue;
    }
    collecting = false;
    char *colon = strchr(line, ':');
    if (!colon)
      continue;
    *colon = '\0';
    char *name = line;
    size_t n = strlen(name);
    while (n > 0 && (name[n - 1] == ' ' || name[n - 1] == '\t'))
      name[--n] = '\0';
    if (strcmp(name, key) != 0)
      continue;
    char *val = skip_leading(colon + 1);
    size_t vn = strlen(val);
    while (vn > 0 && (val[vn - 1] == ' ' || val[vn - 1] == '\t'))
      val[--vn] = '\0';
    snprintf(dst, dst_size, "%s", val);
    collecting = true;
  }
  fclose(fp);
  return dst[0] != '\0';
}

// 版本为空或 ${...} 占位符时，回退到 MANIFEST.MF 的版本 header
static void manifest_version(const char *jar_path, const char *tmp,
                             ModMeta *meta) {
  if (meta->version[0] && strncmp(meta->version, "${", 2) != 0)
    return;
  if (!unzip_to_temp(jar_path, "META-INF/MANIFEST.MF", tmp)) {
    remove(tmp);
    meta->version[0] = '\0';
    return;
  }
  if (!manifest_find(tmp, "Implementation-Version", meta->version,
                     sizeof(meta->version)) &&
      !manifest_find(tmp, "Specification-Version", meta->version,
                     sizeof(meta->version)))
    meta->version[0] = '\0';
  remove(tmp);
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
    // 空版本或 ${...} 占位符统一回退 MANIFEST.MF，避免把占位符显示给用户
    manifest_version(jar_path, tmp, &meta);
    *out = meta;
    return true;
  }
  return false;
}
