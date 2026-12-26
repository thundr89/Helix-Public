#include "mdl.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <math.h>

#define GOLDSRC_MDL_ID 0x54534449 /* "IDST" */
#define GOLDSRC_MDL_VERSION 10
#define GOLDSRC_MAX_BONES 512

/* --- GoldSrc StudioModel Binary Layout Structures --- */

#pragma pack(push, 1)

typedef struct {
    int id;                     /* 0x54534449 ("IDST") */
    int version;                /* 10 */
    char name[64];
    int length;

    float eyeposition[3];
    float min[3];
    float max[3];
    float bbmin[3];
    float bbmax[3];

    int flags;

    int numbones;
    int boneindex;

    int numbonecontrollers;
    int bonecontrollerindex;

    int numhitboxes;
    int hitboxindex;

    int numseq;
    int seqindex;

    int numseqgroups;
    int seqgroupindex;

    int numtextures;
    int textureindex;
    int texturedataindex;

    int numskinref;
    int numskinfamilies;
    int skinindex;

    int numbodyparts;
    int bodypartindex;

    int numattachments;
    int attachmentindex;

    int soundtable;
    int soundindex;
    int soundgroups;
    int soundgroupindex;

    int numtransitions;
    int transitionindex;
} gs_studiohdr_t;

typedef struct {
    char name[32];
    int parent;
    int flags;
    int bonecontroller[6];
    float value[6];
    float scale[6];
} gs_studiobone_t;

typedef struct {
    char name[64];
    int nummodels;
    int base;
    int modelindex;
} gs_studiobodypart_t;

typedef struct {
    char name[64];
    int type;
    float boundingradius;
    int nummesh;
    int meshindex;
    int numverts;
    int vertinfoindex;
    int vertindex;
    int numnorms;
    int norminfoindex;
    int normindex;
    int numgroups;
    int groupindex;
} gs_studiomodel_t;

typedef struct {
    int numtriangles;
    int triangleindex;
    int skinref;
    int numnorms;
    int normindex;
} gs_studiomesh_t;

typedef struct {
    char name[64];
    int flags;
    int width;
    int height;
    int index;
} gs_studiotexture_t;

typedef struct {
    char label[32];
    float fps;
    int flags, activity, actweight, numevents, eventindex, numframes;
    int numpivots, pivotindex, motiontype, motionbone;
    float linearmovement[3];
    int automoveposindex, automoveangleindex;
    float bbmin[3], bbmax[3];
    int numblends, animindex;
    int blendtype[2];
    float blendstart[2], blendend[2];
    int blendparent, seqgroup, entrynode, exitnode, nodeflags, nextseq;
} gs_mstudioseqdesc_t;

typedef struct {
    unsigned short offset[6];
} gs_mstudioanim_t;

typedef union {
    struct {
        unsigned char valid;
        unsigned char total;
    } num;
    short value;
} gs_mstudioanimvalue_t;

#pragma pack(pop)

/* --- Studio Animation RLE Decoder --- */

static void gs_extract_anim_value(int frame, const gs_mstudioanimvalue_t* panimvalue, float scale, float* v) {
    if (!panimvalue || !v) return;
    if (panimvalue->num.total == 0) {
        *v = 0.f;
        return;
    }
    int k = frame;
    while (panimvalue->num.total <= k) {
        k -= panimvalue->num.total;
        panimvalue += panimvalue->num.valid + 1;
        if (panimvalue->num.total == 0) {
            *v = 0.f;
            return;
        }
    }
    if (panimvalue->num.valid > k) {
        *v = panimvalue[k + 1].value * scale;
    } else {
        *v = panimvalue[panimvalue->num.valid].value * scale;
    }
}

/* --- Math Helper Functions --- */

static void gs_angle_quaternion(const float angles[3], float q[4]) {
    float angle = angles[2] * 0.5f;
    float sy = sinf(angle);
    float cy = cosf(angle);
    angle = angles[1] * 0.5f;
    float sp = sinf(angle);
    float cp = cosf(angle);
    angle = angles[0] * 0.5f;
    float sr = sinf(angle);
    float cr = cosf(angle);

    q[0] = sr * cp * cy - cr * sp * sy; /* x */
    q[1] = cr * sp * cy + sr * cp * sy; /* y */
    q[2] = cr * cp * sy - sr * sp * cy; /* z */
    q[3] = cr * cp * cy + sr * sp * sy; /* w */
}

static void gs_quat_matrix(const float q[4], const float pos[3], float m[3][4]) {
    float x = q[0], y = q[1], z = q[2], w = q[3];

    m[0][0] = 1.0f - 2.0f * (y * y + z * z);
    m[0][1] = 2.0f * (x * y - w * z);
    m[0][2] = 2.0f * (x * z + w * y);
    m[0][3] = pos[0];

    m[1][0] = 2.0f * (x * y + w * z);
    m[1][1] = 1.0f - 2.0f * (x * x + z * z);
    m[1][2] = 2.0f * (y * z - w * x);
    m[1][3] = pos[1];

    m[2][0] = 2.0f * (x * z - w * y);
    m[2][1] = 2.0f * (y * z + w * x);
    m[2][2] = 1.0f - 2.0f * (x * x + y * y);
    m[2][3] = pos[2];
}

static void gs_concat_transforms(const float in1[3][4], const float in2[3][4], float out[3][4]) {
    out[0][0] = in1[0][0] * in2[0][0] + in1[0][1] * in2[1][0] + in1[0][2] * in2[2][0];
    out[0][1] = in1[0][0] * in2[0][1] + in1[0][1] * in2[1][1] + in1[0][2] * in2[2][1];
    out[0][2] = in1[0][0] * in2[0][2] + in1[0][1] * in2[1][2] + in1[0][2] * in2[2][2];
    out[0][3] = in1[0][0] * in2[0][3] + in1[0][1] * in2[1][3] + in1[0][2] * in2[2][3] + in1[0][3];

    out[1][0] = in1[1][0] * in2[0][0] + in1[1][1] * in2[1][0] + in1[1][2] * in2[2][0];
    out[1][1] = in1[1][0] * in2[0][1] + in1[1][1] * in2[1][1] + in1[1][2] * in2[2][1];
    out[1][2] = in1[1][0] * in2[0][2] + in1[1][1] * in2[1][2] + in1[1][2] * in2[2][2];
    out[1][3] = in1[1][0] * in2[0][3] + in1[1][1] * in2[1][3] + in1[1][2] * in2[2][3] + in1[1][3];

    out[2][0] = in1[2][0] * in2[0][0] + in1[2][1] * in2[1][0] + in1[2][2] * in2[2][0];
    out[2][1] = in1[2][0] * in2[0][1] + in1[2][1] * in2[1][1] + in1[2][2] * in2[2][1];
    out[2][2] = in1[2][0] * in2[0][2] + in1[2][1] * in2[1][2] + in1[2][2] * in2[2][2];
    out[2][3] = in1[2][0] * in2[0][3] + in1[2][1] * in2[1][3] + in1[2][2] * in2[2][3] + in1[2][3];
}

static void gs_vector_transform(const float in[3], const float m[3][4], float out[3]) {
    out[0] = in[0] * m[0][0] + in[1] * m[0][1] + in[2] * m[0][2] + m[0][3];
    out[1] = in[0] * m[1][0] + in[1] * m[1][1] + in[2] * m[1][2] + m[1][3];
    out[2] = in[0] * m[2][0] + in[1] * m[2][1] + in[2] * m[2][2] + m[2][3];
}

