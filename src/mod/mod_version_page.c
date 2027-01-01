#include "mod_version_page.h"
#include "../version/version.h"
#include "common/http.h"
#include "common/json.h"
#include "common/log.h"
#include "mod_deps.h"
#include "new_mod.h"
#include <cjson/cJSON.h>
#include <dirent.h>
#include <ncurses.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

// ========== 初始化（下载 + 解析 + 过滤）==========
bool mod_version_init(ModVersionState *state, NewModState *NewModState) {
  int row, col;
  getmaxyx(stdscr, row, col);
  (void)col;
  state->action_count = 2;
  state->selected = 0;
  state->scroll_offset = 0;

  snprintf(state->mods_dir, sizeof(state->mods_dir), "%s",
           NewModState->mods_dir);
  snprintf(state->modloader, sizeof(state->modloader), "%s",
           NewModState->modloader);
  snprintf(state->mc_version, sizeof(state->mc_version), "%s",
           NewModState->mc_version);
  snprintf(state->install_as, sizeof(state->install_as), "%s", "");

  mvprintw(row - 2, 0, "loading ......");
  refresh();

  // ----- 下载 JSON -----
  char url[2048];
  char api_header[256];
  const char *headers[1] = {0};
  int header_count = 0;
  const char *tmp_file;
  HttpOpts opts = {0};
  opts.max_time_sec = 20;
  opts.no_follow_redirects = 1;

  if (strcmp(NewModState->source, "Modrinth") == 0) {
    snprintf(url, sizeof(url),
             "https://api.modrinth.com/v2/project/%s/version",
             NewModState->mod_id);
    tmp_file = "/tmp/tmcl_mod_version.json";
  } else { // CurseForge
    int lt = curseforge_loader_id(NewModState->loader);
    // 只有 mc_version 非空才加 gameVersion 过滤
    char gameVer_param[96] = "";
    if (NewModState->mc_version[0])
      snprintf(gameVer_param, sizeof(gameVer_param), "gameVersion=%s",
               NewModState->mc_version);
    // loader 参数：前置有 gameVersion 时加 &，否则直接写（作为首个参数不加 &）
    char loader_param[32] = "";
    if (lt > 0)
      snprintf(loader_param, sizeof(loader_param), "%smodLoaderType=%d",
               gameVer_param[0] ? "&" : "", lt);
    snprintf(api_header, sizeof(api_header), "x-api-key: %s",
             CURSEFORGE_API_KEY);
    headers[header_count++] = api_header;
    snprintf(url, sizeof(url),
             "https://api.curseforge.com/v1/mods/%s/files?"
             "%s%s",
             NewModState->mod_id, gameVer_param, loader_param);
    tmp_file = "/tmp/tmcl_cf_mod_version.json";
  }
  opts.headers = headers;
  opts.header_count = header_count;

  if (http_download_file(url, tmp_file, &opts) != HTTP_OK) {
    clear();
    printw("FIELD to download !!!");
    printw("Press any key to continue");
    getch();
    return 1;
  }

  // ----- 统一解析（含过滤）-----
  state->mod_version_root = json_read_file(tmp_file);
  if (!state->mod_version_root) {
    clear();
    printw("FIELD to parse json file !!!");
    printw("Press any key to continue");
    getch();
    return 1;
  }

  int src = (strcmp(NewModState->source, "Modrinth") == 0)
                ? SOURCE_MODRINTH
                : SOURCE_CURSEFORGE;
  state->count_all = mod_api_parse_versions(state->mod_version_root, src,
                                            state->mc_version,
                                            state->modloader,
                                            &state->versions);
  state->count_flitered = state->count_all;

  if (state->count_flitered == 0) {
    clear();
    printw("There is nothing to download !!!");
    printw("Press any key to continue");
    getch();
    return 1;
  }
  return 0;
}

