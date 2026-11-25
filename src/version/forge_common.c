#define _GNU_SOURCE
// forge_common.c — Forge 安装工具：JAR / install_profile / processor / 合并
#include "install_internal.h"
#include <cjson/cJSON.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "common/json.h"
#include "common/log.h"

// ======================== 从 JAR 的 MANIFEST.MF 提取 Main-Class
// ========================
int get_jar_main_class(const char *jar_path, char *out,
                              size_t out_size) {
  out[0] = '\0';
  if (!jar_path || access(jar_path, R_OK) != 0)
    return 0;

  char cmd[1024];
  snprintf(cmd, sizeof(cmd), "unzip -p '%s' META-INF/MANIFEST.MF 2>/dev/null",
           jar_path);
  FILE *fp = popen(cmd, "r");
  if (!fp)
    return 0;

  char line[512];
  while (fgets(line, sizeof(line), fp)) {
    // 跳过续行（以空格开头）
    if (line[0] == ' ')
      continue;
    // 匹配 "Main-Class: <classname>"
    if (strncmp(line, "Main-Class:", 11) == 0) {
      char *val = line + 11;
      // 跳过前导空格
      while (*val == ' ' || *val == '\t')
        val++;
      // 去除尾部 \r \n
      size_t vlen = strlen(val);
      while (vlen > 0 && (val[vlen - 1] == '\n' || val[vlen - 1] == '\r'))
        val[--vlen] = '\0';
      if (vlen > 0 && vlen < out_size) {
        memcpy(out, val, vlen);
        out[vlen] = '\0';
        pclose(fp);
        return 1;
      }
    }
  }
  pclose(fp);
  return 0;
}

