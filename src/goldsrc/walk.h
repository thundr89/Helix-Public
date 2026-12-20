#ifndef GOLDSRC_WALK_H
#define GOLDSRC_WALK_H

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Visit every file and directory under root.
 * rel uses '/' and has no leading slash. full is the path passed to fopen.
 * Return 0 to continue. Return 1 on a directory to skip its children.
 * Return a negative value to stop the walk.
 * Returns 1 when root was opened, 0 when it was not.
 */
typedef int (*GoldSrcWalkFn)(void* user, const char* rel, const char* full, int is_dir);
int goldsrc_walk(const char* root, GoldSrcWalkFn fn, void* user);

#ifdef __cplusplus
}
#endif

#endif
