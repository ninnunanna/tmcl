#define _GNU_SOURCE
// forge_meta.c — Forge/NeoForge/Fabric 元数据解析与版本选择
#include "install_internal.h"
#include <cjson/cJSON.h>
#include <ncurses.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common/http.h"
#include "common/json.h"

const ForgeConfig FORGE_CFG = {
    .maven_base = "maven.minecraftforge.net",
    .group_id = "net.minecraftforge",
    .artifact_id = "forge",
    .has_promotions = 1,
};

const ForgeConfig NEOFORGE_CFG = {
    .maven_base = "maven.neoforged.net/releases",
    .group_id = "net.neoforged",
    .artifact_id = "neoforge",
    .has_promotions = 0,
};

// 判断 MC 版本是否为旧版 Forge（minor ≤ 12）
int is_legacy_forge(const char *mc_version) {
  if (!mc_version)
    return 0;
  const char *dot1 = strchr(mc_version, '.');
  if (!dot1)
    return 0;
  const char *dot2 = strchr(dot1 + 1, '.');
  size_t len = dot2 ? (size_t)(dot2 - dot1 - 1) : strlen(dot1 + 1);
  if (len == 0 || len > 4)
    return 0;
  char minor[8];
  memcpy(minor, dot1 + 1, len);
  minor[len] = '\0';
  return atoi(minor) <= 12;
}

char **fabric_loader_versions(const char *mc_version, int *count_out) {
  *count_out = 0;
  const char *tmp = "/tmp/tmcl_fabric_loaders.json";
  char url[1024];
  snprintf(url, sizeof(url),
           "https://meta.fabricmc.net/v2/versions/loader/%s", mc_version);

  // 元数据很小：主机不可达时快速失败，别让 TUI 无限等
  HttpOpts opts = {0};
  opts.connect_timeout_sec = 10;
  opts.max_time_sec = 30;
  if (http_download_file(url, tmp, &opts) != HTTP_OK)
    return NULL;

  cJSON *arr = json_read_file(tmp);
  if (!arr || !cJSON_IsArray(arr)) {
    cJSON_Delete(arr);
    return NULL;
  }

  int total = cJSON_GetArraySize(arr);
  if (total == 0) {
    cJSON_Delete(arr);
    return NULL;
  }

  char **versions = malloc(total * sizeof(char *));
  int idx = 0;
  for (int i = 0; i < total; i++) {
    cJSON *item = cJSON_GetArrayItem(arr, i);
    cJSON *loader = cJSON_GetObjectItem(item, "loader");
    if (!loader)
      continue;
    cJSON *ver = cJSON_GetObjectItem(loader, "version");
    if (!ver || !cJSON_IsString(ver))
      continue;
    versions[idx++] = strdup(ver->valuestring);
  }
  cJSON_Delete(arr);
  *count_out = idx;
  return versions;
}

// Fabric Loader 版本选择器（ncurses UI）
char *pick_fabric_loader(char **versions, int count) {
  int sel = 0, scroll = 0;
  int row, col;
  while (1) {
    clear();
    getmaxyx(stdscr, row, col);
    (void)col; // row 用于可显示行数计算，col 未使用
    mvprintw(2, 4, "Select Fabric Loader version (%d available):", count);
    int max_disp = row - 6;
    if (sel < scroll)
      scroll = sel;
    if (sel >= scroll + max_disp)
      scroll = sel - max_disp + 1;
    if (scroll < 0)
      scroll = 0;

    for (int i = scroll; i < count && i < scroll + max_disp; i++) {
      if (i == sel)
        attron(A_REVERSE);
      mvprintw(4 + i - scroll, 6, "%s", versions[i]);
      if (i == sel)
        attroff(A_REVERSE);
    }
    if (scroll > 0)
      mvprintw(3, 6, "... more above ...");
    if (scroll + max_disp < count)
      mvprintw(4 + max_disp, 6, "... more below ...");
    mvprintw(row - 1, 4, "j/k: move  Enter: confirm  q: cancel");

    int c = getch();
    if ((c == 'j' || c == KEY_DOWN) && sel < count - 1)
      sel++;
    if ((c == 'k' || c == KEY_UP) && sel > 0)
      sel--;
    if (c == '\n')
      break;
    if (c == 'q') {
      clear();
      return NULL;
    }
  }
  clear();
  return strdup(versions[sel]);
}