// ======================== 解析 install_profile data 段中的值
// ======================== raw: 原始值，可能是 "{MINECRAFT_JAR}" 或
// "[group:artifact:version:classifier@ext]" 或纯字符串 data: install_profile 的
// data JSON 对象 outputs: 已执行 processor 的 outputs 累积映射 返回 malloc
// 的解析后路径/值，调用者负责 free
char *resolve_data_value(const char *raw, const char *mcdir,
                                const char *version_dir,
                                const char *custom_name, cJSON *data,
                                cJSON *outputs) {
  if (!raw)
    return strdup("");

  // 1) 检查是否为 {KEY} 占位符
  if (raw[0] == '{') {
    const char *end = strchr(raw, '}');
    if (end) {
      size_t klen = end - raw - 1;
      char key[64] = {0};
      if (klen < sizeof(key))
        memcpy(key, raw + 1, klen);

      // ROOT 占位符 → 直接返回版本目录（data 段中 ROOT 是自引用的 {ROOT}）
      if (strcmp(key, "ROOT") == 0) {
        return strdup(version_dir);
      }

      // 先查 data 段（data 优先于 outputs，因为 outputs 中同名 key
      // 是 SHA 跟踪映射的 source key，不应覆盖 data 中的实际值）
      if (data) {
        cJSON *dv = cJSON_GetObjectItem(data, key);
        if (dv) {
          cJSON *client_val = cJSON_GetObjectItem(dv, "client");
          if (client_val && cJSON_IsString(client_val)) {
            const char *cval = client_val->valuestring;
            // 处理单引号包裹的字面值（如
            // 'de86b035d2da0f78940796bb95c39a932ed84834'）
            size_t cvlen = strlen(cval);
            if (cvlen >= 2 && cval[0] == '\'' && cval[cvlen - 1] == '\'') {
              char *unquoted = strdup(cval + 1);
              if (unquoted)
                unquoted[cvlen - 2] = '\0';
              return unquoted ? unquoted : strdup(cval);
            }
            // 防止循环：如果 data 值等于自身 key（如 "ROOT":
            // "{ROOT}"），已在上方处理
            if (strcmp(cval, raw) == 0) {
              return strdup(version_dir); // 回退到版本目录
            }
            // 值如果是 jar 内部路径（以 / 开头），需要从 installer jar 提取
            if (cval[0] == '/') {
              const char *inner = cval;
              while (*inner == '/')
                inner++;
              char tmp_path[600];
              snprintf(tmp_path, sizeof(tmp_path), "/tmp/tmcl_forge_data_%s",
                       inner);
              // 始终重新提取，避免残留旧版本文件导致校验和不匹配
              char ext_cmd[4096]; // tmp_path×2 + inner×2 + 命令字面量
              snprintf(ext_cmd, sizeof(ext_cmd),
                       "mkdir -p \"$(dirname '%s')\" && "
                       "unzip -p '%s' '%s' > '%s' 2>/dev/null",
                       tmp_path, g_installer_path, inner, tmp_path);
              system(ext_cmd);
              return strdup(tmp_path);
            }
            // 递归解析（值可能是 [maven:coord] 格式或裸 maven 坐标）
            return resolve_data_value(cval, mcdir, version_dir, custom_name,
                                      data, outputs);
          }
        }
      }

      // 再查 outputs（processor 添加的新键，如 {MC_SLIM_SHA}）
      if (outputs) {
        cJSON *ov = cJSON_GetObjectItem(outputs, raw);
        if (ov && cJSON_IsString(ov)) {
          return strdup(ov->valuestring);
        }
      }

      // 特殊内置占位符（不在 data 段中，由 installer 运行时确定）
      if (strcmp(key, "SIDE") == 0) {
        return strdup("client"); // TMCL 始终安装 client 端
      }
      if (strcmp(key, "MINECRAFT_JAR") == 0) {
        char *result = NULL;
        asprintf(&result, "%s/%s.jar", version_dir, custom_name);
        return result ? result : strdup(version_dir);
      }
      if (strcmp(key, "INSTALLER") == 0) {
        return strdup(g_installer_path);
      }
      if (strcmp(key, "LIBRARY_DIR") == 0) {
        char *result = NULL;
        asprintf(&result, "%s/libraries", mcdir);
        return result ? result : strdup(mcdir);
      }
      if (strcmp(key, "MINECRAFT_VERSION") == 0) {
        return strdup(g_mc_version);
      }

      // 未找到：返回占位符原文
      return strdup(raw);
    }
  }

  // 2) 检查是否为 [group:artifact:version:classifier@ext] 格式
  if (raw[0] == '[' && raw[strlen(raw) - 1] == ']') {
    size_t rlen = strlen(raw);
    char *inner = malloc(rlen);
    if (!inner)
      return strdup(raw);
    memcpy(inner, raw + 1, rlen - 2);
    inner[rlen - 2] = '\0';

    char *sp;
    char *group = strtok_r(inner, ":", &sp);
    char *artifact = strtok_r(NULL, ":", &sp);
    char *version = strtok_r(NULL, ":", &sp);
    char *classifier = strtok_r(NULL, ":", &sp); // 可能为 NULL

    char *result = NULL;
    if (group && artifact && version) {
      char gp[256];
      snprintf(gp, sizeof(gp), "%s", group);
      for (char *gp2 = gp; *gp2; gp2++)
        if (*gp2 == '.')
          *gp2 = '/';

      // 特殊处理：net.minecraft:minecraft:*:client → 原版 client.jar
      if (strcmp(group, "net.minecraft") == 0 &&
          strcmp(artifact, "minecraft") == 0) {
        asprintf(&result, "%s/%s.jar", version_dir, custom_name);
      } else {
        // 普通 Maven 库
        // 处理 @ext 后缀（可能在 version 或 classifier 中）
        char *at_sign = strchr(version, '@');
        char ext[16] = "jar";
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

        if (classifier) {
          asprintf(&result, "%s/libraries/%s/%s/%s/%s-%s-%s.%s", mcdir, gp,
                   artifact, version, artifact, version, classifier, ext);
        } else {
          asprintf(&result, "%s/libraries/%s/%s/%s/%s-%s.%s", mcdir, gp,
                   artifact, version, artifact, version, ext);
        }
      }
    }
    free(inner);
    return result ? result : strdup(raw);
  }

  // 3) 检查是否为无括号的 Maven 坐标
  // (group:artifact:version[:classifier[@ext]]) Forge 1.20+ processor 的 "jar"
  // 字段使用此格式
  if (strchr(raw, ':')) {
    // 复制一份用于 strtok_r 修改
    char *raw_copy = strdup(raw);
    char *result = NULL;
    if (raw_copy) {
      char *sp;
      char *group = strtok_r(raw_copy, ":", &sp);
      char *artifact = strtok_r(NULL, ":", &sp);
      char *version = strtok_r(NULL, ":", &sp);
      char *classifier = strtok_r(NULL, ":", &sp);
      if (group && artifact && version) {
        char gp[256];
        snprintf(gp, sizeof(gp), "%s", group);
        for (char *p = gp; *p; p++)
          if (*p == '.')
            *p = '/';
        char *at_sign = strchr(version, '@');
        char ext[16] = "jar";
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
        if (classifier) {
          asprintf(&result, "%s/libraries/%s/%s/%s/%s-%s-%s.%s", mcdir, gp,
                   artifact, version, artifact, version, classifier, ext);
        } else {
          asprintf(&result, "%s/libraries/%s/%s/%s/%s-%s.%s", mcdir, gp,
                   artifact, version, artifact, version, ext);
        }
      }
      free(raw_copy);
    }
    if (result)
      return result;
  }

  // 4) 纯字符串，直接返回
  return strdup(raw);
}