static void gs_vector_rotate(const float in[3], const float m[3][4], float out[3]) {
    out[0] = in[0] * m[0][0] + in[1] * m[0][1] + in[2] * m[0][2];
    out[1] = in[0] * m[1][0] + in[1] * m[1][1] + in[2] * m[1][2];
    out[2] = in[0] * m[2][0] + in[1] * m[2][1] + in[2] * m[2][2];
}

/* --- Dynamic String Buffer for Wavefront OBJ text --- */

typedef struct {
    char* buf;
    size_t len;
    size_t cap;
} gs_strbuf_t;

static int gs_strbuf_init(gs_strbuf_t* sb, size_t initial_cap) {
    if (initial_cap < 4096) initial_cap = 4096;
    sb->buf = (char*)malloc(initial_cap);
    if (!sb->buf) return 0;
    sb->buf[0] = '\0';
    sb->len = 0;
    sb->cap = initial_cap;
    return 1;
}

static int gs_strbuf_append(gs_strbuf_t* sb, const char* str) {
    size_t slen = strlen(str);
    if (sb->len + slen + 1 > sb->cap) {
        size_t new_cap = sb->cap * 2;
        if (new_cap < sb->len + slen + 1) new_cap = sb->len + slen + 1 + 8192;
        char* new_buf = (char*)realloc(sb->buf, new_cap);
        if (!new_buf) return 0;
        sb->buf = new_buf;
        sb->cap = new_cap;
    }
    memcpy(sb->buf + sb->len, str, slen);
    sb->len += slen;
    sb->buf[sb->len] = '\0';
    return 1;
}

static int gs_strbuf_printf(gs_strbuf_t* sb, const char* fmt, ...) {
    char tmp[512];
    va_list args;
    va_start(args, fmt);
    int written = vsnprintf(tmp, sizeof(tmp), fmt, args);
    va_end(args);
    if (written < 0) return 0;
    if ((size_t)written < sizeof(tmp)) {
        return gs_strbuf_append(sb, tmp);
    }
    char* big = (char*)malloc(written + 1);
    if (!big) return 0;
    va_start(args, fmt);
    vsnprintf(big, written + 1, fmt, args);
    va_end(args);
    int ok = gs_strbuf_append(sb, big);
    free(big);
    return ok;
}

static void gs_strbuf_free(gs_strbuf_t* sb) {
    if (sb->buf) {
        free(sb->buf);
        sb->buf = NULL;
    }
    sb->len = 0;
    sb->cap = 0;
}

/* --- Public API: goldsrc_mdl_to_obj --- */

static const float GOLDSRC_PLAYER_SCALE = 0.875f; /* 56 / 64: aligns GoldSrc 64u stand / 47u crouch to Helix 56u / 40u hulls */
static const float GOLDSRC_VM_SCALE = 0.38f;
static const float GOLDSRC_VM_OFF_X = 1.85f - 6.85f * 0.38f;
static const float GOLDSRC_VM_OFF_Y = -2.20f + 3.50f * 0.38f;
static const float GOLDSRC_VM_OFF_Z = -0.20f;

static float gs_seq_ground_shift(const gs_mstudioseqdesc_t* seq) {
    if (seq && seq->bbmin[2] < -1.0f) {
        float s = -seq->bbmin[2];
        if (s < 37.0f) return s;
    }
    return 37.0f;
}

typedef struct {
    int v_idx;
    int vt_idx;
    int vn_idx;
} gs_tri_point_t;

