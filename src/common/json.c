#include "common/json.h"

#include <stdio.h>
#include <stdlib.h>

#include "common/file.h"

// 读取并解析 JSON 文件；缺失、空文件、坏 JSON 都返回 NULL。
cJSON *json_read_file(const char *path) {
  char *text = file_read_all(path);
  if (!text)
    return NULL;

  cJSON *root = cJSON_Parse(text);
  free(text);
  return root;
}

// 用 cJSON_Print 的格式化输出写盘；不创建父目录。
int json_write_file(const char *path, const cJSON *root) {
  if (!path || !root)
    return -1;

  char *text = cJSON_Print(root);
  if (!text)
    return -1;

  FILE *file = fopen(path, "w");
  if (!file) {
    free(text);
    return -1;
  }

  int rc = 0;
  if (fputs(text, file) == EOF)
    rc = -1;
  if (fclose(file) != 0)
    rc = -1;

  free(text);
  return rc;
}
