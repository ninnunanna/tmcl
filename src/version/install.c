#define _GNU_SOURCE
// install.c — 安装新游戏版本
#include "install.h"
#include "install_internal.h"
#include <cjson/cJSON.h>
#include <errno.h>
#include <ncurses.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "common/file.h"
#include "common/http.h"





// ======================== 安装页面主函数 ========================
void install_page(VersionState *vstate, ConfigState *cstate) {
  InstallState s;
  memset(&s, 0, sizeof(s));
  s.selected_row = 1; // 默认光标在 version 行
  s.type_sel = 0;     // 0=release, 1=snapshot, 2=old_beta, 3=old_alpha

  const char *types[] = {"release", "snapshot", "old_beta", "old_alpha"};
  const char *modloaders[] = {"vanilla", "fabric", "forge", "neoforge"};
  char user_name[64] = {0};
  char modloader[32] = "vanilla";
  int modloader_sel = 0;
  char selected_version[64] = {0};
  char selected_url[512] = {0};
  char *fabric_loader_ver = NULL; // 用户选择的 Fabric Loader 版本
  char *forge_ver = NULL;         // 用户选择的 Forge/NeoForge 版本
  char notice[256] = {0};         // 底部红色提示（取版本失败等）
  int fetch_mode = 0;             // 待拉取 loader 版本的 modloader 下标

  // 预拉取 manifest
  fetch_versions(&s, types[s.type_sel]);
  if (s.versions_count == 0)
    snprintf(notice, sizeof(notice),
             "Failed to fetch the version manifest; check the download source "
             "and network.");

  int row, col;
  while (1) {
    clear();
    getmaxyx(stdscr, row, col);
    // col 用于右上角提示，row 用于底部提示行

    // 顶部
    mvprintw(1, 2, "tap [q] to quit");
    mvprintw(1, col - 25, "Install a new version.");

    // 菜单项：Type, Version, Mod Loader, Name
    const char *labels[] = {"Type", "Version", "Mod Loader", "Name"};
    char display_ver[64] = "-- select --";
    if (selected_version[0])
      snprintf(display_ver, sizeof(display_ver), "%s", selected_version);
    char display_name[64] = "-- enter name --";
    if (user_name[0])
      snprintf(display_name, sizeof(display_name), "%s", user_name);
    char display_type[32];
    snprintf(display_type, sizeof(display_type), "%s", types[s.type_sel]);

    char *values[] = {display_type, display_ver, modloader, display_name};

    int start_y = 4;
    for (int i = 0; i < 4; i++) {
      if (i == s.selected_row)
        attron(A_REVERSE);
      mvprintw(start_y + i * 2, 4, "  %-12s: %s", labels[i], values[i]);
      if (i == s.selected_row)
        attroff(A_REVERSE);
    }
    mvprintw(start_y + 8, 4, "  %-12s  %s", "", "");
    if (s.selected_row == 4)
      attron(A_REVERSE);
    mvprintw(start_y + 8, 6, "[ start installation ]");
    if (s.selected_row == 4)
      attroff(A_REVERSE);

    // 底部提示行：说明为什么取不到版本
    if (notice[0]) {
      attron(COLOR_PAIR(1));
      mvprintw(row - 2, 4, "%.*s", col - 6 > 0 ? col - 6 : 0, notice);
      attroff(COLOR_PAIR(1));
    }

    // 联网取 loader 版本：停在 modloader 选择页上，只把底部提示换成进度；
    // 取完 continue 回安装页重绘（带上失败原因）
    if (fetch_mode && selected_version[0]) {
      int mode = fetch_mode;
      fetch_mode = 0;
      if (mode == 1) {
        show_modloader_page(modloader_sel,
                            "Fetching Fabric loader versions ...");
        int lcount = 0;
        char **lvers = fabric_loader_versions(selected_version, &lcount);
        int fetch_ok = (lvers != NULL && lcount > 0);
        if (fetch_ok) {
          fabric_loader_ver = pick_fabric_loader(lvers, lcount);
          for (int i = 0; i < lcount; i++)
            free(lvers[i]);
        }
        free(lvers);
        if (!fabric_loader_ver) {
          // 获取失败或用户取消 → 回退到 vanilla
          modloader_sel = 0;
          strncpy(modloader, "vanilla", sizeof(modloader) - 1);
          if (!fetch_ok)
            snprintf(notice, sizeof(notice),
                     "Failed to fetch Fabric loader versions; mod loader "
                     "reset to vanilla.");
        }
      } else if (mode >= 2) {
        const ForgeConfig *pick_fcfg =
            (mode == 2) ? &FORGE_CFG : &NEOFORGE_CFG;
        const char *flabel = (mode == 2) ? "Forge" : "NeoForge";
        // 构建 Maven URL（group_id 中 . → /）
        char gpath[256];
        snprintf(gpath, sizeof(gpath), "%s", pick_fcfg->group_id);
        for (char *pp = gpath; *pp; pp++)
          if (*pp == '.')
            *pp = '/';
        char murl[1024];
        snprintf(murl, sizeof(murl), "https://%s/%s/%s/maven-metadata.xml",
                 pick_fcfg->maven_base, gpath, pick_fcfg->artifact_id);
        // 元数据只有几十~几百 KB：给超时，主机不可达时立即失败而不是卡死
        HttpOpts opts = {0};
        opts.connect_timeout_sec = 10;
        opts.max_time_sec = 30;
        char status[256];
        snprintf(status, sizeof(status), "Fetching %s versions from %s ...",
                 flabel, pick_fcfg->maven_base);
        show_modloader_page(modloader_sel, status);
        int fetch_ok = 0;
        if (http_download_file(murl, "/tmp/tmcl_forge_meta.xml", &opts) ==
            HTTP_OK) {
          char *mdata = file_read_all("/tmp/tmcl_forge_meta.xml");
          if (mdata) {
            int fcount = 0;
            char **fvers = parse_maven_xml(
                mdata, selected_version, &fcount,
                /*neoforge_mode=*/(mode == 3), types[s.type_sel]);
            free(mdata);
            if (fvers && fcount > 0) {
              fetch_ok = 1;
              forge_ver = pick_forge_version(fvers, fcount, pick_fcfg);
              for (int i = 0; i < fcount; i++)
                free(fvers[i]);
            }
            free(fvers);
          }
        }
        remove("/tmp/tmcl_forge_meta.xml");
        if (!forge_ver) {
          // 获取失败或用户取消 → 回退到 vanilla
          modloader_sel = 0;
          strncpy(modloader, "vanilla", sizeof(modloader) - 1);
          if (!fetch_ok)
            snprintf(notice, sizeof(notice),
                     "Failed to fetch %s versions from %s; mod loader reset "
                     "to vanilla.",
                     flabel, pick_fcfg->maven_base);
        }
      }
      continue;
    }

    flushinp();
    int ch = getch();
    switch (ch) {
    case 'q':
      goto quit;
    case 'j':
    case KEY_DOWN:
      if (s.selected_row < 4)
        s.selected_row++;
      break;
    case 'k':
    case KEY_UP:
      if (s.selected_row > 0)
        s.selected_row--;
      break;
    case '\n':
      switch (s.selected_row) {
      case 0: // type
        s.type_sel = pick_type(s.type_sel);
        notice[0] = '\0';
        if (s.versions_count > 0) {
          cleanup_install(&s);
        }
        selected_version[0] = '\0';
        selected_url[0] = '\0';
        free(fabric_loader_ver);
        fabric_loader_ver = NULL;
        free(forge_ver);
        forge_ver = NULL;
        fetch_versions(&s, types[s.type_sel]);
        s.version_sel = 0;
        s.version_scroll = 0;
        break;
      case 1: // version
        notice[0] = '\0';
        if (s.versions_count == 0) {
          fetch_versions(&s, types[s.type_sel]);
        }
        if (s.versions_count > 0) {
          int picked = pick_version(&s);
          if (picked >= 0) {
            snprintf(selected_version, sizeof(selected_version), "%s",
                     s.version_list[picked]);
            snprintf(selected_url, sizeof(selected_url), "%s",
                     s.version_urls[picked]);
            // MC 版本变化 → 之前选择的 forge 版本作废
            free(forge_ver);
            forge_ver = NULL;
            // 自动生成 name（仅当用户未手动修改时）
            if (user_name[0] == '\0') {
              if (modloader_sel == 0)
                snprintf(user_name, sizeof(user_name), "tmcl_%.54s",
                         selected_version);
              else
                snprintf(user_name, sizeof(user_name), "tmcl_%s-%.48s",
                         modloaders[modloader_sel], selected_version);
            }
          }
        }
        break;
      case 2: // mod loader
        modloader_sel = pick_modloader(modloader_sel);
        strncpy(modloader, modloaders[modloader_sel], sizeof(modloader) - 1);
        notice[0] = '\0';
        free(fabric_loader_ver);
        fabric_loader_ver = NULL;
        free(forge_ver);
        forge_ver = NULL;
        // 选版本要联网：等页面重绘完再取，避免清屏把安装页内容抹掉
        fetch_mode = modloader_sel;
        break;
      case 3: // name
        input_name(user_name, sizeof(user_name));
        break;
      case 4: // start installation
        if (selected_version[0] && selected_url[0]) {
          if (modloader_sel >= 2) { // forge / neoforge
            const ForgeConfig *fcfg =
                (modloader_sel == 2) ? &FORGE_CFG : &NEOFORGE_CFG;
            if (modloader_sel == 2 && is_legacy_forge(selected_version)) {
              do_legacy_forge_install(cstate, selected_version, selected_url,
                                      user_name, modloaders[modloader_sel],
                                      types[s.type_sel], fcfg, forge_ver);
            } else {
              do_forge_install(cstate, selected_version, selected_url,
                               user_name, modloaders[modloader_sel],
                               types[s.type_sel], fcfg, forge_ver);
            }
            goto quit;
          } else {
            do_install(cstate, selected_version, selected_url, user_name,
                       modloader, types[s.type_sel], fabric_loader_ver);
            goto quit;
          }
        }
        break;
      }
      s.selected_row++;
      break;
    }
  }

quit:
  free(fabric_loader_ver);
  free(forge_ver);
  cleanup_install(&s);
  clear();
}
