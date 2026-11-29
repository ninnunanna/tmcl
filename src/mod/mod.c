#define _GNU_SOURCE
// mod.c — 模组列表管理
#include "mod.h"
#include "../version/version.h"
#include "mod_jar.h"
#include "new_mod.h"
#include <dirent.h>
#include <ncurses.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

// ---- 初始化模组列表 ----
void mod_init(ModState *state, VersionState *VersionState) {
  memset(state, 0, sizeof(*state));
  bool isolated =
      VersionState->versions[VersionState->selected_version].isolate;
  snprintf(state->version_name, sizeof(state->version_name), "%s",
           VersionState->versions[VersionState->selected_version].name);
  // selected_version_dir 声明 2048，实际内容 <300，按 version_dir 容量截断
  snprintf(state->version_dir, sizeof(state->version_dir), "%.*s",
           (int)sizeof(state->version_dir) - 1,
           VersionState->selected_version_dir);
  snprintf(state->modloader, sizeof(state->modloader), "%s",
           VersionState->versions[VersionState->selected_version].modloader);
  snprintf(state->version, sizeof(state->version), "%s",
           VersionState->versions[VersionState->selected_version].version);

  // 确定 mods 目录（path + "/mods" 按 mods_dir 容量截断，实际内容远小于容量）
  if (isolated) {
    snprintf(state->mods_dir, sizeof(state->mods_dir), "%.*s/mods",
             (int)sizeof(state->mods_dir) - 6, state->version_dir);
  } else {
    snprintf(state->mods_dir, sizeof(state->mods_dir), "%.*s/mods",
             (int)sizeof(state->mods_dir) - 6, VersionState->game_dir);
  }

  // 创建目录（如果不存在）
  mkdir(state->mods_dir, 0755);

  // 扫描 .jar 和 .jar.disabled 文件
  DIR *dir = opendir(state->mods_dir);
  if (!dir)
    return;

  // 第一遍：计数
  struct dirent *entry;
  while ((entry = readdir(dir)) != NULL) {
    const char *name = entry->d_name;
    size_t nlen = strlen(name);
    if (nlen > 13 && strcmp(name + nlen - 13, ".jar.disabled") == 0)
      state->count++;
    else if (nlen > 4 && strcmp(name + nlen - 4, ".jar") == 0)
      state->count++;
  }

  if (state->count == 0) {
    closedir(dir);
    return;
  }

  // 第二遍：分配并填充
  state->entries = calloc(state->count, sizeof(ModEntry));
  if (!state->entries) {
    state->count = 0;
    closedir(dir);
    return;
  }

  rewinddir(dir);
  int idx = 0;
  // 目录在两遍之间变化时也不越界；用实际填入数覆盖第一遍的计数
  while (idx < state->count && (entry = readdir(dir)) != NULL) {
    const char *name = entry->d_name;
    size_t nlen = strlen(name);
    int disabled;
    if (nlen > 13 && strcmp(name + nlen - 13, ".jar.disabled") == 0) {
      // 显示名去掉 .disabled，实际路径仍用带后缀的 d_name
      snprintf(state->entries[idx].file, sizeof(state->entries[idx].file),
               "%.*s", (int)(nlen - 9), name);
      disabled = 1;
    } else if (nlen > 4 && strcmp(name + nlen - 4, ".jar") == 0) {
      snprintf(state->entries[idx].file, sizeof(state->entries[idx].file), "%s",
               name);
      disabled = 0;
    } else {
      continue; // 第一遍已过滤，这里防御性跳过
    }
    state->entries[idx].disabled = disabled;

    // 路径：mods_dir(1024) + "/" + 文件名(255) + ".disabled"(9) + NUL
    char path[1300];
    snprintf(path, sizeof(path), "%s/%s", state->mods_dir, name);

    struct stat st;
    if (stat(path, &st) == 0)
      state->entries[idx].size = (long long)st.st_size;
    else
      state->entries[idx].size = -1;

    ModMeta meta;
    if (mod_jar_read(path, &meta)) {
      snprintf(state->entries[idx].id, sizeof(state->entries[idx].id), "%s",
               meta.id);
      snprintf(state->entries[idx].name, sizeof(state->entries[idx].name), "%s",
               meta.name);
      snprintf(state->entries[idx].version, sizeof(state->entries[idx].version),
               "%s", meta.version);
    }

    // 没有名字时回退为去掉 .jar 的文件名
    if (state->entries[idx].name[0] == '\0') {
      snprintf(state->entries[idx].name, sizeof(state->entries[idx].name), "%s",
               state->entries[idx].file);
      size_t flen = strlen(state->entries[idx].name);
      if (flen > 4 && strcmp(state->entries[idx].name + flen - 4, ".jar") == 0)
        state->entries[idx].name[flen - 4] = '\0';
    }

    idx++;
  }
  state->count = idx;
  closedir(dir);
}