// ======================== Maven metadata XML 解析 ========================
// 从 maven-metadata.xml 中提取所有匹配 mc_version 前缀的版本号
// 返回 strdup 的字符串数组，*count_out 为数量，调用者负责释放
// mc_type: Mojang 版本类型 ("release" / "snapshot" / "old_beta" / "old_alpha")
//          用于过滤 NeoForge 版本（release 时排除 alpha/beta/snapshot 版本）
//
// NeoForge 版本号与 MC 版本号的对应关系：
//   MC 1.20.n          →  NeoForge 20.n.x         (去除 "1." 前缀，原样保留)
//   MC 1.21   (无 .0)  →  NeoForge 21.0.x         (仅 1 段 → 补 .0)
//   MC 1.21.n          →  NeoForge 21.n.x         (2 段 → 原样)
//   MC 26.1   (无 .0)  →  NeoForge 26.1.0.x       (2 部分 → 补 .0)
//   MC 26.1.n          →  NeoForge 26.1.n.x       (3+ 部分 → 原样)
//   MC 26.2   (无 .0)  →  NeoForge 26.2.0.x       (2 部分 → 补 .0)
//
// 未来工作：对于 Forge（fcfg->has_promotions == 1），可以额外获取
// https://files.minecraftforge.net/net/minecraftforge/forge/promotions_slim.json
// 来获取 recommended / latest 标记，优先推荐这些版本给用户。
// 当前纯依赖 maven-metadata.xml 的版本列表已足够使用。
char **parse_maven_xml(const char *xml_data, const char *mc_version,
                              int *count_out, int neoforge_mode,
                              const char *mc_type) {
  *count_out = 0;
  if (!xml_data || !mc_version)
    return NULL;

  // 动态数组：边扫描边收集匹配的版本
  int cap = 0;
  char **result = NULL;
  const char *p = xml_data;
  char prefix[128]; // base_prefix(95) + "0-alpha."(8) 最坏 104，留余量
  char suffix_filter[32] = {
      0};                // 快照版精确匹配后缀（如 "+pre-3", "+snapshot-11"）
  int filter_stable = 0; // release 模式下过滤 alpha/snapshot NeoForge 版本
  if (neoforge_mode) {
    // === 解析 MC 版本号，检测快照/预发布后缀 ===
    // MC "26.1-pre-3" → clean="26.1", suffix_filter="+pre-3"
    // MC "26.1-snapshot-11" → clean="26.1", suffix_filter="+snapshot-11"
    // MC "26.1" → clean="26.1", suffix_filter=""（正式版）
    char clean_mc[64];
    snprintf(clean_mc, sizeof(clean_mc), "%s", mc_version);
    const char *suffix_patterns[] = {"-pre", "-snapshot", "-rc"};
    for (int si = 0; si < 3; si++) {
      char *dash = strstr(clean_mc, suffix_patterns[si]);
      if (dash) {
        // 存后缀供精确匹配：将 "-pre-3" 转为 "+pre-3"
        snprintf(suffix_filter, sizeof(suffix_filter), "+%s", dash + 1);
        *dash = '\0';
        break;
      }
    }

    const char *base = clean_mc;
    if (strncmp(base, "1.", 2) == 0)
      base += 2;

    // 统计 clean MC 版本的总点数，判断组成部分数量：
    //   1 个点 = 2 部分（如 1.21, 26.1, 26.2）→ 前缀需补 ".0."
    //   2+ 个点 = 3+ 部分（如 1.21.1, 26.1.2）→ 原样使用
    int total_dots = 0;
    for (const char *cp = clean_mc; *cp; cp++)
      if (*cp == '.')
        total_dots++;

    if (suffix_filter[0]) {
      // 快照/预发布版：使用 alpha 专用前缀，精确匹配 MC 版本号
      // MC "26.1-pre-3" → NeoForge 前缀 "26.1.0.0-alpha." + 后缀过滤 "+pre-3"
      // MC "26.1-snapshot-11" → 前缀 "26.1.0.0-alpha." + 后缀 "+snapshot-11"
      char base_prefix[96]; // base(≤63) + ".0."(3) 最坏 67
      if (total_dots == 1)
        snprintf(base_prefix, sizeof(base_prefix), "%s.0.", base);
      else
        snprintf(base_prefix, sizeof(base_prefix), "%s.", base);
      snprintf(prefix, sizeof(prefix), "%s0-alpha.", base_prefix);
    } else {
      // 正式版：普通前缀
      if (total_dots == 1)
        snprintf(prefix, sizeof(prefix), "%s.0.", base);
      else
        snprintf(prefix, sizeof(prefix), "%s.", base);
    }

    // MC 正式版（type == "release"）排除 alpha/snapshot 标记的 NeoForge 版本
    if (mc_type && strcmp(mc_type, "release") == 0)
      filter_stable = 1;
  } else {
    snprintf(prefix, sizeof(prefix), "%s-", mc_version);
  }
  size_t plen = strlen(prefix);

  while (*p) {
    // 找 <version> 标签
    const char *tag = strstr(p, "<version>");
    if (!tag)
      break;
    tag += 9; // 跳过 "<version>"
    const char *end = strstr(tag, "</version>");
    if (!end)
      break;

    size_t vlen = end - tag;
    if (vlen > 0 && vlen < 128 && strncmp(tag, prefix, plen) == 0) {
      // release 模式：过滤掉 MC 快照/预发布版对应的 NeoForge 版本
      // 这些版本号中含有 "alpha" 或 "snapshot" 标记
      // （如 26.1.0.0-alpha.14+snapshot-11 对应 MC 26.1-snapshot），
      // 但保留 -beta 后缀的版本（对应 MC 正式版，仅 NeoForge 自身为 beta 质量）
      // 注意：必须限制搜索范围不超过 </version>（end 指针），
      // 否则 strstr 会跨越当前标签匹配到后续版本的内容
      if (filter_stable) {
        const char *rest = tag + plen;
        const char *alpha_pos = strstr(rest, "alpha");
        const char *snap_pos = strstr(rest, "snapshot");
        if ((alpha_pos && alpha_pos < end) || (snap_pos && snap_pos < end)) {
          p = end + 10;
          continue;
        }
      }

      // 快照/预发布版：精确匹配后缀（如 "+pre-3", "+snapshot-11"）
      // MC "26.1-pre-3" 只应匹配 NeoForge "26.1.0.0-alpha.X+pre-3" 版本
      // 注意：同样必须限制搜索范围不超过 </version>，防止跨标签误匹配
      if (suffix_filter[0]) {
        const char *sfound = strstr(tag, suffix_filter);
        if (!sfound || sfound >= end) {
          p = end + 10;
          continue;
        }
      }

      // 匹配：扩展容量
      if (*count_out >= cap) {
        int new_cap = cap ? cap * 2 : 32;
        char **new_result = realloc(result, new_cap * sizeof(char *));
        if (!new_result) {
          for (int k = 0; k < *count_out; k++)
            free(result[k]);
          free(result);
          *count_out = 0;
          return NULL;
        }
        result = new_result;
        cap = new_cap;
      }
      char *ver = malloc(vlen + 1);
      memcpy(ver, tag, vlen);
      ver[vlen] = '\0';
      result[*count_out] = ver;
      (*count_out)++;
    }
    p = end + 10; // 跳过 "</version>"
  }

  // 反转数组使新版本在前（XML 中旧版本在前）
  if (result && *count_out > 1) {
    // 按版本号降序排列（高版本在前），数值感知比较
    for (int i = 0; i < *count_out - 1; i++) {
      for (int j = 0; j < *count_out - 1 - i; j++) {
        const char *a = result[j];
        const char *b = result[j + 1];
        int cmp = 0;
        while (*a && *b && cmp == 0) {
          if (*a >= '0' && *a <= '9' && *b >= '0' && *b <= '9') {
            long na = strtol(a, (char **)&a, 10);
            long nb = strtol(b, (char **)&b, 10);
            if (na < nb)
              cmp = -1;
            else if (na > nb)
              cmp = 1;
          } else {
            if (*a < *b)
              cmp = -1;
            else if (*a > *b)
              cmp = 1;
            a++;
            b++;
          }
        }
        if (cmp == 0) {
          if (*a)
            cmp = 1;
          else if (*b)
            cmp = -1;
        }
        if (cmp < 0) {
          char *tmp = result[j];
          result[j] = result[j + 1];
          result[j + 1] = tmp;
        }
      }
    }
  }
  return result;
}