int goldsrc_mdl_to_obj_ex(const unsigned char* mdl_data, size_t mdl_size, unsigned char** out_obj, unsigned int* out_obj_size, int include_backpack) {
    if (!mdl_data || mdl_size < sizeof(gs_studiohdr_t) || !out_obj || !out_obj_size) {
        return 0;
    }

    const gs_studiohdr_t* hdr = (const gs_studiohdr_t*)mdl_data;
    if (hdr->id != GOLDSRC_MDL_ID || hdr->version != GOLDSRC_MDL_VERSION) {
        return 0;
    }

    const int is_viewmodel = (hdr->name[0] == 'v' && hdr->name[1] == '_') || (strstr(hdr->name, "/v_") != NULL) || (strstr(hdr->name, "\\v_") != NULL);
    const int is_p_model = (hdr->name[0] == 'p' && hdr->name[1] == '_') || (strstr(hdr->name, "/p_") != NULL) || (strstr(hdr->name, "\\p_") != NULL);
    const int is_player = !is_viewmodel && !is_p_model && (hdr->numseq > 10);
    const float player_scale = is_player ? GOLDSRC_PLAYER_SCALE : 1.0f;

    /* Compute bone transformation matrices:
       - Viewmodels: Seq 0 Frame 0 (idle pose)
       - p_ models: Seq 0 Frame 0 relative to "Bip01 R Hand" (so attachment to player's "Bip01 R Hand" aligns in the hand)
       - Player models: Seq 13 Frame 0 (ref_aim_carbine, authentic weapon-holding combat stance) or Seq 1 (idle1)
         so player bots do not stand in a frozen T-pose! */
    float bonetransforms[GOLDSRC_MAX_BONES][3][4];
    int numbones = hdr->numbones;
    if (numbones > GOLDSRC_MAX_BONES) numbones = GOLDSRC_MAX_BONES;

    int target_seq = -1;
    if ((is_viewmodel || is_p_model) && hdr->numseq > 0) {
        target_seq = 0;
    } else if (hdr->numseq > 1) {
        target_seq = 1;  /* CS 1.6: idle1 - clean horizontal stance */
    } else if (hdr->numseq > 0) {
        target_seq = 0;
    }

    const gs_mstudioseqdesc_t* seq = NULL;
    const gs_mstudioanim_t* anims = NULL;
    if (target_seq >= 0 && (size_t)hdr->seqindex + (size_t)(target_seq + 1) * sizeof(gs_mstudioseqdesc_t) <= mdl_size) {
        const gs_mstudioseqdesc_t* all_seqs = (const gs_mstudioseqdesc_t*)(mdl_data + hdr->seqindex);
        seq = &all_seqs[target_seq];
        if ((size_t)seq->animindex + (size_t)numbones * sizeof(gs_mstudioanim_t) <= mdl_size) {
            anims = (const gs_mstudioanim_t*)(mdl_data + seq->animindex);
        }
    }

    const float ground_shift = is_player ? gs_seq_ground_shift(seq) : 0.0f;

    float bone_local_q[GOLDSRC_MAX_BONES][4];
    float bone_local_pos[GOLDSRC_MAX_BONES][3];
    int bone_parent[GOLDSRC_MAX_BONES];
    char bone_clean_names[GOLDSRC_MAX_BONES][64];

    if (numbones > 0 && (size_t)hdr->boneindex + (size_t)numbones * sizeof(gs_studiobone_t) <= mdl_size) {
        const gs_studiobone_t* bones = (const gs_studiobone_t*)(mdl_data + hdr->boneindex);
        for (int i = 0; i < numbones; ++i) {
            float pos[3], rot[3];
            const gs_mstudioanim_t* panim = anims ? &anims[i] : NULL;
            const unsigned char* panim_bytes = (const unsigned char*)panim;

            for (int j = 0; j < 3; ++j) {
                pos[j] = bones[i].value[j];
                if (panim && panim->offset[j] != 0 &&
                    (size_t)(panim_bytes - mdl_data) + panim->offset[j] + sizeof(gs_mstudioanimvalue_t) <= mdl_size) {
                    const gs_mstudioanimvalue_t* av = (const gs_mstudioanimvalue_t*)(panim_bytes + panim->offset[j]);
                    float val = 0.f;
                    if (seq && seq->numframes == 2) {
                        float v0 = 0.f, v1 = 0.f;
                        gs_extract_anim_value(0, av, bones[i].scale[j], &v0);
                        gs_extract_anim_value(1, av, bones[i].scale[j], &v1);
                        val = 0.5f * (v0 + v1);
                    } else {
                        gs_extract_anim_value(0, av, bones[i].scale[j], &val);
                    }
                    pos[j] += val;
                }
            }
            for (int j = 0; j < 3; ++j) {
                rot[j] = bones[i].value[j + 3];
                if (panim && panim->offset[j + 3] != 0 &&
                    (size_t)(panim_bytes - mdl_data) + panim->offset[j + 3] + sizeof(gs_mstudioanimvalue_t) <= mdl_size) {
                    const gs_mstudioanimvalue_t* av = (const gs_mstudioanimvalue_t*)(panim_bytes + panim->offset[j + 3]);
                    float val = 0.f;
                    if (seq && seq->numframes == 2) {
                        float v0 = 0.f, v1 = 0.f;
                        gs_extract_anim_value(0, av, bones[i].scale[j + 3], &v0);
                        gs_extract_anim_value(1, av, bones[i].scale[j + 3], &v1);
                        val = 0.5f * (v0 + v1);
                    } else {
                        gs_extract_anim_value(0, av, bones[i].scale[j + 3], &val);
                    }
                    rot[j] += val;
                }
            }
            float q[4];
            float bonematrix[3][4];
            gs_angle_quaternion(rot, q);
            gs_quat_matrix(q, pos, bonematrix);

            int par = (bones[i].parent < 0 || bones[i].parent >= i) ? -1 : bones[i].parent;
            bone_parent[i] = par;
            if (is_viewmodel) {
                bone_local_q[i][0] = q[1];
                bone_local_q[i][1] = q[2];
                bone_local_q[i][2] = q[0];
                bone_local_q[i][3] = q[3];
                float bpos_x = pos[1] * GOLDSRC_VM_SCALE + (par == -1 ? GOLDSRC_VM_OFF_X : 0.0f);
                bone_local_pos[i][0] = bpos_x;
                bone_local_pos[i][1] = pos[2] * GOLDSRC_VM_SCALE + (par == -1 ? GOLDSRC_VM_OFF_Y : 0.0f);
                bone_local_pos[i][2] = pos[0] * GOLDSRC_VM_SCALE + (par == -1 ? GOLDSRC_VM_OFF_Z : 0.0f);
            } else {
                memcpy(bone_local_q[i], q, sizeof(q));
                bone_local_pos[i][0] = pos[0] * player_scale;
                bone_local_pos[i][1] = pos[1] * player_scale;
                bone_local_pos[i][2] = ((par == -1) ? (pos[2] + ground_shift) : pos[2]) * player_scale;
            }

            strncpy(bone_clean_names[i], bones[i].name, 63);
            bone_clean_names[i][63] = '\0';
            for (int k = (int)strlen(bone_clean_names[i]) - 1; k >= 0 && bone_clean_names[i][k] == ' '; --k) {
                bone_clean_names[i][k] = '\0';
            }
            for (int k = 0; bone_clean_names[i][k]; ++k) {
                if (bone_clean_names[i][k] == '"') bone_clean_names[i][k] = '_';
            }
            if (!bone_clean_names[i][0]) snprintf(bone_clean_names[i], 64, "bone_%d", i);
            for (int prev = 0; prev < i; ++prev) {
                if (strcmp(bone_clean_names[prev], bone_clean_names[i]) == 0) {
                    snprintf(bone_clean_names[i], 64, "bone_%d", i);
                    break;
                }
            }

            if (is_p_model && strcmp(bone_clean_names[i], "Bip01 R Hand") == 0) {
                memset(bonetransforms[i], 0, sizeof(bonetransforms[i]));
                bonetransforms[i][0][0] = 1.0f;
                bonetransforms[i][1][1] = 1.0f;
                bonetransforms[i][2][2] = 1.0f;
            } else if (par == -1) {
                memcpy(bonetransforms[i], bonematrix, sizeof(bonematrix));
            } else {
                gs_concat_transforms(bonetransforms[par], bonematrix, bonetransforms[i]);
            }
        }
    }

    /* Texture references */
    const gs_studiotexture_t* textures = NULL;
    if (hdr->numtextures > 0 && (size_t)hdr->textureindex + (size_t)hdr->numtextures * sizeof(gs_studiotexture_t) <= mdl_size) {
        textures = (const gs_studiotexture_t*)(mdl_data + hdr->textureindex);
    }

    /* Skin reference remap table */
    const short* pskinref = NULL;
    if (hdr->numskinref > 0 && (size_t)hdr->skinindex + (size_t)hdr->numskinref * sizeof(short) <= mdl_size) {
        pskinref = (const short*)(mdl_data + hdr->skinindex);
    }

    gs_strbuf_t sb;
    if (!gs_strbuf_init(&sb, 65536)) {
        return 0;
    }

    gs_strbuf_printf(&sb, "# Wavefront OBJ converted from StudioMDL v10\n");

    if (!is_p_model && numbones > 0) {
        for (int i = 0; i < numbones; ++i) {
            gs_strbuf_printf(&sb, "bone \"%s\" %d %.6f %.6f %.6f %.6f %.4f %.4f %.4f\n",
                bone_clean_names[i], bone_parent[i],
                bone_local_q[i][0], bone_local_q[i][1], bone_local_q[i][2], bone_local_q[i][3],
                bone_local_pos[i][0], bone_local_pos[i][1], bone_local_pos[i][2]);
        }
    }

    int global_v_offset = 0;
    int global_vn_offset = 0;
    int global_vt_offset = 0;
    int total_faces = 0;

    if (hdr->numbodyparts <= 0 || (size_t)hdr->bodypartindex >= mdl_size) {
        gs_strbuf_free(&sb);
        return 0;
    }

    for (int bp_idx = 0; bp_idx < hdr->numbodyparts; ++bp_idx) {
        size_t bp_offset = (size_t)hdr->bodypartindex + (size_t)bp_idx * sizeof(gs_studiobodypart_t);
        if (bp_offset + sizeof(gs_studiobodypart_t) > mdl_size) break;
        const gs_studiobodypart_t* bp = (const gs_studiobodypart_t*)(mdl_data + bp_offset);

        if (is_player && bp_idx > 0 && !include_backpack) {
            /* Skip backpack bodypart so standard players don't wear a backpack */
            continue;
        }

        for (int m_idx = 0; m_idx < bp->nummodels; ++m_idx) {
            if (is_player && bp_idx > 0 && include_backpack) {
                /* When backpack is requested, only export the actual backpack model (m_idx == 1), not blank */
                if (m_idx != 1) continue;
            }
            size_t model_offset = (size_t)bp->modelindex + (size_t)m_idx * sizeof(gs_studiomodel_t);
            if (model_offset + sizeof(gs_studiomodel_t) > mdl_size) break;
            const gs_studiomodel_t* model = (const gs_studiomodel_t*)(mdl_data + model_offset);

            if (model->numverts <= 0 || model->nummesh <= 0) {
                continue;
            }

            /* Validate vertex and normal offsets */
            if ((size_t)model->vertindex + (size_t)model->numverts * 12 > mdl_size) continue;
            const float* raw_verts = (const float*)(mdl_data + model->vertindex);
            const unsigned char* vert_bones = NULL;
            if (model->vertinfoindex > 0 && (size_t)model->vertinfoindex + (size_t)model->numverts <= mdl_size) {
                vert_bones = mdl_data + model->vertinfoindex;
            }

            const float* raw_norms = NULL;
            const unsigned char* norm_bones = NULL;
            if (model->numnorms > 0 && (size_t)model->normindex + (size_t)model->numnorms * 12 <= mdl_size) {
                raw_norms = (const float*)(mdl_data + model->normindex);
                if (model->norminfoindex > 0 && (size_t)model->norminfoindex + (size_t)model->numnorms <= mdl_size) {
                    norm_bones = mdl_data + model->norminfoindex;
                }
            }

            /* Map each vertex to a representative normal index for viewmodel skin normals */
            int* vert_norm_map = NULL;
            if (is_viewmodel && raw_norms && model->numverts > 0 && model->nummesh > 0 &&
                (size_t)model->meshindex + (size_t)model->nummesh * sizeof(gs_studiomesh_t) <= mdl_size) {
                vert_norm_map = (int*)malloc((size_t)model->numverts * sizeof(int));
                if (vert_norm_map) {
                    for (int vi = 0; vi < model->numverts; ++vi) vert_norm_map[vi] = -1;
                    const gs_studiomesh_t* meshes = (const gs_studiomesh_t*)(mdl_data + model->meshindex);
                    for (int mi = 0; mi < model->nummesh; ++mi) {
                        if (meshes[mi].triangleindex <= 0 || (size_t)meshes[mi].triangleindex >= mdl_size) continue;
                        const short* ptr = (const short*)(mdl_data + meshes[mi].triangleindex);
                        const short* end = (const short*)(mdl_data + (mdl_size & ~(size_t)1));
                        while (ptr < end) {
                            short cnt = *ptr++;
                            if (cnt == 0) break;
                            int npts = cnt < 0 ? -cnt : cnt;
                            if (ptr + npts * 4 > end) break;
                            for (int pi = 0; pi < npts; ++pi) {
                                short vidx = ptr[pi * 4 + 0];
                                short nidx = ptr[pi * 4 + 1];
                                if (vidx >= 0 && vidx < model->numverts && nidx >= 0 && nidx < model->numnorms && vert_norm_map[vidx] < 0) {
                                    vert_norm_map[vidx] = nidx;
                                }
                            }
                            ptr += npts * 4;
                        }
                    }
                }
            }

            /* 1. Emit vertices for this submodel */
            for (int v = 0; v < model->numverts; ++v) {
                float in_v[3] = { raw_verts[v * 3 + 0], raw_verts[v * 3 + 1], raw_verts[v * 3 + 2] };
                float out_v[3];
                int b = (vert_bones && numbones > 0) ? vert_bones[v] : -1;
                if (b >= 0 && b < numbones) {
                    gs_vector_transform(in_v, bonetransforms[b], out_v);
                } else {
                    out_v[0] = in_v[0]; out_v[1] = in_v[1]; out_v[2] = in_v[2];
                }
                if (is_viewmodel) {
                    float vx = (out_v[1] - 6.85f) * GOLDSRC_VM_SCALE + 1.85f;
                    float vy = (out_v[2] + 3.50f) * GOLDSRC_VM_SCALE - 2.20f;
                    float vz = out_v[0] * GOLDSRC_VM_SCALE - 0.20f;
                    gs_strbuf_printf(&sb, "v %.4f %.4f %.4f\n", vx, vy, vz);
                    if (numbones > 0) {
                        int sb_idx = (b >= 0 && b < numbones) ? b : 0;
                        float nx = 0.0f, ny = 1.0f, nz = 0.0f;
                        if (vert_norm_map && vert_norm_map[v] >= 0) {
                            int ni = vert_norm_map[v];
                            nx = raw_norms[ni * 3 + 1];
                            ny = raw_norms[ni * 3 + 2];
                            nz = raw_norms[ni * 3 + 0];
                        }
                        float sx = in_v[1] * GOLDSRC_VM_SCALE;
                        gs_strbuf_printf(&sb, "skin %d %d 1.0 %.4f %.4f %.4f %.4f %.4f %.4f\n",
                            global_v_offset + v + 1, sb_idx,
                            sx, in_v[2] * GOLDSRC_VM_SCALE, in_v[0] * GOLDSRC_VM_SCALE,
                            nx, ny, nz);
                    }
                } else if (is_p_model) {
                    /* World weapon attachment (p_*.mdl): already in "Bip01 R Hand" local space, no Z offset and no skinning */
                    gs_strbuf_printf(&sb, "v %.4f %.4f %.4f\n", out_v[0], out_v[1], out_v[2]);
                } else {
                    /* Player and world/w_ models: align feet to Z=0 and scale players into Helix's 56u standing / 40u ducked hull */
                    gs_strbuf_printf(&sb, "v %.4f %.4f %.4f\n",
                        out_v[0] * player_scale, out_v[1] * player_scale, (out_v[2] + ground_shift) * player_scale);
                    if (numbones > 0) {
                        int sb_idx = (b >= 0 && b < numbones) ? b : 0;
                        gs_strbuf_printf(&sb, "skin %d %d 1.0 %.4f %.4f %.4f 0.0 0.0 1.0\n",
                            global_v_offset + v + 1, sb_idx,
                            in_v[0] * player_scale, in_v[1] * player_scale, in_v[2] * player_scale);
                    }
                }
            }
            free(vert_norm_map);

            /* 2. Emit normals for this submodel */
            for (int n = 0; n < model->numnorms; ++n) {
                float in_n[3] = { raw_norms[n * 3 + 0], raw_norms[n * 3 + 1], raw_norms[n * 3 + 2] };
                float out_n[3];
                int b = (norm_bones && numbones > 0) ? norm_bones[n] : -1;
                if (b >= 0 && b < numbones) {
                    gs_vector_rotate(in_n, bonetransforms[b], out_n);
                } else {
                    out_n[0] = in_n[0]; out_n[1] = in_n[1]; out_n[2] = in_n[2];
                }
                if (is_viewmodel) {
                    /* Match the axis permutation: X=Right(out_n[1]), Y=Up(out_n[2]), Z=Forward(out_n[0]) */
                    float nx = out_n[1];
                    float ny = out_n[2];
                    float nz = out_n[0];
                    gs_strbuf_printf(&sb, "vn %.4f %.4f %.4f\n", nx, ny, nz);
                } else {
                    gs_strbuf_printf(&sb, "vn %.4f %.4f %.4f\n", out_n[0], out_n[1], out_n[2]);
                }
            }

            /* 3. Emit meshes: usemtl, vt, faces */
            for (int mesh_idx = 0; mesh_idx < model->nummesh; ++mesh_idx) {
                size_t mesh_offset = (size_t)model->meshindex + (size_t)mesh_idx * sizeof(gs_studiomesh_t);
                if (mesh_offset + sizeof(gs_studiomesh_t) > mdl_size) break;
                const gs_studiomesh_t* mesh = (const gs_studiomesh_t*)(mdl_data + mesh_offset);

                /* Resolve texture */
                int tex_idx = mesh->skinref;
                if (pskinref && tex_idx >= 0 && tex_idx < hdr->numskinref) {
                    tex_idx = pskinref[tex_idx];
                }

                int tex_w = 256;
                int tex_h = 256;
                if (textures && tex_idx >= 0 && tex_idx < hdr->numtextures) {
                    const gs_studiotexture_t* tex = &textures[tex_idx];
                    if (tex->width > 0 && tex->height > 0) {
                        tex_w = tex->width;
                        tex_h = tex->height;
                    }
                    char mat_name[96];
                    snprintf(mat_name, sizeof(mat_name), "textures/models/%s", tex->name);
                    size_t nl = strlen(mat_name);
                    if (nl >= 4 && (strcmp(mat_name + nl - 4, ".bmp") == 0 || strcmp(mat_name + nl - 4, ".BMP") == 0)) {
                        memcpy(mat_name + nl - 4, ".tga", 4);
                    }
                    gs_strbuf_printf(&sb, "usemtl %s\n", mat_name);
                }

                /* Process triangle command list */
                size_t cmd_offset = (size_t)mesh->triangleindex;
                while (cmd_offset + 2 <= mdl_size) {
                    short count;
                    memcpy(&count, mdl_data + cmd_offset, 2);
                    cmd_offset += 2;
                    if (count == 0) break;

                    int is_fan = (count < 0);
                    int num_pts = is_fan ? -count : count;
                    if (num_pts > 256) num_pts = 256;

                    if (cmd_offset + (size_t)num_pts * 8 > mdl_size) break;

                    gs_tri_point_t pts[256];
                    for (int p = 0; p < num_pts; ++p) {
                        short vidx, nidx, s, t;
                        memcpy(&vidx, mdl_data + cmd_offset + 0, 2);
                        memcpy(&nidx, mdl_data + cmd_offset + 2, 2);
                        memcpy(&s, mdl_data + cmd_offset + 4, 2);
                        memcpy(&t, mdl_data + cmd_offset + 6, 2);
                        cmd_offset += 8;

                        float u = (float)s / (float)tex_w;
                        float v = (float)t / (float)tex_h;
                        gs_strbuf_printf(&sb, "vt %.6f %.6f\n", u, v);
                        global_vt_offset++;

                        pts[p].v_idx = global_v_offset + (int)vidx + 1;
                        pts[p].vn_idx = global_vn_offset + (int)nidx + 1;
                        pts[p].vt_idx = global_vt_offset;
                    }

                    if (is_fan) {
                        /* Fan unwinding */
                        for (int i = 1; i + 1 < num_pts; ++i) {
                            if (pts[0].v_idx == pts[i].v_idx || pts[i].v_idx == pts[i + 1].v_idx || pts[0].v_idx == pts[i + 1].v_idx) {
                                continue;
                            }
                            gs_strbuf_printf(&sb, "f %d/%d/%d %d/%d/%d %d/%d/%d\n",
                                pts[0].v_idx, pts[0].vt_idx, pts[0].vn_idx,
                                pts[i].v_idx, pts[i].vt_idx, pts[i].vn_idx,
                                pts[i + 1].v_idx, pts[i + 1].vt_idx, pts[i + 1].vn_idx);
                            total_faces++;
                        }
                    } else {
                        /* Strip unwinding */
                        for (int j = 0; j + 2 < num_pts; ++j) {
                            int i0 = (j & 1) ? (j + 1) : j;
                            int i1 = (j & 1) ? j : (j + 1);
                            int i2 = j + 2;

                            if (pts[i0].v_idx == pts[i1].v_idx || pts[i1].v_idx == pts[i2].v_idx || pts[i0].v_idx == pts[i2].v_idx) {
                                continue;
                            }
                            gs_strbuf_printf(&sb, "f %d/%d/%d %d/%d/%d %d/%d/%d\n",
                                pts[i0].v_idx, pts[i0].vt_idx, pts[i0].vn_idx,
                                pts[i1].v_idx, pts[i1].vt_idx, pts[i1].vn_idx,
                                pts[i2].v_idx, pts[i2].vt_idx, pts[i2].vn_idx);
                            total_faces++;
                        }
                    }
                }
            }

            global_v_offset += model->numverts;
            global_vn_offset += model->numnorms;
        }
    }

    if (total_faces == 0) {
        gs_strbuf_free(&sb);
        return 0;
    }

    *out_obj = (unsigned char*)sb.buf;
    *out_obj_size = (unsigned int)sb.len;
    return 1;
}