// ---- 大小格式化 ----
// <1 KiB: B；<1 MiB: KB；<1 GiB: MB；否则 GB；size<0 输出空串
static void format_size(long long size, char *out, size_t out_size) {
  if (size < 0) {
    out[0] = '\0';
    return;
  }
  if (size < 1024)
    snprintf(out, out_size, "%lld B", size);
  else if (size < 1024LL * 1024)
    snprintf(out, out_size, "%.0f KB", (double)size / 1024.0);
  else if (size < 1024LL * 1024 * 1024)
    snprintf(out, out_size, "%.1f MB", (double)size / (1024.0 * 1024.0));
  else
    snprintf(out, out_size, "%.1f GB",
             (double)size / (1024.0 * 1024.0 * 1024.0));
}

// ---- 渲染模组列表 ----
static void render_mod_list(ModState *state, int row, int col) {
  clear();

  // 标题: Mods for: <version_name> (<modloader>)
  mvprintw(0, 0, "Mods for: ");
  attron(A_BOLD);
  printw("%s", state->version_name);
  attroff(A_BOLD);

  // modloader 带色
  printw(" (");
  int mc = modloader_color(state->modloader, 0);
  if (mc)
    attron(COLOR_PAIR(mc));
  printw("%s", state->modloader);
  if (mc)
    attroff(COLOR_PAIR(mc));
  printw(")");

  // 列表区域：标题 y=0，more above y=1，列表从 y=2 开始，每项 2 行
  int list_y = 2;
  int max_display = (row - 4) / 2;
  if (max_display < 1)
    max_display = 1;

  // 序号列宽：至少 3，够显示最大序号；序号与名字之间留一列
  int digits = 1;
  for (int n = state->count; n >= 10; n /= 10)
    digits++;
  int num_w = digits > 3 ? digits : 3;
  if (num_w > 20) // 极端 count 下限制宽度，保证序号格式化不溢出
    num_w = 20;
  int name_x = num_w + 1;

  // 选中项越界时先夹回有效范围
  if (state->count > 0) {
    if (state->selected < 0)
      state->selected = 0;
    if (state->selected >= state->count)
      state->selected = state->count - 1;
  } else {
    state->selected = 0;
  }

  // 滚动调整，并 clamp 到有效范围
  if (state->selected < state->scroll)
    state->scroll = state->selected;
  if (state->selected >= state->scroll + max_display)
    state->scroll = state->selected - max_display + 1;
  int max_scroll = state->count - max_display;
  if (max_scroll < 0)
    max_scroll = 0;
  if (state->scroll > max_scroll)
    state->scroll = max_scroll;
  if (state->scroll < 0)
    state->scroll = 0;

  if (state->scroll > 0)
    mvprintw(1, 2, "...more above...");

  if (state->count == 0) {
    attron(A_DIM);
    mvprintw(list_y, 4, "(no mods installed)");
    attroff(A_DIM);
  } else {
    for (int i = 0; i < max_display && state->scroll + i < state->count; i++) {
      int idx = state->scroll + i;
      int y = list_y + i * 2;
      ModEntry *e = &state->entries[idx];
      int sel = idx == state->selected;
      int dis = e->disabled;

      // 选中项先用反色填满两行，避免长行残留
      if (sel) {
        attron(A_REVERSE);
        mvhline(y, 0, ' ', col);
        mvhline(y + 1, 0, ' ', col);
        attroff(A_REVERSE);
      }

      // 序号：右对齐；禁用淡色
      char numbuf[64];
      snprintf(numbuf, sizeof(numbuf), "%*d", num_w, idx + 1);
      if (sel)
        attron(A_REVERSE);
      if (dis)
        attron(A_DIM);
      mvaddnstr(y, 0, numbuf, col);
      if (dis)
        attroff(A_DIM);
      if (sel)
        attroff(A_REVERSE);

      // 名字：禁用时先画 * 和一个空格，名字从 name_x+2 开始
      int name_start = name_x + (dis ? 2 : 0);
      int avail = col - name_start;
      if (avail < 0)
        avail = 0;

      // 截断：先给版本留 strlen(version)+1，版本也放不下时只画名字
      int name_len = (int)strlen(e->name);
      int ver_len = (int)strlen(e->version);
      int draw_name = name_len;
      int draw_ver = ver_len;
      if (ver_len > 0) {
        int room = avail - ver_len - 1;
        if (room >= 1) {
          if (draw_name > room)
            draw_name = room;
        } else {
          draw_ver = 0;
          if (draw_name > avail)
            draw_name = avail;
        }
      } else if (draw_name > avail) {
        draw_name = avail;
      }

      if (sel)
        attron(A_REVERSE);
      attron(COLOR_PAIR(sel ? 8 : 3));
      if (!dis)
        attron(A_BOLD);
      if (dis && name_x < col) {
        attron(A_DIM);
        mvaddch(y, name_x, '*');
        attroff(A_DIM);
      }
      if (draw_name > 0)
        mvaddnstr(y, name_start, e->name, draw_name);
      if (!dis)
        attroff(A_BOLD);
      attroff(COLOR_PAIR(sel ? 8 : 3));
      if (sel)
        attroff(A_REVERSE);

      // 版本：名字后空一格；禁用淡色
      if (draw_ver > 0) {
        int ver_x = name_start + draw_name + 1;
        int ver_room = col - ver_x;
        if (ver_room > 0) {
          if (draw_ver > ver_room)
            draw_ver = ver_room;
          if (sel)
            attron(A_REVERSE);
          if (dis)
            attron(A_DIM);
          mvaddnstr(y, ver_x, e->version, draw_ver);
          if (dis)
            attroff(A_DIM);
          if (sel)
            attroff(A_REVERSE);
        }
      }

      // 第二行：文件名 + 三空格 + 大小
      char detail[320];
      char size_str[32];
      format_size(e->size, size_str, sizeof(size_str));
      if (size_str[0])
        snprintf(detail, sizeof(detail), "%s   %s", e->file, size_str);
      else
        snprintf(detail, sizeof(detail), "%s", e->file);

      int detail_room = col - name_x;
      if (detail_room > 0) {
        if (sel)
          attron(A_REVERSE);
        if (dis)
          attron(A_DIM);
        mvaddnstr(y + 1, name_x, detail, detail_room);
        if (dis)
          attroff(A_DIM);
        if (sel)
          attroff(A_REVERSE);
      }
    }
  }

  // 下方还有内容
  int more_y = list_y + max_display * 2;
  if (more_y < row - 1 && state->scroll + max_display < state->count)
    mvprintw(more_y, 2, "...more below...");

  // 底部操作栏
  const char *fmt[] = {"[a]ble", "[n]ew", "[d]elete"};
  int cx = 0;
  for (int i = 0; i < 3; i++) {
    if (i == state->action_sel)
      attron(A_REVERSE);
    mvprintw(row - 1, cx, "%s", fmt[i]);
    if (i == state->action_sel)
      attroff(A_REVERSE);
    cx += strlen(fmt[i]) + 1;
  }
}