// =============== 渲染打印 ===============
void rander_mod_version(ModVersionState *state, NewModState *NewModState) {
  clear();
  int row, col;
  getmaxyx(stdscr, row, col);

  // ---------- top bar ----------
  mvprintw(0, 0, "Install ");
  attron(A_BOLD);
  printw("%s", NewModState->mod_title);
  attroff(A_BOLD);
  printw(" for ");
  attron(A_BOLD);
  printw("%s", NewModState->version_name);
  attroff(A_BOLD);
  // 括号前部显示要安装的 MC 版本，modloader 带色
  printw(" (");
  if (state->mc_version[0])
    printw("%s ", state->mc_version);
  int mc = modloader_color(NewModState->modloader, 0);
  if (mc)
    attron(COLOR_PAIR(mc));
  printw("%s", NewModState->modloader);
  if (mc)
    attroff(COLOR_PAIR(mc));
  printw(")");

  // ---------- 版本列表 ----------
  if (state->versions && state->count_flitered > 0) {
    for (int i = 0; i < state->count_flitered && 2 * i <= row; i++) {
      int idx = i + state->scroll_offset;
      if (idx >= state->count_flitered)
        break;
      ModVersion *mv = &state->versions[idx];
      bool selected = (idx == state->selected);
      if (selected)
        attron(A_REVERSE);
      mvprintw(2 + 2 * i, 0, "%-*s", col, " ");
      mvprintw(3 + 2 * i, 0, "%-*s", col, " ");

      // 第一行: 类型+版本号+下载量
      attron(A_BOLD);
      mvprintw(2 + 2 * i, 0, " %2d ", idx);
      // release_type 着色：A 红 / B 黄 / R 绿
      if (mv->release_type >= 0 && mv->release_type <= 2) {
        const char *type_char = "RBA";
        int tc = release_type_color(mv->release_type, selected);
        attron(COLOR_PAIR(tc));
        printw("%c", type_char[mv->release_type]);
        attroff(COLOR_PAIR(tc));
      } else {
        printw("U");
      }
      printw(" %s", mv->version_number);
      attroff(A_BOLD);
      printw("  D:%d", mv->downloads);

      // 第二行: game_versions + loaders
      move(3 + 2 * i, 4);
      printw("%s %s", mv->game_versions, mv->loaders);

      if (selected)
        attroff(A_REVERSE);
    }
  } else {
    mvprintw(2, 3, "There is no version to install");
    mvprintw(3, 3,
             "You may change your filter conditions (minecraft version and "
             "modloader) below.");
  }

  // ---------- bottom bar ----------
  mvprintw(row - 3, 0, "%-*s", col, " ");
  mvprintw(row - 2, 0, "%-*s", col, " ");
  mvprintw(row - 1, 0, "%-*s", col, " ");
  const char *fmt[] = {"[i]nstall", "[a]s"};
  int cx = 0;
  for (int i = 0; i < state->action_count; i++) {
    if (i == state->action_sel)
      attron(A_REVERSE);
    mvprintw(row - 2, cx, "%s", fmt[i]);
    if (i == state->action_sel)
      attroff(A_REVERSE);
    cx += (int)strlen(fmt[i]) + 1; // 操作之间隔一个空格
  }

  // 最后一行顶格显示下载路径（[a]s 可编辑）
  mvprintw(row - 1, 0, "%.*s", col > 0 ? col : 0, state->install_as);
}

// UTF-8 字符边界：从 pos 向前退一个完整字符
static size_t prev_char_pos(const char *s, size_t pos) {
  if (pos == 0)
    return 0;
  pos--;
  while (pos > 0 && ((unsigned char)s[pos] & 0xC0) == 0x80)
    pos--;
  return pos;
}

// UTF-8 字符边界：从 pos 向后前进一个完整字符
static size_t next_char_pos(const char *s, size_t len, size_t pos) {
  if (pos >= len)
    return len;
  pos++;
  while (pos < len && ((unsigned char)s[pos] & 0xC0) == 0x80)
    pos++;
  return pos;
}

// 在倒数第一行编辑下载路径；初始内容为当前 install_as，Enter 确认、Esc 取消
static void edit_install_as(ModVersionState *state) {
  char buf[1280];
  snprintf(buf, sizeof(buf), "%s", state->install_as);
  size_t len = strlen(buf);
  size_t cursor = len;

  curs_set(1);
  while (1) {
    int row, col;
    getmaxyx(stdscr, row, col);
    if (row <= 0 || col <= 0)
      break;

    // 长路径水平滚动，保证光标可见（按字节滚动，ASCII 路径为主）
    size_t offset = 0;
    if ((int)cursor >= col) {
      offset = cursor - (size_t)(col - 1);
      while (offset < cursor && ((unsigned char)buf[offset] & 0xC0) == 0x80)
        offset++;
    }
    move(row - 1, 0);
    clrtoeol();
    if (buf[offset])
      addnstr(buf + offset, col - 1);
    move(row - 1, (int)(cursor - offset));
    refresh();

    int c = getch();
    if (c == '\n' || c == '\r' || c == KEY_ENTER) {
      if (len > 0)
        snprintf(state->install_as, sizeof(state->install_as), "%s", buf);
      break;
    }
    if (c == 27 || c == 3) // Esc / Ctrl-C 取消
      break;
    if (c == KEY_LEFT) {
      cursor = prev_char_pos(buf, cursor);
      continue;
    }
    if (c == KEY_RIGHT) {
      cursor = next_char_pos(buf, len, cursor);
      continue;
    }
    if (c == KEY_HOME) {
      cursor = 0;
      continue;
    }
    if (c == KEY_END) {
      cursor = len;
      continue;
    }
    if (c == KEY_BACKSPACE || c == 127 || c == 8) {
      if (cursor > 0) {
        size_t start = prev_char_pos(buf, cursor);
        memmove(buf + start, buf + cursor, len - cursor + 1);
        len -= cursor - start;
        cursor = start;
      }
      continue;
    }
    if (c == KEY_DC) {
      if (cursor < len) {
        size_t end = next_char_pos(buf, len, cursor);
        memmove(buf + cursor, buf + end, len - end + 1);
        len -= end - cursor;
      }
      continue;
    }
    if (c < 0 || c > 255)
      continue; // 功能键 / KEY_RESIZE
    unsigned char b = (unsigned char)c;
    if (b < 32)
      continue; // 控制字符
    if (len + 1 >= sizeof(buf))
      continue; // 已满
    memmove(buf + cursor + 1, buf + cursor, len - cursor + 1);
    buf[cursor] = (char)c;
    len++;
    cursor++;
  }
  curs_set(0);
}