// ======================== 执行单个 Forge processor ========================
int run_forge_processor(cJSON *proc, const char *mcdir,
                               const char *version_dir, const char *custom_name,
                               cJSON *data, cJSON **outputs) {
  if (g_cancel)
    return 1;

  // 1) 检查 sides：只处理 "client"
  cJSON *sides = cJSON_GetObjectItem(proc, "sides");
  if (sides && cJSON_IsArray(sides)) {
    int has_client = 0;
    cJSON *side;
    cJSON_ArrayForEach(side, sides) {
      if (cJSON_IsString(side) && strcmp(side->valuestring, "client") == 0) {
        has_client = 1;
        break;
      }
    }
    if (!has_client)
      return 0; // 跳过 server-only processor
  }

  // 2) 获取 processor jar 路径
  cJSON *jar_name = cJSON_GetObjectItem(proc, "jar");
  if (!jar_name || !cJSON_IsString(jar_name)) {
    log_phase(LOG_ERR, "ERROR: processor missing 'jar' field");
    return 1;
  }
  char *jar_path = resolve_data_value(jar_name->valuestring, mcdir, version_dir,
                                      custom_name, data, *outputs);
  if (!jar_path || access(jar_path, R_OK) != 0) {
    log_phase(LOG_ERR, "ERROR: processor jar not found: " B("%s"),
              jar_path ? jar_path : "(null)");
    free(jar_path);
    return 1;
  }

  // 3) 提取 Main-Class
  char main_class[256] = {0};
  if (!get_jar_main_class(jar_path, main_class, sizeof(main_class))) {
    log_phase(LOG_ERR, "ERROR: failed to extract Main-Class from " B("%s"),
              jar_path);
    free(jar_path);
    return 1;
  }

  // 4) 构建 classpath：processor jar + classpath 数组
  char classpath[32768] = {0};
  snprintf(classpath, sizeof(classpath), "%s", jar_path);

  cJSON *cp_arr = cJSON_GetObjectItem(proc, "classpath");
  if (cp_arr && cJSON_IsArray(cp_arr)) {
    cJSON *cp_item;
    cJSON_ArrayForEach(cp_item, cp_arr) {
      if (!cJSON_IsString(cp_item))
        continue;
      char *cp_path =
          resolve_data_value(cp_item->valuestring, mcdir, version_dir,
                             custom_name, data, *outputs);
      if (cp_path) {
        size_t cur = strlen(classpath);
        snprintf(classpath + cur, sizeof(classpath) - cur, ":%s", cp_path);
        free(cp_path);
      }
    }
  }

  // 5) 构建 args 数组
  char *args[256];
  int ac = 0;
  args[ac++] = "java";
  args[ac++] = "-cp";
  args[ac++] = classpath;
  args[ac++] = main_class;

  cJSON *pargs = cJSON_GetObjectItem(proc, "args");
  if (pargs && cJSON_IsArray(pargs)) {
    cJSON *arg_item;
    cJSON_ArrayForEach(arg_item, pargs) {
      if (!cJSON_IsString(arg_item) || ac >= 250)
        continue;
      char *resolved =
          resolve_data_value(arg_item->valuestring, mcdir, version_dir,
                             custom_name, data, *outputs);
      if (resolved) {
        args[ac++] = resolved;
      }
    }
  }
  args[ac] = NULL;

  // 6) 打印完整命令（单次输出，超长由 log 层按单行上限截断）
  {
    size_t csize = 4096, clen = 0;
    char *cbuf = malloc(csize);
    if (cbuf) {
      cbuf[0] = '\0';
      for (int i = 0; i < ac; i++) {
        size_t al = strlen(args[i]);
        size_t need = al + 2; // 分隔空格 + NUL
        if (clen + need > csize) {
          size_t nsize = csize;
          while (nsize < clen + need)
            nsize *= 2;
          char *nbuf = realloc(cbuf, nsize);
          if (!nbuf)
            break;
          cbuf = nbuf;
          csize = nsize;
        }
        if (i > 0)
          cbuf[clen++] = ' ';
        memcpy(cbuf + clen, args[i], al);
        clen += al;
        cbuf[clen] = '\0';
      }
      log_note("CMD: %s", cbuf);
      free(cbuf);
    }
  }

  // 7) fork/exec
  pid_t pid = fork();
  if (pid < 0) {
    log_phase(LOG_ERR, "ERROR: fork failed");
    free(jar_path);
    // 释放 resolve_data_value 返回的 args（索引 4 开始）
    for (int i = 4; i < ac; i++)
      free(args[i]);
    return 1;
  }
  if (pid == 0) {
    execvp("java", args);
    perror("execvp java");
    _exit(1);
  }

  // 8) 等待完成，支持 SIGINT 取消
  int status, done = 0;
  while (!done) {
    if (g_cancel) {
      kill(pid, SIGKILL);
      waitpid(pid, &status, 0);
      log_phase(LOG_WARN, "warning: cancelled");
      free(jar_path);
      for (int i = 4; i < ac; i++)
        free(args[i]);
      return 1;
    }
    pid_t r = waitpid(pid, &status, WNOHANG);
    if (r < 0) {
      if (errno == EINTR)
        continue;
      break;
    }
    if (r > 0) {
      done = 1;
      break;
    }
    usleep(100000);
  }

  if (!done) {
    log_phase(LOG_ERR, "ERROR: waitpid failed");
    free(jar_path);
    for (int i = 4; i < ac; i++)
      free(args[i]);
    return 1;
  }

  // 9) 释放 args 中动态分配的字符串（索引 4 及以后是 resolve_data_value
  // 返回的）
  for (int i = 4; i < ac; i++)
    free(args[i]);
  free(jar_path);

  if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
    // 10) 更新 outputs 映射
    // Forge installer 的 outputs 语义：
    //   key:   源文件占位符（如 {MC_SLIM}）
    //   value: 目标键（如 {MC_SLIM_SHA}），表示「计算 key 文件的 SHA 并存为
    //   value」
    // 我们不做 SHA 验证，只需正确映射：
    //   - 存储到 value 键（目标键）而非 key 键（源键）
    //   - 源键在 data 中有实际值，不应被覆盖
    cJSON *proc_outputs = cJSON_GetObjectItem(proc, "outputs");
    if (proc_outputs && cJSON_IsObject(proc_outputs)) {
      if (!*outputs)
        *outputs = cJSON_CreateObject();
      cJSON *child;
      cJSON_ArrayForEach(child, proc_outputs) {
        if (cJSON_IsString(child)) {
          const char *src_key = child->string; // 源占位符（如 {MC_SLIM}）
          const char *dest_key =
              child->valuestring; // 目标键（如 {MC_SLIM_SHA}）
          // 解析源文件路径
          char *src_path = resolve_data_value(src_key, mcdir, version_dir,
                                              custom_name, data, *outputs);
          if (src_path) {
            // 计算文件 SHA1（simplified: 用文件大小+mtime
            // 做标识，或直接存路径） 暂时将源路径存入目标键，以便后续 processor
            // 可以找到文件
            if (strcmp(dest_key, src_key) != 0) {
              cJSON_AddStringToObject(*outputs, dest_key, src_path);
            }
            free(src_path);
          }
        }
      }
    }
    return 0;
  } else {
    int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    log_phase(LOG_ERR, "ERROR: processor exit code " B("%d"), code);
    return 1;
  }
}

