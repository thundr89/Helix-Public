/* Standalone converter tests do not load a Helix host. */
#include "helix/game/ihost_facade.h"
#include "zip_file.h"

#include <stdlib.h>

static void* HELIX_HOST_CALL open_zip(const char* path) {
    return zip_open_file(path);
}

static void HELIX_HOST_CALL close_zip(void* archive) {
    zip_close(archive);
}

static int HELIX_HOST_CALL read_zip(void* archive, const char* path, unsigned char** data, uint32_t* size) {
    unsigned int length = 0;
    if (!zip_contains(archive, path)) return 0;
    if (!zip_read(archive, path, data, &length)) return -1;
    *size = length;
    return 1;
}

static void HELIX_HOST_CALL free_zip_buffer(void* archive, unsigned char* data) {
    (void)archive;
    free(data);
}

static int HELIX_HOST_CALL enumerate_zip(void* archive, hxVfsEmitFn emit, void* context) {
    char** names = NULL;
    unsigned int count = 0, i;
    zip_list(archive, &names, &count);
    for (i = 0; i < count; ++i)
        if (!emit(context, names[i])) break;
    zip_free_list(names, count);
    return i == count;
}

static int HELIX_HOST_CALL checksum_zip(void* archive, const char* path, uint32_t* crc) {
    unsigned int value;
    if (!zip_checksum(archive, path, &value)) return 0;
    *crc = value;
    return 1;
}

const hxVfsArchiveService cod_test_archives = {
    HELIX_VFS_ARCHIVE_VERSION, sizeof(hxVfsArchiveService), open_zip, close_zip,
    read_zip, free_zip_buffer, enumerate_zip, checksum_zip, NULL
};