// ---- 删除确认弹窗：显示待删文件，只有 y/Y 才继续 ----
static int confirm_delete_mod(ModState *state, int idx, int col) {
  char line[512];
  snprintf(line, sizeof(line), "  %s%s", state->entries[idx].file,
           state->entries[idx].disabled ? " (disabled)" : "");
  clear();
  mvprintw(3, 4, "Delete mod:");
  mvprintw(5, 4, "%.*s", col > 8 ? col - 8 : col, line);
  mvprintw(7, 4, "Are you sure? [y/N]");
  refresh();
  int c = getch();
  return c == 'y' || c == 'Y';
}

// ---- 主页面循环 ----
void mod_page(ModState *state, VersionState *VersionState,
              ConfigState *ConfigState) {
  int row, col;
  getmaxyx(stdscr, row, col);

  while (1) {
    render_mod_list(state, row, col);
    refresh();

    int c = getch();

    // 列表导航: j/k/↓/↑
    if ((c == 'j' || c == KEY_DOWN) && state->count > 0 &&
        state->selected < state->count - 1)
      state->selected++;
    if ((c == 'k' || c == KEY_UP) && state->selected > 0)
      state->selected--;

    // 操作栏导航: h/←, l/→
    if (c == 'h' || c == KEY_LEFT)
      state->action_sel = (state->action_sel + 2) % 3;
    if (c == 'l' || c == KEY_RIGHT)
      state->action_sel = (state->action_sel + 1) % 3;

    // 直达操作键
    if (c == 'a')
      state->action_sel = 0;
    if (c == 'n')
      state->action_sel = 1;
    if (c == 'd')
      state->action_sel = 2;

    // 执行操作
    int action = -1;
    if (c == 'a')
      action = 0;
    if (c == 'n')
      action = 1;
    if (c == 'd')
      action = 2;
    if (c == '\n')
      action = state->action_sel;

    // --- Able: 切换启用/禁用 (文件重命名) ---
    if (action == 0 && state->count > 0) {
      int idx = state->selected;
      char oldpath[1300], newpath[1300];
      if (state->entries[idx].disabled) {
        // 启用: foo.jar.disabled → foo.jar
        snprintf(oldpath, sizeof(oldpath), "%s/%s.disabled", state->mods_dir,
                 state->entries[idx].file);
        snprintf(newpath, sizeof(newpath), "%s/%s", state->mods_dir,
                 state->entries[idx].file);
      } else {
        // 禁用: foo.jar → foo.jar.disabled
        snprintf(oldpath, sizeof(oldpath), "%s/%s", state->mods_dir,
                 state->entries[idx].file);
        snprintf(newpath, sizeof(newpath), "%s/%s.disabled", state->mods_dir,
                 state->entries[idx].file);
      }
      if (rename(oldpath, newpath) == 0)
        state->entries[idx].disabled = !state->entries[idx].disabled;
    }

    // --- New: 进入搜索页，返回后重扫 ---
    if (action == 1) {
      NewModState NewModState = {0};
      new_mod_init(&NewModState, state, ConfigState->items[5].value);
      new_mod_page(&NewModState, ConfigState);
      // 重扫前先释放旧 entries（mod_init 会 memset 整个 state）
      mod_cleanup(state);
      mod_init(state, VersionState);
    }

    // --- Delete: 删除文件 ---
    if (action == 2 && state->count > 0) {
      int idx = state->selected;
      if (confirm_delete_mod(state, idx, col)) {
        char filepath[1300];
        // 先试启用名，再试禁用名；只有真的删掉才压缩列表
        snprintf(filepath, sizeof(filepath), "%s/%s", state->mods_dir,
                 state->entries[idx].file);
        int removed = remove(filepath) == 0;
        if (!removed) {
          snprintf(filepath, sizeof(filepath), "%s/%s.disabled",
                   state->mods_dir, state->entries[idx].file);
          removed = remove(filepath) == 0;
        }

        if (removed) {
          if (idx < state->count - 1)
            memmove(&state->entries[idx], &state->entries[idx + 1],
                    (size_t)(state->count - idx - 1) * sizeof(ModEntry));
          state->count--;

          // 删除后夹紧选中项与滚动位置（max_display 与 render 一致）
          if (state->count == 0) {
            state->selected = 0;
            state->scroll = 0;
          } else {
            if (state->selected < 0)
              state->selected = 0;
            if (state->selected >= state->count)
              state->selected = state->count - 1;
            int max_display = (row - 4) / 2;
            if (max_display < 1)
              max_display = 1;
            int max_scroll = state->count - max_display;
            if (max_scroll < 0)
              max_scroll = 0;
            if (state->scroll > max_scroll)
              state->scroll = max_scroll;
            if (state->scroll < 0)
              state->scroll = 0;
          }
        }
      }
      clear(); // 取消也清掉弹窗，主循环会重绘列表
    }

    if (c == 'q')
      break;
  }
  clear();
}

// ---- 清理 ----
void mod_cleanup(ModState *state) {
  free(state->entries);
  state->entries = NULL;
  memset(state, 0, sizeof(*state));
}