// ======================== 合并 vanilla + Forge version JSON
// ========================
int merge_forge_version_json(cJSON *vanilla, cJSON *version_info,
                                    const char *custom_name,
                                    const char *mc_version,
                                    const char *modloader,
                                    const char *forge_version,
                                    const char *json_path) {
  if (!vanilla || !version_info)
    return 1;

  // a) 覆盖 mainClass（从 versionInfo 取）
  cJSON *vi_main = cJSON_GetObjectItem(version_info, "mainClass");
  if (vi_main && cJSON_IsString(vi_main)) {
    cJSON_DeleteItemFromObject(vanilla, "mainClass");
    cJSON_AddStringToObject(vanilla, "mainClass", vi_main->valuestring);
  }

  // b) 合并 arguments
  cJSON *vi_args = cJSON_GetObjectItem(version_info, "arguments");
  cJSON *v_args = cJSON_GetObjectItem(vanilla, "arguments");
  if (vi_args && v_args) {
    // JVM args — 追加 Forge JVM 参数到原版
    cJSON *vi_jvm = cJSON_GetObjectItem(vi_args, "jvm");
    cJSON *v_jvm = cJSON_GetObjectItem(v_args, "jvm");
    if (vi_jvm && cJSON_IsArray(vi_jvm) && v_jvm && cJSON_IsArray(v_jvm)) {
      cJSON *jv;
      cJSON_ArrayForEach(jv, vi_jvm) {
        cJSON_AddItemToArray(v_jvm, cJSON_Duplicate(jv, 1));
      }
    }
    // Game args — 追加 Forge game 参数
    cJSON *vi_game = cJSON_GetObjectItem(vi_args, "game");
    cJSON *v_game = cJSON_GetObjectItem(v_args, "game");
    if (vi_game && cJSON_IsArray(vi_game) && v_game && cJSON_IsArray(v_game)) {
      cJSON *gv;
      cJSON_ArrayForEach(gv, vi_game) {
        cJSON_AddItemToArray(v_game, cJSON_Duplicate(gv, 1));
      }
    }
  }

  // c) 合并 libraries（去重：同 groupId:artifactId 保留 Forge 版本）
  cJSON *vi_libs = cJSON_GetObjectItem(version_info, "libraries");
  cJSON *v_libs = cJSON_GetObjectItem(vanilla, "libraries");
  if (vi_libs && cJSON_IsArray(vi_libs) && v_libs && cJSON_IsArray(v_libs)) {
    // 收集 versionInfo libraries 的 groupId:artifactId
    int vi_count = cJSON_GetArraySize(vi_libs);
    char **vi_ga = malloc(vi_count * sizeof(char *));
    if (!vi_ga && vi_count > 0)
      return 1;
    for (int i = 0; i < vi_count; i++) {
      vi_ga[i] = NULL;
      cJSON *lib = cJSON_GetArrayItem(vi_libs, i);
      cJSON *nm = cJSON_GetObjectItem(lib, "name");
      if (nm && cJSON_IsString(nm)) {
        char *ns = strdup(nm->valuestring);
        char *first_colon = strchr(ns, ':');
        if (first_colon) {
          char *second_colon = strchr(first_colon + 1, ':');
          if (second_colon)
            *second_colon = '\0';
        }
        vi_ga[i] = ns;
      }
    }
    // 移除原版中重复的 library（从后往前遍历）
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
        for (int j = 0; j < vi_count; j++) {
          if (vi_ga[j] && strcmp(ns, vi_ga[j]) == 0) {
            cJSON_DeleteItemFromArray(v_libs, i);
            break;
          }
        }
        free(ns);
      }
    }
    for (int i = 0; i < vi_count; i++)
      free(vi_ga[i]);
    free(vi_ga);
    // 追加 versionInfo libraries
    cJSON *lib;
    cJSON_ArrayForEach(lib, vi_libs) {
      cJSON_AddItemToArray(v_libs, cJSON_Duplicate(lib, 1));
    }
  }

  // d) 移除 inheritsFrom
  cJSON_DeleteItemFromObject(vanilla, "inheritsFrom");

  // e) 设置 id
  cJSON_DeleteItemFromObject(vanilla, "id");
  cJSON_AddStringToObject(vanilla, "id", custom_name);

  // f) 添加元数据（init_versions 用 forge/neoforge + gameVersion 字段检测）
  cJSON_AddStringToObject(vanilla, "gameVersion", mc_version);
  if (strcmp(modloader, "neoforge") == 0) {
    cJSON *neo_meta = cJSON_CreateObject();
    cJSON_AddStringToObject(neo_meta, "version", forge_version);
    cJSON_AddItemToObject(vanilla, "neoforge", neo_meta);
  } else {
    cJSON *forge_meta = cJSON_CreateObject();
    cJSON_AddStringToObject(forge_meta, "version", forge_version);
    cJSON_AddItemToObject(vanilla, "forge", forge_meta);
  }

  // g) 写回文件
  if (json_write_file(json_path, vanilla) != 0)
    return 1;
  log_phase(LOG_INFO, "merged " B("%s") " + vanilla JSON", modloader);
  return 0;
}