int goldsrc_mdl_to_obj(const unsigned char* mdl_data, size_t mdl_size, unsigned char** out_obj, unsigned int* out_obj_size) {
    return goldsrc_mdl_to_obj_ex(mdl_data, mdl_size, out_obj, out_obj_size, 0);
}

/* --- Public API: goldsrc_mdl_visit_textures --- */

int goldsrc_mdl_visit_textures(const unsigned char* mdl_data, size_t mdl_size,
                               GoldSrcMdlTexFn fn, void* user) {
    if (!mdl_data || mdl_size < sizeof(gs_studiohdr_t) || !fn) return 0;
    const gs_studiohdr_t* hdr = (const gs_studiohdr_t*)mdl_data;
    if (hdr->id != GOLDSRC_MDL_ID || hdr->version != GOLDSRC_MDL_VERSION) return 0;
    if (hdr->numtextures <= 0 || hdr->numtextures > 512 || hdr->textureindex <= 0) return 1;
    if ((size_t)hdr->textureindex + (size_t)hdr->numtextures * sizeof(gs_studiotexture_t) > mdl_size) {
        return 0;
    }

    const gs_studiotexture_t* textures = (const gs_studiotexture_t*)(mdl_data + hdr->textureindex);
    for (int i = 0; i < hdr->numtextures; ++i) {
        const gs_studiotexture_t* tex = &textures[i];
        if (tex->width <= 0 || tex->height <= 0 || tex->index <= 0) continue;

        char name[64];
        memcpy(name, tex->name, 64);
        name[63] = '\0';

        char clean[64];
        size_t j = 0;
        for (size_t k = 0; name[k] && j + 1 < sizeof(clean); ++k) {
            unsigned char uc = (unsigned char)name[k];
            char c = (char)tolower(uc);
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) c = '_';
            clean[j++] = c;
        }
        clean[j] = '\0';
        size_t clen = strlen(clean);
        if (clen > 4 && strcmp(clean + clen - 4, "_bmp") == 0) clean[clen - 4] = '\0';
        else if (clen > 4 && strcmp(clean + clen - 4, "_tga") == 0) clean[clen - 4] = '\0';
        if (!clean[0]) continue;

        int is_masked = (name[0] == '{' || (tex->flags & 0x0040) != 0) ? 1 : 0;
        fn(user, clean, i, is_masked);
    }
    return 1;
}

