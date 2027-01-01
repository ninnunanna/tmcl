#define _GNU_SOURCE
// install_ui.c — 安装页选择器与版本列表
#include "install_internal.h"
#include <cjson/cJSON.h>
#include <ncurses.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common/http.h"
#include "common/json.h"

// ======================== Mod Loader 选择器 ========================
// 抽出绘制：安装页联网取 loader 版本时也要停在这一页，只把底部提示换成进度
void show_modloader_page(int sel, const char *status) {
  const char *opts[] = {"vanilla", "fabric", "forge", "neoforge"};
  int row, col;
  getmaxyx(stdscr, row, col);
  clear();
  mvprintw(2, 4, "Select mod loader:");
  for (int i = 0; i < 4; i++) {
    if (i == sel)
      attron(A_REVERSE);
    mvprintw(4 + i, 6, "%s", opts[i]);
    if (i == sel)
      attroff(A_REVERSE);
  }
  if (status && status[0])
    mvprintw(row - 1, 4, "%.*s", col > 8 ? col - 6 : 0, status);
  else
    // mvprintw(row - 1, 4, "j/k: move  Enter: confirm  q: cancel");
    refresh();
}

int pick_modloader(int cur) {
  int sel = cur;
  while (1) {
    show_modloader_page(sel, NULL);
    int c = getch();
    if ((c == 'j' || c == KEY_DOWN) && sel < 3)
      sel++;
    if ((c == 'k' || c == KEY_UP) && sel > 0)
      sel--;
    if (c == '\n')
      break;
    if (c == 'q') {
      sel = cur;
      break;
    }
  }
  clear();
  return sel;
}

// ======================== 清理 ========================
void cleanup_install(InstallState *s) {
  if (s->version_list) {
    for (int i = 0; i < s->versions_count; i++)
      free(s->version_list[i]);
    free(s->version_list);
    s->version_list = NULL;
  }
  if (s->version_urls) {
    for (int i = 0; i < s->versions_count; i++)
      free(s->version_urls[i]);
    free(s->version_urls);
    s->version_urls = NULL;
  }
  s->versions_count = 0;
}

// ======================== Type 选择器 ========================
int pick_type(int cur) {
  const char *opts[] = {"release", "snapshot", "old_beta", "old_alpha"};
  int sel = cur;
  while (1) {
    clear();
    mvprintw(2, 4, "Select version type:");
    for (int i = 0; i < 4; i++) {
      if (i == sel)
        attron(A_REVERSE);
      mvprintw(4 + i, 6, "%s", opts[i]);
      if (i == sel)
        attroff(A_REVERSE);
    }
    int row, col;
    getmaxyx(stdscr, row, col);
    (void)col;
    // mvprintw(row - 1, 4, "j/k: move  Enter: confirm  q: cancel");
    int c = getch();
    if ((c == 'j' || c == KEY_DOWN) && sel < 3)
      sel++;
    if ((c == 'k' || c == KEY_UP) && sel > 0)
      sel--;
    if (c == '\n')
      break;
    if (c == 'q') {
      sel = cur;
      break;
    }
  }
  clear();
  return sel;
}

