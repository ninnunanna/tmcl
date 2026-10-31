#ifndef COMMON_FILE_H
#define COMMON_FILE_H

char *file_read_all(const char *path);
int ensure_parent_dir(const char *path);

#endif