/* --- Public API: goldsrc_mdl_extract_texture --- */

int goldsrc_mdl_extract_texture(const unsigned char* mdl_data, size_t mdl_size, int tex_index, unsigned char** out_tga, unsigned int* out_tga_size, char* out_name, size_t max_name) {
    if (!mdl_data || mdl_size < sizeof(gs_studiohdr_t) || !out_tga || !out_tga_size || tex_index < 0) {
        return 0;
    }

    const gs_studiohdr_t* hdr = (const gs_studiohdr_t*)mdl_data;
    if (hdr->id != GOLDSRC_MDL_ID || hdr->version != GOLDSRC_MDL_VERSION) {
        return 0;
    }

    if (tex_index >= hdr->numtextures) {
        return 0;
    }

    size_t tex_offset = (size_t)hdr->textureindex + (size_t)tex_index * sizeof(gs_studiotexture_t);
    if (tex_offset + sizeof(gs_studiotexture_t) > mdl_size) {
        return 0;
    }

    const gs_studiotexture_t* tex = (const gs_studiotexture_t*)(mdl_data + tex_offset);
    if (tex->width <= 0 || tex->height <= 0 || tex->width > 4096 || tex->height > 4096) {
        return 0;
    }

    size_t num_pixels = (size_t)tex->width * (size_t)tex->height;
    size_t pix_offset = (size_t)tex->index;
    size_t pal_offset = pix_offset + num_pixels;

    if (pal_offset + 768 > mdl_size) {
        return 0;
    }

    if (out_name && max_name > 0) {
        strncpy(out_name, tex->name, max_name - 1);
        out_name[max_name - 1] = '\0';
    }

    /* Allocate 18-byte TGA header + 32-bit BGRA pixels */
    size_t tga_size = 18 + num_pixels * 4;
    unsigned char* tga = (unsigned char*)malloc(tga_size);
    if (!tga) {
        return 0;
    }

    memset(tga, 0, 18);
    tga[2] = 2;  /* Uncompressed true-color image */
    tga[12] = (unsigned char)(tex->width & 0xFF);
    tga[13] = (unsigned char)((tex->width >> 8) & 0xFF);
    tga[14] = (unsigned char)(tex->height & 0xFF);
    tga[15] = (unsigned char)((tex->height >> 8) & 0xFF);
    tga[16] = 32; /* 32 bits per pixel */
    tga[17] = 0x20 | 0x08; /* Top-down ordering + 8 alpha bits */

    const unsigned char* pixels = mdl_data + pix_offset;
    const unsigned char* palette = mdl_data + pal_offset;
    unsigned char* dst = tga + 18;

    int is_blue_key = (palette[255 * 3 + 0] == 0 && palette[255 * 3 + 1] == 0 && palette[255 * 3 + 2] == 255);
    int is_masked = (tex->name[0] == '{') || ((tex->flags & 0x0040) != 0) || is_blue_key;

    for (size_t i = 0; i < num_pixels; ++i) {
        unsigned char pal_idx = pixels[i];
        unsigned char r = palette[pal_idx * 3 + 0];
        unsigned char g = palette[pal_idx * 3 + 1];
        unsigned char b = palette[pal_idx * 3 + 2];
        int transparent = is_masked && (pal_idx == 255 || (r == 0 && g == 0 && b == 255));
        if (transparent) {
            dst[i * 4 + 0] = 0;
            dst[i * 4 + 1] = 0;
            dst[i * 4 + 2] = 0;
            dst[i * 4 + 3] = 0;
        } else {
            dst[i * 4 + 0] = b;
            dst[i * 4 + 1] = g;
            dst[i * 4 + 2] = r;
            dst[i * 4 + 3] = 255;
        }
    }

    if (is_masked) {
        unsigned int w = (unsigned int)tex->width;
        unsigned int h = (unsigned int)tex->height;
        for (unsigned int y = 0; y < h; ++y) {
            for (unsigned int x = 0; x < w; ++x) {
                unsigned int i = y * w + x;
                if (dst[i * 4 + 3] != 0) continue;
                unsigned int sr = 0, sg = 0, sb = 0, cnt = 0;
                const int dx[4] = { -1, 1, 0, 0 };
                const int dy[4] = { 0, 0, -1, 1 };
                for (int d = 0; d < 4; ++d) {
                    int nx = (int)x + dx[d];
                    int ny = (int)y + dy[d];
                    if (nx >= 0 && nx < (int)w && ny >= 0 && ny < (int)h) {
                        unsigned int ni = (unsigned int)ny * w + (unsigned int)nx;
                        if (dst[ni * 4 + 3] == 255) {
                            sb += dst[ni * 4 + 0];
                            sg += dst[ni * 4 + 1];
                            sr += dst[ni * 4 + 2];
                            cnt++;
                        }
                    }
                }
                if (cnt > 0) {
                    dst[i * 4 + 0] = (unsigned char)(sb / cnt);
                    dst[i * 4 + 1] = (unsigned char)(sg / cnt);
                    dst[i * 4 + 2] = (unsigned char)(sr / cnt);
                }
            }
        }
    }

    *out_tga = tga;
    *out_tga_size = (unsigned int)tga_size;
    return 1;
}

