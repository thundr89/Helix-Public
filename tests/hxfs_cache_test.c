#include "hxfs_cache.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>
#endif

static int g_failures = 0;

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); \
        g_failures++; \
    } \
} while (0)

static void make_temp_dir(char* out, size_t cap) {
#ifdef _WIN32
    char tmp[MAX_PATH];
    GetTempPathA(MAX_PATH, tmp);
    snprintf(out, cap, "%shxfs_cache_unit_%lu", tmp, (unsigned long)GetCurrentProcessId());
    _mkdir(out);
#else
    snprintf(out, cap, "/tmp/hxfs_cache_unit_%d", (int)getpid());
    mkdir(out, 0755);
#endif
}

int main(void) {
    char dir[512];
    char path[1024];
    const char* payload = "hxmap { worldspawn { brush 1 } }";
    unsigned int payload_len = (unsigned int)strlen(payload);
    unsigned char* loaded = NULL;
    unsigned int loaded_sz = 0;
    unsigned int valid = 0, purged = 0;

    make_temp_dir(dir, sizeof(dir));
    hxfs_cache_reset_session();

    /* 1. Store and load hit */
    CHECK(hxfs_cache_store(dir, "maps/test.hxmap", 0xC0D00001u, 0x12345678u, payload, payload_len) == 1,
          "store succeeds");
    CHECK(hxfs_cache_load(dir, "maps/test.hxmap", 0xC0D00001u, 0x12345678u, &loaded, &loaded_sz) == 1,
          "load hit succeeds");
    CHECK(loaded_sz == payload_len && loaded && memcmp(loaded, payload, payload_len) == 0,
          "loaded payload matches");
    free(loaded);
    loaded = NULL;

    /* 2. Tag revision mismatch rejects */
    CHECK(hxfs_cache_load(dir, "maps/test.hxmap", 0xC0D00002u, 0x12345678u, &loaded, &loaded_sz) == 0,
          "tag_rev mismatch rejects");

    /* 3. Source CRC mismatch rejects */
    CHECK(hxfs_cache_load(dir, "maps/test.hxmap", 0xC0D00001u, 0x12345679u, &loaded, &loaded_sz) == 0,
          "source_crc mismatch rejects");

    /* 4. Tampered .cache payload rejected by dual-CRC */
    hxfs_cache_reset_session();
    hxfs_cache_path(dir, "maps/test.hxmap", path, sizeof(path));
    {
        FILE* f = fopen(path, "r+b");
        CHECK(f != NULL, "open cache for tamper");
        if (f) {
            fseek(f, 0, SEEK_SET);
            fputc('X', f);
            fclose(f);
        }
    }
    CHECK(hxfs_cache_load(dir, "maps/test.hxmap", 0xC0D00001u, 0x12345678u, &loaded, &loaded_sz) == 0,
          "tampered payload rejected");

    /* 5. Startup verify purges tampered entry, keeps valid entry, and detects mid-session drift */
    CHECK(hxfs_cache_store(dir, "maps/good.hxmap", 0xC0D00001u, 0xABCDEF01u, payload, payload_len) == 1,
          "store good entry");
    hxfs_cache_reset_session();
    CHECK(hxfs_cache_verify_dir(dir, &valid, &purged) == 1, "verify_dir succeeds");
    CHECK(valid == 1 && purged == 1, "verify_dir keeps 1 valid and purges 1 tampered");
    CHECK(hxfs_cache_load(dir, "maps/good.hxmap", 0xC0D00001u, 0xABCDEF01u, &loaded, &loaded_sz) == 1,
          "session-trusted load hits");
    free(loaded);
    loaded = NULL;

    /* Mid-session drift: modify size of verified file */
    hxfs_cache_path(dir, "maps/good.hxmap", path, sizeof(path));
    {
        FILE* f = fopen(path, "ab");
        CHECK(f != NULL, "append byte to simulate mid-session tamper");
        if (f) {
            fputc('!', f);
            fclose(f);
        }
    }
    CHECK(hxfs_cache_load(dir, "maps/good.hxmap", 0xC0D00001u, 0xABCDEF01u, &loaded, &loaded_sz) == 0,
          "mid-session tampered file rejected");

    /* 6. Read-only OS lock prevents external write on Windows */
    CHECK(hxfs_cache_store(dir, "maps/lock.hxmap", 0xC0D00001u, 0x55555555u, payload, payload_len) == 1,
          "store lock test file");
    hxfs_cache_path(dir, "maps/lock.hxmap", path, sizeof(path));
    {
        void* lock = hxfs_cache_lock_readonly(path);
        CHECK(lock != NULL, "readonly lock acquired");
#ifdef _WIN32
        {
            HANDLE w = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                                   FILE_ATTRIBUTE_NORMAL, NULL);
            CHECK(w == INVALID_HANDLE_VALUE, "external write blocked while readonly lock held");
            if (w != INVALID_HANDLE_VALUE) CloseHandle(w);
        }
#endif
        hxfs_cache_unlock_readonly(lock);
    }

    if (g_failures == 0) {
        printf("hxfs_cache_test: ALL PASS\n");
        return 0;
    }
    printf("hxfs_cache_test: %d FAILED\n", g_failures);
    return 1;
}
