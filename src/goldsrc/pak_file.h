#ifndef GOLDSRC_PAK_FILE_H
#define GOLDSRC_PAK_FILE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct GoldSrcPak GoldSrcPak;

/* Copies the bytes. Returns NULL when the PACK header or directory is invalid. */
GoldSrcPak* goldsrc_pak_open_mem(const void* bytes, size_t length);
void goldsrc_pak_close(GoldSrcPak* pak);

/* Case-insensitive virtual path. A repeated name uses the later entry. */
int goldsrc_pak_contains(const GoldSrcPak* pak, const char* name);
int goldsrc_pak_read(const GoldSrcPak* pak, const char* name, unsigned char** out_buf, unsigned int* out_size);
void goldsrc_pak_list(const GoldSrcPak* pak, char*** names, unsigned int* count);
void goldsrc_pak_free_list(char** names, unsigned int count);

#ifdef __cplusplus
}
#endif

#endif