// 0=已完成下载（返回搜索页），-1=取消（留在版本列表页）
int aaction_install(ModVersionState *state, NewModState *NewModState) {
  ModVersion *mv = &state->versions[state->selected];
  char dest[1280];
  if (state->install_as[0])
    snprintf(dest, sizeof(dest), "%s", state->install_as);
  else
    snprintf(dest, sizeof(dest), "%s/%s", state->mods_dir, mv->filename);
  int src = (strcmp(NewModState->source, "Modrinth") == 0)
                ? SOURCE_MODRINTH
                : SOURCE_CURSEFORGE;
  endwin();
  if (mv->dep_count > 0) {
    log_task_open("Installing " B("%s"), mv->filename);
    log_phase(LOG_INFO, "Target version: %s (%s, %s)",
              NewModState->version_name, state->mc_version,
              state->modloader);
    log_phase(LOG_INFO, "Target path: %s", dest);
    int rc = mod_deps_run(state->mods_dir, state->mc_version,
                          state->modloader, src, NewModState->mod_id,
                          NewModState->mod_title, mv->filename, dest,
                          mv->download_url, mv->deps, mv->dep_count);
    if (rc != 0) { // 取消(-1)或下载失败(1)：暂停后留在版本列表页，不返回搜索页
      printf("\nPress [ENTER] to return.");
      getchar();
      refresh();
      return -1;
    }
    printf("\nPress [ENTER] to return.");
    getchar();
    refresh();
    return 0;
  }
  // 无依赖：保持现状
  HttpOpts opts = {0};
  opts.max_time_sec = 1200; // 大文件慢网络需要长时间；后续做成配置项
  log_task_open("Downloading " B("%s"), mv->filename);
  log_phase(LOG_INFO, "Target path: %s", dest);
  // 执行下载
  if (http_download_file(mv->download_url, dest, &opts) != HTTP_OK)
    log_task(LOG_ERR, "ERROR: download failed: " B("%s"), mv->filename);
  else
    log_task(LOG_OK, "Download complete: " B("%s"), mv->filename);
  printf("\nPress [ENTER] to return.");
  getchar();
  refresh();
  return 0;
}

// ========== 主函数 ==========
void mod_version_page(ModVersionState *state, NewModState *NewModState) {
  if (mod_version_init(state, NewModState))
    return;
  int pre_selected = -1;

  while (1) {
    int row, col;
    getmaxyx(stdscr, row, col);
    (void)col;

    if (state->selected != pre_selected && state->count_flitered > 0) {
      ModVersion *mv = &state->versions[state->selected];
      snprintf(state->install_as, sizeof(state->install_as), "%s/%s",
               state->mods_dir, mv->filename);
      pre_selected = state->selected;
    }

    rander_mod_version(state, NewModState);
    int c = getch();

    // 列表导航: j/k/↓/↑
    if ((c == 'j' || c == KEY_DOWN) && state->count_flitered > 0 &&
        state->selected < state->count_flitered - 1) {
      state->selected++;
    }
    if ((c == 'k' || c == KEY_UP) && state->selected > 0) {
      state->selected--;
    }

    // offset
    if (2 * state->selected > row - 7 + 2 * state->scroll_offset)
      state->scroll_offset++;
    if (state->selected < state->scroll_offset)
      state->scroll_offset--;

    // 操作栏导航: h/←, l/→
    if (c == 'h' || c == KEY_LEFT)
      state->action_sel =
          (state->action_sel + state->action_count - 1) % state->action_count;
    if (c == 'l' || c == KEY_RIGHT)
      state->action_sel = (state->action_sel + 1) % state->action_count;

    int action = -1;
    switch (c) {
    case 'i':
      state->action_sel = 0;
      action = 0;
      break;
    case 'a':
      state->action_sel = 1;
      action = 1;
      break;
    case '\n':
      action = state->action_sel;
      break;
    case 'q':
      clear();
      free(state->versions);
      state->versions = NULL;
      return;
      break;
    }

    switch (action) {
    case 0:
      if (aaction_install(state, NewModState) == 0) {
        free(state->versions);
        state->versions = NULL;
        return;
      }
      break; // 取消：留在版本列表页循环
    case 1:
      edit_install_as(state);
      break;
    }
  }
  clear();
}
