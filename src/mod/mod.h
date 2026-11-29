#ifndef MOD_H
#define MOD_H

#include "../config/config.h"
#include "../version/version.h"

typedef struct {
  char file[256];  // 显示名：禁用项去掉 .disabled，仍保留 .jar
  char id[128];    // jar 内元数据 id
  char name[256];  // jar 内元数据 name，空时回退为去掉 .jar 的文件名
  char version[128];
  long long size; // stat 得到的字节数，失败为 -1
  int disabled;   // 1=disabled, 0=enabled
} ModEntry;

typedef struct {
  ModEntry *entries; // mods/ 目录下的模组项
  int count;         // 模组总数
  int selected;      // cursor position (0-based)
  int action_sel;    // action bar position (0=able, 1=new, 2=delete)
  int scroll;        // list scroll offset
  char version_name[256];
  char version[32];
  char version_dir[1024];
  char mods_dir[1024]; // actual mods path (considers isolate)
  char modloader[32];  // "forge", "fabric", "neoforge", "vanilla"
} ModState;

// 扫描 mods/ 并填充 entries；重扫前先 mod_cleanup（本函数会 memset 整个 state）
void mod_init(ModState *state, VersionState *VersionState);

void mod_page(ModState *state, VersionState *VersionState,
              ConfigState *ConfigState);

void mod_cleanup(ModState *state);

#endif
