#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "src/goldsrc/mdl.c"

void check_model(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char* buf = (unsigned char*)malloc(sz);
    fread(buf, 1, sz, f);
    fclose(f);

    unsigned char* obj = NULL;
    unsigned int obj_sz = 0;
    goldsrc_mdl_to_obj(buf, sz, &obj, &obj_sz);

    float min_x = 1e9, max_x = -1e9, min_y = 1e9, max_y = -1e9, min_z = 1e9, max_z = -1e9;
    char* line = (char*)obj;
    while (line && *line) {
        char* next = strchr(line, '\n');
        if (next) *next = '\0';
        if (line[0] == 'v' && line[1] == ' ') {
            float x, y, z;
            if (sscanf(line + 2, "%f %f %f", &x, &y, &z) == 3) {
                if (x < min_x) min_x = x; if (x > max_x) max_x = x;
                if (y < min_y) min_y = y; if (y > max_y) max_y = y;
                if (z < min_z) min_z = z; if (z > max_z) max_z = z;
            }
        }
        line = next ? next + 1 : NULL;
    }
    printf("%-20s -> X(R)=%5.1f..%5.1f, Y(U)=%5.1f..%5.1f, Z(F)=%5.1f..%5.1f\n",
           path + strlen(path) - 10, min_x, max_x, min_y, max_y, min_z, max_z);
    free(obj);
    free(buf);
}

void check_knife_parts(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char* buf = (unsigned char*)malloc(sz);
    fread(buf, 1, sz, f);
    fclose(f);

    unsigned char* obj = NULL;
    unsigned int obj_sz = 0;
    goldsrc_mdl_to_obj(buf, sz, &obj, &obj_sz);

    char bone_names[64][64];
    memset(bone_names, 0, sizeof(bone_names));
    float bone_min_x[64], bone_max_x[64];
    int bone_vert_count[64];
    for (int i = 0; i < 64; ++i) {
        bone_min_x[i] = 1e9;
        bone_max_x[i] = -1e9;
        bone_vert_count[i] = 0;
    }

    float* vx = (float*)malloc(100000 * sizeof(float));
    int vert_count = 0;

    char* line = (char*)obj;
    while (line && *line) {
        char* next = strchr(line, '\n');
        if (next) *next = '\0';
        if (strncmp(line, "bone \"", 6) == 0) {
            int bidx = 0;
            char bname[64];
            if (sscanf(line, "bone \"%[^\"]\" %d", bname, &bidx) == 2) {
                if (bidx >= 0 && bidx < 64) snprintf(bone_names[bidx], 64, "%s", bname);
            }
        }
        if (line[0] == 'v' && line[1] == ' ') {
            float x, y, z;
            if (sscanf(line + 2, "%f %f %f", &x, &y, &z) == 3) {
                vx[vert_count++] = x;
            }
        }
        if (strncmp(line, "skin ", 5) == 0) {
            int vidx, bidx;
            if (sscanf(line + 5, "%d %d", &vidx, &bidx) == 2) {
                if (vidx - 1 < vert_count && bidx >= 0 && bidx < 64) {
                    float x = vx[vidx - 1];
                    if (x < bone_min_x[bidx]) bone_min_x[bidx] = x;
                    if (x > bone_max_x[bidx]) bone_max_x[bidx] = x;
                    bone_vert_count[bidx]++;
                }
            }
        }
        line = next ? next + 1 : NULL;
    }

    for (int i = 0; i < 64; ++i) {
        if (bone_vert_count[i] > 0) {
            printf("  Bone %2d (%-20s, %3d verts) -> X: [%.2f, %.2f]\n",
                   i, bone_names[i], bone_vert_count[i], bone_min_x[i], bone_max_x[i]);
        }
    }

    free(vx);
    free(obj);
    free(buf);
}

int main() {
    printf("HEGrenade breakdown:\n");
    check_knife_parts("E:/SteamLibrary/steamapps/common/Half-Life/cstrike/models/v_hegrenade.mdl");
    printf("\nC4 breakdown:\n");
    check_knife_parts("E:/SteamLibrary/steamapps/common/Half-Life/cstrike/models/v_c4.mdl");
    return 0;
}
