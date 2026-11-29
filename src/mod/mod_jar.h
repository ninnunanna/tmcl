#ifndef MOD_JAR_H
#define MOD_JAR_H

#include <stdbool.h>
#include <stddef.h>

// jar 内元数据（fabric/quilt/forge 等候选文件解出的公共字段）
typedef struct {
  char id[128];
  char name[256];
  char version[128];
} ModMeta;

// 读取 jar 内元数据；全部候选失败返回 false，*out 保持全空。
bool mod_jar_read(const char *jar_path, ModMeta *out);

#endif
