#ifndef COMMON_JSON_H
#define COMMON_JSON_H

#include <cjson/cJSON.h>

cJSON *json_read_file(const char *path);
int json_write_file(const char *path, const cJSON *root);

#endif