// ======================== 从云端拉取版本列表 ========================
int fetch_versions(InstallState *s, const char *type_filter) {
  cleanup_install(s);

  const char *tmp = "/tmp/tmcl_manifest.json";
  // manifest 只有几百 KB：连不上时别让安装页无限等
  HttpOpts opts = {0};
  opts.connect_timeout_sec = 10;
  opts.max_time_sec = 60;
  if (http_download_file(MANIFEST_URL, tmp, &opts) != HTTP_OK)
    return 0;

  cJSON *root = json_read_file(tmp);
  if (!root)
    return 0;

  cJSON *versions = cJSON_GetObjectItem(root, "versions");
  if (!versions || !cJSON_IsArray(versions)) {
    cJSON_Delete(root);
    return 0;
  }

  // 两遍扫描：先数匹配的，再分配
  int count = 0;
  cJSON *v;
  cJSON_ArrayForEach(v, versions) {
    cJSON *t = cJSON_GetObjectItem(v, "type");
    if (t && cJSON_IsString(t) && strcmp(t->valuestring, type_filter) == 0)
      count++;
    if (count >= MAX_VERSIONS)
      break;
  }

  if (count == 0) {
    cJSON_Delete(root);
    return 0;
  }

  s->version_list = malloc(count * sizeof(char *));
  s->version_urls = malloc(count * sizeof(char *));
  if (!s->version_list || !s->version_urls) {
    cJSON_Delete(root);
    return 0;
  }

  int idx = 0;
  cJSON_ArrayForEach(v, versions) {
    cJSON *t = cJSON_GetObjectItem(v, "type");
    if (!t || !cJSON_IsString(t) || strcmp(t->valuestring, type_filter) != 0)
      continue;
    cJSON *id = cJSON_GetObjectItem(v, "id");
    cJSON *url = cJSON_GetObjectItem(v, "url");
    if (id && cJSON_IsString(id) && url && cJSON_IsString(url)) {
      s->version_list[idx] = strdup(id->valuestring);
      s->version_urls[idx] = strdup(url->valuestring);
      idx++;
    }
    if (idx >= count)
      break;
  }
  s->versions_count = count;
  cJSON_Delete(root);
  return count;
}

// ======================== Version 选择器（带滚动） ========================
int pick_version(InstallState *s) {
  int sel = s->version_sel;
  int scroll = s->version_scroll;
  int row, col;
  while (1) {
    clear();
    getmaxyx(stdscr, row, col);
    (void)col; // row 用于可显示行数计算，col 未使用
    mvprintw(2, 4, "Select version (%d available):", s->versions_count);
    int max_disp = row - 6;
    if (sel < scroll)
      scroll = sel;
    if (sel >= scroll + max_disp)
      scroll = sel - max_disp + 1;
    if (scroll < 0)
      scroll = 0;

    for (int i = scroll; i < s->versions_count && i < scroll + max_disp; i++) {
      if (i == sel)
        attron(A_REVERSE);
      mvprintw(4 + i - scroll, 6, "%s", s->version_list[i]);
      if (i == sel)
        attroff(A_REVERSE);
    }
    if (scroll > 0)
      mvprintw(3, 6, "... more above ...");
    if (scroll + max_disp < s->versions_count)
      mvprintw(4 + max_disp, 6, "... more below ...");
    // mvprintw(row - 1, 4, "j/k: move  Enter: confirm  q: cancel");

    int c = getch();
    if ((c == 'j' || c == KEY_DOWN) && sel < s->versions_count - 1)
      sel++;
    if ((c == 'k' || c == KEY_UP) && sel > 0)
      sel--;
    if (c == '\n')
      break;
    if (c == 'q') {
      sel = -1;
      break;
    }
  }
  clear();
  s->version_sel = (sel >= 0) ? sel : 0;
  s->version_scroll = scroll;
  return sel;
}

// ======================== Name 输入 ========================
void input_name(char *buf, size_t size) {
  echo();
  curs_set(1);
  clear();
  mvprintw(3, 4, "Enter version name:");
  mvprintw(5, 4, "(letters, digits, '-', '_', '.' only)");
  mvprintw(7, 4, "Name: ");

  char tmp[64] = {0};
  getnstr(tmp, sizeof(tmp) - 1);

  // 过滤非法字符
  char clean[64] = {0};
  int j = 0;
  for (int i = 0; tmp[i] && j < (int)sizeof(clean) - 1; i++) {
    char c = tmp[i];
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') {
      clean[j++] = c;
    }
  }
  clean[j] = '\0';
  if (clean[0] != '\0') {
    strncpy(buf, clean, size - 1);
    buf[size - 1] = '\0';
  }

  noecho();
  curs_set(0);
  clear();
}