static void gs_write_u32_le(unsigned char* p, unsigned int v) {
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)((v >> 8) & 0xFF);
    p[2] = (unsigned char)((v >> 16) & 0xFF);
    p[3] = (unsigned char)((v >> 24) & 0xFF);
}

static void gs_write_f32_le(unsigned char* p, float f) {
    unsigned int bits = 0;
    memcpy(&bits, &f, 4);
    gs_write_u32_le(p, bits);
}

int goldsrc_mdl_seq_to_hxac(const unsigned char* mdl_data, size_t mdl_size,
                         const char* seq_label, int looped, int bone_filter,
                         unsigned char** out_hxac, unsigned int* out_size) {
    if (!mdl_data || mdl_size < sizeof(gs_studiohdr_t) || !seq_label || !out_hxac || !out_size) return 0;
    const gs_studiohdr_t* hdr = (const gs_studiohdr_t*)mdl_data;
    if (hdr->id != GOLDSRC_MDL_ID || hdr->version != GOLDSRC_MDL_VERSION) return 0;

    int numbones = hdr->numbones;
    if (numbones <= 0 || numbones > GOLDSRC_MAX_BONES) return 0;
    if ((size_t)hdr->boneindex + (size_t)numbones * sizeof(gs_studiobone_t) > mdl_size) return 0;
    const gs_studiobone_t* bones = (const gs_studiobone_t*)(mdl_data + hdr->boneindex);

    if (hdr->numseq <= 0 || (size_t)hdr->seqindex + (size_t)hdr->numseq * sizeof(gs_mstudioseqdesc_t) > mdl_size) return 0;
    const gs_mstudioseqdesc_t* all_seqs = (const gs_mstudioseqdesc_t*)(mdl_data + hdr->seqindex);

    const gs_mstudioseqdesc_t* seq = NULL;
    for (int s = 0; s < hdr->numseq; ++s) {
        if (strcmp(all_seqs[s].label, seq_label) == 0) {
            seq = &all_seqs[s];
            break;
        }
    }
    if (!seq && strcmp(seq_label, "crouch_plant") == 0) {
        for (int s = 0; s < hdr->numseq; ++s) {
            if (strstr(all_seqs[s].label, "plant") != NULL) {
                seq = &all_seqs[s];
                break;
            }
        }
    }
    if (!seq && strncmp(seq_label, "die", 3) == 0) {
        static const char* const death_hints[] = { "die_simple", "death1", "die", "death" };
        for (size_t h = 0; h < sizeof(death_hints) / sizeof(death_hints[0]) && !seq; ++h)
            for (int s = 0; s < hdr->numseq; ++s)
                if (strstr(all_seqs[s].label, death_hints[h]) != NULL) {
                    seq = &all_seqs[s];
                    break;
                }
        if (!seq) return 0; /* never substitute an unrelated clip for a death */
    }
    if (!seq && hdr->numseq > 1) seq = &all_seqs[1];
    if (!seq) return 0;
    if ((size_t)seq->animindex + (size_t)numbones * sizeof(gs_mstudioanim_t) > mdl_size) return 0;
    const gs_mstudioanim_t* anims = (const gs_mstudioanim_t*)(mdl_data + seq->animindex);

    char bone_names[GOLDSRC_MAX_BONES][64];
    int selected_bones[GOLDSRC_MAX_BONES];
    int num_channels = 0;

    for (int i = 0; i < numbones; ++i) {
        strncpy(bone_names[i], bones[i].name, 63);
        bone_names[i][63] = '\0';
        for (int k = (int)strlen(bone_names[i]) - 1; k >= 0 && bone_names[i][k] == ' '; --k) {
            bone_names[i][k] = '\0';
        }
        for (int k = 0; bone_names[i][k]; ++k) {
            if (bone_names[i][k] == '"') bone_names[i][k] = '_';
        }
        if (!bone_names[i][0]) snprintf(bone_names[i], 64, "bone_%d", i);
        for (int prev = 0; prev < i; ++prev) {
            if (strcmp(bone_names[prev], bone_names[i]) == 0) {
                snprintf(bone_names[i], 64, "bone_%d", i);
                break;
            }
        }

        /* Check if bone belongs to requested layer:
           1 = lower body (root 0, pelvis 1, and leg hierarchy descending from thigh/butt)
           2 = upper body (spine 2 and all descendants except legs) */
        int is_upper = 0;
        int cur = i;
        int depth = 0;
        while (cur >= 0 && cur < numbones && depth++ < numbones) {
            if (strstr(bone_names[cur], "Spine") != NULL || strstr(bone_names[cur], "Neck") != NULL ||
                strstr(bone_names[cur], "Head") != NULL || strstr(bone_names[cur], "Clavicle") != NULL ||
                strstr(bone_names[cur], "Bomb") != NULL) {
                is_upper = 1;
                break;
            }
            cur = bones[cur].parent;
        }
        if (bone_filter == 1 && is_upper) continue;
        if (bone_filter == 2 && !is_upper) continue;
        selected_bones[num_channels++] = i;
    }

    if (num_channels <= 0) return 0;

    int num_frames = seq->numframes;
    if (num_frames < 1) num_frames = 1;
    if (num_frames > 512) num_frames = 512;
    float fps = (seq->fps > 0.5f && seq->fps < 500.0f) ? seq->fps : 20.0f;
    unsigned int flags = looped ? 1u : 0u;

    size_t header_sz = 36 + (size_t)num_channels * 64;
    size_t cells = (size_t)num_frames * (size_t)num_channels;
    size_t total_sz = header_sz + cells * 28;
    unsigned char* buf = (unsigned char*)malloc(total_sz);
    if (!buf) return 0;
    memset(buf, 0, total_sz);

    memcpy(buf, "HXAC1\0\0\0", 8);
    gs_write_u32_le(buf + 8, (unsigned int)num_frames);
    gs_write_u32_le(buf + 12, (unsigned int)num_channels);
    gs_write_f32_le(buf + 16, fps);
    gs_write_u32_le(buf + 20, flags);
    gs_write_f32_le(buf + 24, 0.0f);
    gs_write_f32_le(buf + 28, 0.0f);
    gs_write_f32_le(buf + 32, 0.0f);

    for (int c = 0; c < num_channels; ++c) {
        int b = selected_bones[c];
        memcpy(buf + 36 + (size_t)c * 64, bone_names[b], strlen(bone_names[b]) + 1);
    }

    /* Reference frame 0 XY of root bone so locomotion cycles stay in-place on entity origin */
    float root_xy0[2] = { bones[0].value[0], bones[0].value[1] };
    {
        const gs_mstudioanim_t* ranim = &anims[0];
        const unsigned char* rbytes = (const unsigned char*)ranim;
        for (int j = 0; j < 2; ++j) {
            if (ranim->offset[j] != 0 &&
                (size_t)(rbytes - mdl_data) + ranim->offset[j] + sizeof(gs_mstudioanimvalue_t) <= mdl_size) {
                const gs_mstudioanimvalue_t* av = (const gs_mstudioanimvalue_t*)(rbytes + ranim->offset[j]);
                float val = 0.f;
                gs_extract_anim_value(0, av, bones[0].scale[j], &val);
                root_xy0[j] += val;
            }
        }
    }

    const int is_viewmodel = (hdr->name[0] == 'v' && hdr->name[1] == '_') || (strstr(hdr->name, "/v_") != NULL) || (strstr(hdr->name, "\\v_") != NULL);
    const int is_p_model = (hdr->name[0] == 'p' && hdr->name[1] == '_') || (strstr(hdr->name, "/p_") != NULL) || (strstr(hdr->name, "\\p_") != NULL);
    const int is_player = !is_viewmodel && !is_p_model && (hdr->numseq > 10);
    const float player_scale = is_player ? GOLDSRC_PLAYER_SCALE : 1.0f;
    const float ground_shift = is_player ? gs_seq_ground_shift(seq) : 0.0f;

    size_t sample_ofs = header_sz;
    for (int f = 0; f < num_frames; ++f) {
        for (int c = 0; c < num_channels; ++c) {
            int i = selected_bones[c];
            float pos[3], rot[3];
            const gs_mstudioanim_t* panim = &anims[i];
            const unsigned char* panim_bytes = (const unsigned char*)panim;

            for (int j = 0; j < 3; ++j) {
                pos[j] = bones[i].value[j];
                if (panim->offset[j] != 0 &&
                    (size_t)(panim_bytes - mdl_data) + panim->offset[j] + sizeof(gs_mstudioanimvalue_t) <= mdl_size) {
                    const gs_mstudioanimvalue_t* av = (const gs_mstudioanimvalue_t*)(panim_bytes + panim->offset[j]);
                    float val = 0.f;
                    if (!is_viewmodel && num_frames == 2) {
                        float v0 = 0.f, v1 = 0.f;
                        gs_extract_anim_value(0, av, bones[i].scale[j], &v0);
                        gs_extract_anim_value(1, av, bones[i].scale[j], &v1);
                        val = 0.5f * (v0 + v1);
                    } else {
                        gs_extract_anim_value(f, av, bones[i].scale[j], &val);
                    }
                    pos[j] += val;
                }
            }
            for (int j = 0; j < 3; ++j) {
                rot[j] = bones[i].value[j + 3];
                if (panim->offset[j + 3] != 0 &&
                    (size_t)(panim_bytes - mdl_data) + panim->offset[j + 3] + sizeof(gs_mstudioanimvalue_t) <= mdl_size) {
                    const gs_mstudioanimvalue_t* av = (const gs_mstudioanimvalue_t*)(panim_bytes + panim->offset[j + 3]);
                    float val = 0.f;
                    if (!is_viewmodel && num_frames == 2) {
                        float v0 = 0.f, v1 = 0.f;
                        gs_extract_anim_value(0, av, bones[i].scale[j + 3], &v0);
                        gs_extract_anim_value(1, av, bones[i].scale[j + 3], &v1);
                        val = 0.5f * (v0 + v1);
                    } else {
                        gs_extract_anim_value(f, av, bones[i].scale[j + 3], &val);
                    }
                    rot[j] += val;
                }
            }
            int par = (bones[i].parent < 0 || bones[i].parent >= i) ? -1 : bones[i].parent;
            float q[4];
            gs_angle_quaternion(rot, q);
            if (is_viewmodel) {
                float qv[4] = { q[1], q[2], q[0], q[3] };
                float pv[3] = {
                    pos[1] * GOLDSRC_VM_SCALE + (par == -1 ? GOLDSRC_VM_OFF_X : 0.0f),
                    pos[2] * GOLDSRC_VM_SCALE + (par == -1 ? GOLDSRC_VM_OFF_Y : 0.0f),
                    pos[0] * GOLDSRC_VM_SCALE + (par == -1 ? GOLDSRC_VM_OFF_Z : 0.0f)
                };
                gs_write_f32_le(buf + sample_ofs + 0, qv[0]);
                gs_write_f32_le(buf + sample_ofs + 4, qv[1]);
                gs_write_f32_le(buf + sample_ofs + 8, qv[2]);
                gs_write_f32_le(buf + sample_ofs + 12, qv[3]);
                gs_write_f32_le(buf + sample_ofs + 16, pv[0]);
                gs_write_f32_le(buf + sample_ofs + 20, pv[1]);
                gs_write_f32_le(buf + sample_ofs + 24, pv[2]);
            } else {
                if (par == -1) {
                    pos[0] = root_xy0[0] * player_scale;
                    pos[1] = root_xy0[1] * player_scale;
                    pos[2] = (pos[2] + ground_shift) * player_scale;
                } else {
                    pos[0] *= player_scale;
                    pos[1] *= player_scale;
                    pos[2] *= player_scale;
                }
                gs_write_f32_le(buf + sample_ofs + 0, q[0]);
                gs_write_f32_le(buf + sample_ofs + 4, q[1]);
                gs_write_f32_le(buf + sample_ofs + 8, q[2]);
                gs_write_f32_le(buf + sample_ofs + 12, q[3]);
                gs_write_f32_le(buf + sample_ofs + 16, pos[0]);
                gs_write_f32_le(buf + sample_ofs + 20, pos[1]);
                gs_write_f32_le(buf + sample_ofs + 24, pos[2]);
            }
            sample_ofs += 28;
        }
    }

    *out_hxac = buf;
    *out_size = (unsigned int)total_sz;
    return 1;
}

