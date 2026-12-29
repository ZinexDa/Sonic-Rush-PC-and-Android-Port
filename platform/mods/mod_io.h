#ifndef SR_MOD_IO_H
#define SR_MOD_IO_H

#include <stddef.h>
#include <stdio.h>

/* Sizes include the final NUL. Host paths and package paths are UTF-8. */
#define SR_MOD_PATH 2048
#define SR_MOD_REL 512

int sr_mod_valid_utf8(const char *text);
int sr_mod_valid_path(const char *relative);
/* Join only, without validation. Check untrusted names with sr_mod_valid_path first. */
int sr_mod_join(char *out, size_t cap, const char *dir, const char *relative);

FILE *sr_mod_fopen(const char *path, const char *mode);
int sr_mod_mkdir(const char *path);
/* 0 missing, 1 regular file, 2 directory, -1 error, link or special file. */
int sr_mod_file_type(const char *path);
/* Same result, with optional file size on 1 (SIZE_MAX if too large). */
int sr_mod_stat(const char *path, size_t *bytes);
/* Visits direct children. A nonzero callback return stops iteration and is propagated. */
int sr_mod_list(const char *dir, int (*callback)(const char *name, void *user), void *user);
/* Same-filesystem rename. May atomically replace an existing regular file. */
int sr_mod_rename(const char *from, const char *to);
/* For a single file or tree under a trusted mods directory. Requires an explicit parent. */
int sr_mod_remove_tree(const char *path);

#endif
