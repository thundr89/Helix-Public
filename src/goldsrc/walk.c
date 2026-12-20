#include "walk.h"

#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

static int join2(char* dst, size_t cap, const char* a, const char* b) {
    int n = b[0] ? snprintf(dst, cap, "%s/%s", a, b) : snprintf(dst, cap, "%s", a);
    return n >= 0 && (size_t)n < cap;
}

#ifdef _WIN32
static int walk_dir(const char* root, const char* rel, GoldSrcWalkFn fn, void* user) {
    char parent[1024];
    char pattern[1024];
    if (rel[0]) {
        if (!join2(parent, sizeof(parent), root, rel)) return 0;
    } else if (snprintf(parent, sizeof(parent), "%s", root) >= (int)sizeof(parent)) {
        return 0;
    }
    if (!join2(pattern, sizeof(pattern), parent, "*")) return 0;
    WIN32_FIND_DATAA fd;
    HANDLE handle = FindFirstFileA(pattern, &fd);
    if (handle == INVALID_HANDLE_VALUE) return 0;
    do {
        if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
        char next_rel[512];
        char full[1024];
        if (rel[0]) {
            if (!join2(next_rel, sizeof(next_rel), rel, fd.cFileName)) continue;
        } else if (snprintf(next_rel, sizeof(next_rel), "%s", fd.cFileName) >= (int)sizeof(next_rel)) {
            continue;
        }
        if (!join2(full, sizeof(full), root, next_rel)) continue;
        int is_dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        int rc = fn(user, next_rel, full, is_dir);
        if (rc < 0 || (is_dir && rc == 0 && walk_dir(root, next_rel, fn, user) < 0)) {
            FindClose(handle);
            return -1;
        }
    } while (FindNextFileA(handle, &fd));
    FindClose(handle);
    return 1;
}
#else
static int walk_dir(const char* root, const char* rel, GoldSrcWalkFn fn, void* user) {
    char dir_path[1024];
    if (!join2(dir_path, sizeof(dir_path), root, rel)) return 0;
    DIR* dir = opendir(dir_path);
    if (!dir) return 0;
    struct dirent* ent;
    while ((ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        char next_rel[512];
        char full[1024];
        if (rel[0]) {
            if (!join2(next_rel, sizeof(next_rel), rel, ent->d_name)) continue;
        } else if (snprintf(next_rel, sizeof(next_rel), "%s", ent->d_name) >= (int)sizeof(next_rel)) {
            continue;
        }
        if (!join2(full, sizeof(full), root, next_rel)) continue;
        struct stat st;
        if (stat(full, &st) != 0) continue;
        int is_dir = S_ISDIR(st.st_mode);
        int rc = fn(user, next_rel, full, is_dir);
        if (rc < 0 || (is_dir && rc == 0 && walk_dir(root, next_rel, fn, user) < 0)) {
            closedir(dir);
            return -1;
        }
    }
    closedir(dir);
    return 1;
}
#endif

int goldsrc_walk(const char* root, GoldSrcWalkFn fn, void* user) {
    if (!root || !root[0] || !fn) return 0;
    int rc = walk_dir(root, "", fn, user);
    return rc == 0 ? 0 : 1;
}
