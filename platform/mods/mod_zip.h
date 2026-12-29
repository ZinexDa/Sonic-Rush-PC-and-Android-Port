#ifndef SR_MOD_ZIP_H
#define SR_MOD_ZIP_H

#include <stddef.h>

/* Extract one ZIP32 into a freshly created, private staging directory.
 * On failure return -1 and leave cleanup of the staging directory to the caller. */
int sr_mod_unzip(const char *archive, const char *empty_dest, char *err, size_t errcap);

#endif
