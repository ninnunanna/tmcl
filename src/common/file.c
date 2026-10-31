#include "common/file.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#define COMMON_PATH_MAX 4096

// 一次性读完整个文件，返回 malloc 的 NUL 结尾文本；失败返回 NULL。
char *file_read_all(const char *path) {
  if (!path)
    return NULL;

  FILE *file = fopen(path, "rb");
  if (!file)
    return NULL;

  if (fseek(file, 0, SEEK_END) != 0) {
    fclose(file);
    return NULL;
  }

  long size = ftell(file);
  if (size < 0) {
    fclose(file);
    return NULL;
  }
  rewind(file);

  char *data = malloc((size_t)size + 1);
  if (!data) {
    fclose(file);
    return NULL;
  }

  size_t nread = fread(data, 1, (size_t)size, file);
  if (nread < (size_t)size && ferror(file)) {
    free(data);
    fclose(file);
    return NULL;
  }
  data[nread] = '\0';

  if (fclose(file) != 0) {
    free(data);
    return NULL;
  }
  return data;
}

// 为文件路径创建父目录（mkdir -p 的 C 版本）；EEXIST 视为成功。
int ensure_parent_dir(const char *path) {
  if (!path)
    return -1;

  const char *slash = strrchr(path, '/');
  if (!slash || slash == path)
    return 0;

  size_t len = (size_t)(slash - path);
  if (len >= COMMON_PATH_MAX)
    return -1;

  char dir[COMMON_PATH_MAX];
  memcpy(dir, path, len);
  dir[len] = '\0';

  for (char *p = dir + 1; *p; p++) {
    if (*p != '/')
      continue;
    *p = '\0';
    if (mkdir(dir, 0755) != 0 && errno != EEXIST)
      return -1;
    *p = '/';
  }

  if (mkdir(dir, 0755) != 0 && errno != EEXIST)
    return -1;
  return 0;
}
