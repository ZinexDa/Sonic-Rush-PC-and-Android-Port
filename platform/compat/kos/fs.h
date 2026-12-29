#ifndef SRPC_COMPAT_KOS_FS_H
#define SRPC_COMPAT_KOS_FS_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/types.h>

#ifdef _WIN32
#include <fcntl.h>
#endif

#ifndef O_RDONLY
#define O_RDONLY 0
#endif

typedef int file_t;
#define FILEHND_INVALID (-1)

file_t fs_open(const char *path, int mode);
ssize_t fs_read(file_t hnd, void *buffer, size_t cnt);
off_t fs_seek(file_t hnd, off_t offset, int whence);
off_t fs_tell(file_t hnd);
size_t fs_total(file_t hnd);
int fs_close(file_t hnd);

#endif /* SRPC_COMPAT_KOS_FS_H */