// 下载 installer jar 到 tmp_prefix<ver>.jar；返回 0 成功
int forge_download_installer(const ForgeConfig *fcfg, const char *group_path,
                             const char *forge_ver, const char *tmp_prefix,
                             char *out_path, size_t out_size) {
  char installer_url[1024];
  snprintf(installer_url, sizeof(installer_url),
           "https://%s/%s/%s/%s/%s-%s-installer.jar", fcfg->maven_base,
           group_path, fcfg->artifact_id, forge_ver, fcfg->artifact_id,
           forge_ver);
  snprintf(out_path, out_size, "%s%s.jar", tmp_prefix, forge_ver);

  log_step(LOG_INFO, "Downloading " B("%s") " installer " B("%s"),
           fcfg->artifact_id, forge_ver);
  if (dl_one(installer_url, out_path, "installer jar") != 0) {
    log_step(LOG_ERR, "ERROR: failed to download installer jar");
    return -1;
  }
  return 0;
}

// 从 installer jar 提取 install_profile.json 并解析；失败返回 NULL（已打印错误）
cJSON *forge_extract_install_profile(const char *installer_path) {
  char extract_cmd[1536];
  snprintf(extract_cmd, sizeof(extract_cmd),
           "unzip -p '%s' install_profile.json 2>/dev/null", installer_path);
  FILE *ep = popen(extract_cmd, "r");
  if (!ep) {
    log_phase(LOG_ERR, "ERROR: failed to extract install_profile.json");
    return NULL;
  }

  char *raw = NULL;
  size_t cap = 0, len = 0;
  char chunk[4096];
  while (fgets(chunk, sizeof(chunk), ep)) {
    size_t cl = strlen(chunk);
    if (len + cl + 1 > cap) {
      cap = cap ? cap * 2 : 16384;
      void *nb = realloc(raw, cap);
      if (!nb) {
        pclose(ep);
        free(raw);
        log_phase(LOG_ERR, "ERROR: out of memory reading install_profile.json");
        return NULL;
      }
      raw = nb;
    }
    memcpy(raw + len, chunk, cl);
    len += cl;
    raw[len] = '\0';
  }
  pclose(ep);

  if (!raw) {
    log_phase(LOG_ERR, "ERROR: install_profile.json is empty");
    return NULL;
  }

  cJSON *profile = cJSON_Parse(raw);
  free(raw);
  if (!profile) {
    log_phase(LOG_ERR, "ERROR: failed to parse install_profile.json");
    return NULL;
  }
  return profile;
}