// ======================== Forge/NeoForge 版本选择器 ========================
char *pick_forge_version(char **versions, int count,
                                const ForgeConfig *fcfg) {
  int sel = 0, scroll = 0;
  int row, col;
  char label[32];
  snprintf(label, sizeof(label), "%s", fcfg->artifact_id);
  // 首字母大写
  if (label[0] >= 'a' && label[0] <= 'z')
    label[0] -= 32;

  while (1) {
    clear();
    getmaxyx(stdscr, row, col);
    (void)col; // row 用于可显示行数计算，col 未使用
    mvprintw(2, 4, "Select %s version (%d available):", label, count);
    int max_disp = row - 6;
    if (sel < scroll)
      scroll = sel;
    if (sel >= scroll + max_disp)
      scroll = sel - max_disp + 1;
    if (scroll < 0)
      scroll = 0;

    for (int i = scroll; i < count && i < scroll + max_disp; i++) {
      if (i == sel)
        attron(A_REVERSE);
      mvprintw(4 + i - scroll, 6, "%s", versions[i]);
      if (i == sel)
        attroff(A_REVERSE);
    }
    if (scroll > 0)
      mvprintw(3, 6, "... more above ...");
    if (scroll + max_disp < count)
      mvprintw(4 + max_disp, 6, "... more below ...");
    mvprintw(row - 1, 4, "j/k: move  Enter: confirm  q: cancel");

    int c = getch();
    if ((c == 'j' || c == KEY_DOWN) && sel < count - 1)
      sel++;
    if ((c == 'k' || c == KEY_UP) && sel > 0)
      sel--;
    if (c == '\n')
      break;
    if (c == 'q') {
      clear();
      return NULL;
    }
  }
  clear();
  return strdup(versions[sel]);
}