static int goldsrc_mdl_strcasecmp(const char* a, const char* b) {
    while (*a && *b) {
        int ca = (*a >= 'A' && *a <= 'Z') ? (*a + 32) : *a;
        int cb = (*b >= 'A' && *b <= 'Z') ? (*b + 32) : *b;
        if (ca != cb) return ca - cb;
        ++a; ++b;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

static int goldsrc_mdl_find_exact_seq(const gs_mstudioseqdesc_t* seqs, int numseq, const char* label) {
    for (int s = 0; s < numseq; ++s) {
        if (goldsrc_mdl_strcasecmp(seqs[s].label, label) == 0) return s;
    }
    return -1;
}

static int goldsrc_mdl_pick_first(const gs_mstudioseqdesc_t* seqs, int numseq, const char* const* names) {
    for (int i = 0; names[i] != NULL; ++i) {
        int idx = goldsrc_mdl_find_exact_seq(seqs, numseq, names[i]);
        if (idx >= 0) return idx;
    }
    return -1;
}

int goldsrc_mdl_find_vm_seq(const unsigned char* mdl_data, size_t mdl_size,
                         const char* action, int silenced) {
    if (!mdl_data || mdl_size < sizeof(gs_studiohdr_t) || !action || !*action) return -1;
    const gs_studiohdr_t* hdr = (const gs_studiohdr_t*)mdl_data;
    if (hdr->id != GOLDSRC_MDL_ID || hdr->version != GOLDSRC_MDL_VERSION) return -1;
    if (hdr->numseq <= 0 || (size_t)hdr->seqindex + (size_t)hdr->numseq * sizeof(gs_mstudioseqdesc_t) > mdl_size) return -1;
    const gs_mstudioseqdesc_t* seqs = (const gs_mstudioseqdesc_t*)(mdl_data + hdr->seqindex);

    if (goldsrc_mdl_strcasecmp(action, "idle") == 0) {
        static const char* const kUnsil[] = { "idle_unsil", "idle1", "idle", NULL };
        static const char* const kSil[]   = { "idle", "idle1", NULL };
        int idx = goldsrc_mdl_pick_first(seqs, hdr->numseq, silenced ? kSil : kUnsil);
        return idx >= 0 ? idx : 0;
    }
    if (goldsrc_mdl_strcasecmp(action, "reload") == 0) {
        static const char* const kUnsil[] = { "reload_unsil", "reload", "insert", "start_reload", NULL };
        static const char* const kSil[]   = { "reload", "insert", "start_reload", NULL };
        return goldsrc_mdl_pick_first(seqs, hdr->numseq, silenced ? kSil : kUnsil);
    }
    if (goldsrc_mdl_strcasecmp(action, "shoot") == 0) {
        static const char* const kUnsil[] = { "shoot1_unsil", "shoot1", "shoot", "fire", "shoot2_unsil", "shoot2", "pressbutton", "midslash1", "slash1", "stab", NULL };
        static const char* const kSil[]   = { "shoot1", "shoot", "fire", "shoot2", "pressbutton", "midslash1", "slash1", "stab", NULL };
        return goldsrc_mdl_pick_first(seqs, hdr->numseq, silenced ? kSil : kUnsil);
    }
    if (goldsrc_mdl_strcasecmp(action, "plant") == 0) {
        static const char* const kPlant[] = { "pressbutton", "arm", "shoot1", "shoot", NULL };
        return goldsrc_mdl_pick_first(seqs, hdr->numseq, kPlant);
    }
    if (goldsrc_mdl_strcasecmp(action, "draw") == 0) {
        static const char* const kUnsil[] = { "draw_unsil", "draw", "deploy", NULL };
        static const char* const kSil[]   = { "draw", "deploy", NULL };
        return goldsrc_mdl_pick_first(seqs, hdr->numseq, silenced ? kSil : kUnsil);
    }
    if (goldsrc_mdl_strcasecmp(action, "slash") == 0 ||
        goldsrc_mdl_strcasecmp(action, "slash1") == 0 ||
        goldsrc_mdl_strcasecmp(action, "midslash1") == 0) {
        static const char* const kSlash1[] = { "midslash1", "slash1", "midslash2", "slash2", NULL };
        return goldsrc_mdl_pick_first(seqs, hdr->numseq, kSlash1);
    }
    if (goldsrc_mdl_strcasecmp(action, "slash2") == 0 ||
        goldsrc_mdl_strcasecmp(action, "midslash2") == 0) {
        static const char* const kSlash2[] = { "midslash2", "slash2", "midslash1", "slash1", NULL };
        return goldsrc_mdl_pick_first(seqs, hdr->numseq, kSlash2);
    }
    if (goldsrc_mdl_strcasecmp(action, "stab") == 0) {
        static const char* const kStab[] = { "stab", "stab_miss", "midslash1", "slash1", NULL };
        return goldsrc_mdl_pick_first(seqs, hdr->numseq, kStab);
    }
    if (goldsrc_mdl_strcasecmp(action, "stab_miss") == 0) {
        static const char* const kStabMiss[] = { "stab_miss", "stab", "midslash1", "slash1", NULL };
        return goldsrc_mdl_pick_first(seqs, hdr->numseq, kStabMiss);
    }
    if (goldsrc_mdl_strcasecmp(action, "altraise") == 0) {
        static const char* const kSil[]   = { "add_silencer", NULL };
        static const char* const kUnsil[] = { "detach_silencer", NULL };
        return goldsrc_mdl_pick_first(seqs, hdr->numseq, silenced ? kSil : kUnsil);
    }
    return -1;
}

int goldsrc_mdl_vm_seq_to_hxac(const unsigned char* mdl_data, size_t mdl_size,
                            const char* action, int silenced,
                            unsigned char** out_hxac, unsigned int* out_size) {
    if (!mdl_data || mdl_size < sizeof(gs_studiohdr_t) || !action || !out_hxac || !out_size) return 0;
    int idx = goldsrc_mdl_find_vm_seq(mdl_data, mdl_size, action, silenced);
    if (idx < 0) return 0;
    const gs_studiohdr_t* hdr = (const gs_studiohdr_t*)mdl_data;
    const gs_mstudioseqdesc_t* seqs = (const gs_mstudioseqdesc_t*)(mdl_data + hdr->seqindex);
    int looped = (goldsrc_mdl_strcasecmp(action, "idle") == 0) ? 1 : 0;
    return goldsrc_mdl_seq_to_hxac(mdl_data, mdl_size, seqs[idx].label, looped, 0, out_hxac, out_size);
}
