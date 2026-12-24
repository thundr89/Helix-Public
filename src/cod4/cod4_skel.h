#ifndef COD4_SKEL_H
#define COD4_SKEL_H

#include <stdint.h>
#include <stddef.h>

#define COD4_SKEL_MAX_BONES 256

typedef struct Cod4SkelXform {
    float pos[3];
    float quat[4]; /* x, y, z, w (unit quaternion) */
} Cod4SkelXform;

typedef struct Cod4SkelModel {
    unsigned num_bones;
    unsigned num_root_bones;
    const char* const* bone_names; /* [num_bones], resolved script strings */
    const uint8_t* parent_list;    /* [num_bones - num_root_bones], offset back to parent */
    const uint8_t* quats;          /* [8 * nonroot], 4 x i16 LE per nonroot bone, / 32767.0f */
    const uint8_t* trans;          /* [12 * nonroot] (stride 12 bytes: 3 x f32 LE per nonroot bone) */
    const uint8_t* base_mat;       /* [32 * num_bones] (DObjAnimMat: quat[4], trans[3], weight), or NULL */
} Cod4SkelModel;

typedef struct Cod4SkelAnim {
    uint16_t num_frames;
    uint8_t bone_count[10];        /* bone_count[9] == total bones in anim */
    const char* const* bone_names; /* [bone_count[9]], resolved script strings */
    const uint8_t* data_byte;      unsigned data_byte_len;
    const uint8_t* data_short;     unsigned data_short_len;
    const uint8_t* data_int;       unsigned data_int_len;
    const uint8_t* random_short;   unsigned random_short_len;
    const uint8_t* random_byte;    unsigned random_byte_len;
    const uint8_t* indices;        unsigned indices_len;
} Cod4SkelAnim;

typedef struct Cod4AnimFrame0 {
    unsigned num_bones;
    const char* bone_names[COD4_SKEL_MAX_BONES];
    uint8_t has_rot[COD4_SKEL_MAX_BONES];
    float rot[COD4_SKEL_MAX_BONES][4];   /* unit quat x,y,z,w */
    uint8_t has_trans[COD4_SKEL_MAX_BONES];
    float trans[COD4_SKEL_MAX_BONES][3]; /* translation offset/value */
} Cod4AnimFrame0;

int cod4_skel_decode_anim_at(const Cod4SkelAnim* anim, float norm_t, Cod4AnimFrame0* out_frame);
int cod4_skel_decode_anim_frame0(const Cod4SkelAnim* anim, Cod4AnimFrame0* out_frame0);

/* Convert IW3 Cod4SkelXform to Helix 3x4 column-major matrix (12 floats: col0, col1, col2, trans)
   using P: (x, y, z)_iw3 -> (-y, z, x)_hx. */
void cod4_skel_xform_to_hx_mat34(const Cod4SkelXform* xf, float out12[12]);

/* Compute rigid delta D = B * inv(A) in IW3 space, then convert to Helix 3x4 (12 floats). */
void cod4_skel_delta_to_hx_mat34(const Cod4SkelXform* from_a, const Cod4SkelXform* to_b, float out12[12]);

int cod4_skel_compute_pose(const Cod4SkelModel* model,
                           const Cod4AnimFrame0* anim_opt,
                           const Cod4SkelXform* graft_parent_opt,
                           Cod4SkelXform* out_world,
                           Cod4SkelXform* out_bind);

int cod4_skel_find_bone(const Cod4SkelModel* model, const char* name);

int cod4_skel_skin_surface(unsigned vert_count,
                           const float* in_pos,
                           const float* in_nrm,
                           int deformed,
                           const uint16_t blend_counts[4],
                           const uint8_t* verts_blend,
                           unsigned verts_blend_bytes,
                           const uint8_t* rigid_lists,
                           unsigned rigid_count,
                           unsigned num_bones,
                           const Cod4SkelXform* world,
                           const Cod4SkelXform* bind,
                           float* out_pos,
                           float* out_nrm);

#endif

#ifdef COD4_SKEL_IMPLEMENTATION

#include <stdlib.h>
#include <string.h>
#include <math.h>

#define COD4_SKEL_QSCALE 32767.0f
#define COD4_SKEL_WSCALE 65536.0f
#define COD4_SKEL_BONE_SHIFT 6u

static float skel_rd_f32(const uint8_t* p) {
    uint32_t u = (uint32_t)p[0]
               | ((uint32_t)p[1] << 8)
               | ((uint32_t)p[2] << 16)
               | ((uint32_t)p[3] << 24);
    float f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

static unsigned skel_rd_u16(const uint8_t* p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

static int skel_rd_i16(const uint8_t* p) {
    unsigned u = skel_rd_u16(p);
    if (u >= 0x8000u) return (int)u - 0x10000;
    return (int)u;
}

static void skel_qnorm(float q[4]) {
    float n = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
    if (n > 0.0f) {
        float s = 1.0f / sqrtf(n);
        q[0] *= s;
        q[1] *= s;
        q[2] *= s;
        q[3] *= s;
    } else {
        q[0] = 0.0f;
        q[1] = 0.0f;
        q[2] = 0.0f;
        q[3] = 1.0f;
    }
}

static void skel_qmul(const float a[4], const float b[4], float out[4]) {
    out[0] = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
    out[1] = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
    out[2] = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
    out[3] = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
}

static void skel_qrot(const float q[4], const float v[3], float out[3]) {
    float tx = 2.0f * (q[1] * v[2] - q[2] * v[1]);
    float ty = 2.0f * (q[2] * v[0] - q[0] * v[2]);
    float tz = 2.0f * (q[0] * v[1] - q[1] * v[0]);
    out[0] = v[0] + q[3] * tx + (q[1] * tz - q[2] * ty);
    out[1] = v[1] + q[3] * ty + (q[2] * tx - q[0] * tz);
    out[2] = v[2] + q[3] * tz + (q[0] * ty - q[1] * tx);
}

static void skel_qrot_conj(const float q[4], const float v[3], float out[3]) {
    float cq[4];
    cq[0] = -q[0];
    cq[1] = -q[1];
    cq[2] = -q[2];
    cq[3] = q[3];
    skel_qrot(cq, v, out);
}

static void skel_quat_from_i16(const uint8_t* p, float out[4]) {
    unsigned i;
    for (i = 0; i < 4u; i++) {
        out[i] = (float)skel_rd_i16(p + 2u * i) / COD4_SKEL_QSCALE;
    }
    skel_qnorm(out);
}

static void skel_vec3_from_f32(const uint8_t* p, float out[3]) {
    unsigned c;
    for (c = 0; c < 3u; c++) out[c] = skel_rd_f32(p + 4u * c);
}

static int skel_ci_eq(const char* a, const char* b) {
    unsigned char ca, cb;
    for (;;) {
        ca = (unsigned char)*a++;
        cb = (unsigned char)*b++;
        if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb - 'A' + 'a');
        if (ca != cb) return 0;
        if (ca == 0u) return 1;
    }
}

typedef struct {
    const uint8_t* base;
    unsigned len;
    unsigned at;
} SkelCur;

static void skel_cur_init(SkelCur* c, const uint8_t* base, unsigned len) {
    c->base = base;
    c->len = len;
    c->at = 0u;
}

static int skel_cur_take(SkelCur* c, unsigned n, const uint8_t** out) {
    if (n == 0u) {
        if (out) *out = c->base ? c->base + c->at : NULL;
        return 1;
    }
    if (c->base == NULL || c->len == 0u) return 0;
    if (c->at > c->len) return 0;
    if (n > c->len - c->at) return 0;
    if (out) *out = c->base + c->at;
    c->at += n;
    return 1;
}

static int skel_keys_sample(SkelCur* shortc, SkelCur* bytec, SkelCur* idxc, int wide,
                            float target_f, unsigned* out_k, unsigned* out_i0,
                            unsigned* out_i1, float* out_alpha) {
    const uint8_t* p;
    unsigned size, nkeys, i, prev_k = 0u, cur_k = 0u;
    unsigned i0 = 0u, i1 = 0u;
    float alpha = 0.0f;
    if (!skel_cur_take(shortc, 2u, &p)) return 0;
    size = skel_rd_u16(p);
    nkeys = size + 1u;
    if (out_k) *out_k = nkeys;
    if (!wide) {
        if (!skel_cur_take(bytec, nkeys, &p)) return 0;
        for (i = 0u; i < nkeys; i++) {
            cur_k = (unsigned)p[i];
            if (i == 0u) { prev_k = cur_k; i0 = i1 = 0u; }
            else if ((float)cur_k >= target_f) {
                i0 = i - 1u; i1 = i;
                alpha = (cur_k > prev_k) ? (target_f - (float)prev_k) / (float)(cur_k - prev_k) : 0.0f;
                if (alpha < 0.0f) alpha = 0.0f;
                if (alpha > 1.0f) alpha = 1.0f;
                break;
            } else {
                prev_k = cur_k; i0 = i1 = i;
            }
        }
    } else {
        const uint8_t* kbuf;
        if (size >= 64u) {
            unsigned skip = 2u * (((size - 1u) >> 8) + 2u);
            if (!skel_cur_take(shortc, skip, &p)) return 0;
            if (!skel_cur_take(idxc, 2u * nkeys, &kbuf)) return 0;
        } else {
            if (!skel_cur_take(shortc, 2u * nkeys, &kbuf)) return 0;
        }
        for (i = 0u; i < nkeys; i++) {
            cur_k = skel_rd_u16(kbuf + i * 2u);
            if (i == 0u) { prev_k = cur_k; i0 = i1 = 0u; }
            else if ((float)cur_k >= target_f) {
                i0 = i - 1u; i1 = i;
                alpha = (cur_k > prev_k) ? (target_f - (float)prev_k) / (float)(cur_k - prev_k) : 0.0f;
                if (alpha < 0.0f) alpha = 0.0f;
                if (alpha > 1.0f) alpha = 1.0f;
                break;
            } else {
                prev_k = cur_k; i0 = i1 = i;
            }
        }
    }
    if (out_i0) *out_i0 = i0;
    if (out_i1) *out_i1 = i1;
    if (out_alpha) *out_alpha = alpha;
    return 1;
}

int cod4_skel_decode_anim_at(const Cod4SkelAnim* anim, float norm_t, Cod4AnimFrame0* out_frame0) {
    unsigned n, sum_rot, sum_tr, bone, part, count, j, k, b, c;
    SkelCur bytec, shortc, intc, rshortc, rbytec, idxc;
    int wide;
    float target_f;
    unsigned char seen[COD4_SKEL_MAX_BONES];

    if (anim == NULL || out_frame0 == NULL) return 0;
    n = anim->bone_count[9];
    if (n == 0u || n > COD4_SKEL_MAX_BONES) return 0;
    if (anim->bone_names == NULL) return 0;
    if (norm_t < 0.0f) norm_t = 0.0f;
    if (norm_t > 1.0f) norm_t = 1.0f;
    target_f = norm_t * (float)anim->num_frames;

    sum_rot = 0u;
    sum_tr = 0u;
    for (part = 0u; part < 5u; part++) sum_rot += anim->bone_count[part];
    for (part = 5u; part < 9u; part++) sum_tr += anim->bone_count[part];
    if (sum_rot != n || sum_tr != n) return 0;

    memset(out_frame0, 0, sizeof(*out_frame0));
    out_frame0->num_bones = n;
    for (bone = 0u; bone < n; bone++) out_frame0->bone_names[bone] = anim->bone_names[bone];

    skel_cur_init(&bytec, anim->data_byte, anim->data_byte_len);
    skel_cur_init(&shortc, anim->data_short, anim->data_short_len);
    skel_cur_init(&intc, anim->data_int, anim->data_int_len);
    skel_cur_init(&rshortc, anim->random_short, anim->random_short_len);
    skel_cur_init(&rbytec, anim->random_byte, anim->random_byte_len);
    skel_cur_init(&idxc, anim->indices, anim->indices_len);
    wide = (anim->num_frames >= 256u);
    memset(seen, 0, sizeof(seen));

    bone = 0u;
    for (j = 0u; j < (unsigned)anim->bone_count[0]; j++) {
        if (bone >= n) return 0;
        out_frame0->has_rot[bone] = 1u;
        out_frame0->rot[bone][0] = 0.0f;
        out_frame0->rot[bone][1] = 0.0f;
        out_frame0->rot[bone][2] = 0.0f;
        out_frame0->rot[bone][3] = 1.0f;
        bone++;
    }

    for (part = 1u; part < 5u; part++) {
        int keyed = (part <= 2u);
        int half = ((part & 1u) == 1u);
        unsigned comps = half ? 2u : 4u;
        float q0[4], q1[4], q[4];
        SkelCur* src;
        count = anim->bone_count[part];
        for (j = 0u; j < (unsigned)count; j++) {
            unsigned nkeys = 1u, i0 = 0u, i1 = 0u;
            float alpha = 0.0f;
            const uint8_t* raw = NULL;
            if (bone >= n) return 0;
            if (keyed) {
                if (!skel_keys_sample(&shortc, &bytec, &idxc, wide, target_f, &nkeys, &i0, &i1, &alpha)) return 0;
                src = &rshortc;
            } else {
                src = &shortc;
            }
            if (!skel_cur_take(src, nkeys * comps * 2u, &raw)) return 0;
            {
                const uint8_t* r0 = raw + (size_t)i0 * comps * 2u;
                const uint8_t* r1 = raw + (size_t)i1 * comps * 2u;
                if (half) {
                    q0[0] = 0.0f; q0[1] = 0.0f;
                    q0[2] = (float)skel_rd_i16(r0) / COD4_SKEL_QSCALE;
                    q0[3] = (float)skel_rd_i16(r0 + 2u) / COD4_SKEL_QSCALE;
                    q1[0] = 0.0f; q1[1] = 0.0f;
                    q1[2] = (float)skel_rd_i16(r1) / COD4_SKEL_QSCALE;
                    q1[3] = (float)skel_rd_i16(r1 + 2u) / COD4_SKEL_QSCALE;
                } else {
                    for (k = 0u; k < 4u; k++) {
                        q0[k] = (float)skel_rd_i16(r0 + k * 2u) / COD4_SKEL_QSCALE;
                        q1[k] = (float)skel_rd_i16(r1 + k * 2u) / COD4_SKEL_QSCALE;
                    }
                }
                skel_qnorm(q0);
                skel_qnorm(q1);
                if (i0 == i1 || alpha <= 0.0f) {
                    memcpy(q, q0, sizeof(q));
                } else {
                    float dot = q0[0]*q1[0] + q0[1]*q1[1] + q0[2]*q1[2] + q0[3]*q1[3];
                    float s1 = (dot < 0.0f) ? -1.0f : 1.0f;
                    for (k = 0u; k < 4u; k++) q[k] = q0[k] * (1.0f - alpha) + (s1 * q1[k]) * alpha;
                    skel_qnorm(q);
                }
            }
            out_frame0->has_rot[bone] = 1u;
            memcpy(out_frame0->rot[bone], q, sizeof(q));
            bone++;
        }
    }

    for (part = 5u; part < 9u; part++) {
        count = anim->bone_count[part];
        for (j = 0u; j < (unsigned)count; j++) {
            const uint8_t* p;
            if (!skel_cur_take(&bytec, 1u, &p)) return 0;
            b = p[0];
            if (b >= n || seen[b] != 0u) return 0;
            seen[b] = 1u;
            if (part == 5u || part == 6u) {
                float mins[3], size[3], v0[3], v1[3];
                unsigned nkeys = 1u, i0 = 0u, i1 = 0u;
                float alpha = 0.0f;
                const uint8_t* raw = NULL;
                if (!skel_keys_sample(&shortc, &bytec, &idxc, wide, target_f, &nkeys, &i0, &i1, &alpha)) return 0;
                for (c = 0u; c < 3u; c++) {
                    const uint8_t* q;
                    if (!skel_cur_take(&intc, 4u, &q)) return 0;
                    mins[c] = skel_rd_f32(q);
                }
                for (c = 0u; c < 3u; c++) {
                    const uint8_t* q;
                    if (!skel_cur_take(&intc, 4u, &q)) return 0;
                    size[c] = skel_rd_f32(q);
                }
                if (part == 5u) {
                    if (!skel_cur_take(&rbytec, nkeys * 3u, &raw)) return 0;
                    for (c = 0u; c < 3u; c++) {
                        v0[c] = (float)raw[i0 * 3u + c];
                        v1[c] = (float)raw[i1 * 3u + c];
                    }
                } else {
                    if (!skel_cur_take(&rshortc, nkeys * 6u, &raw)) return 0;
                    for (c = 0u; c < 3u; c++) {
                        v0[c] = (float)skel_rd_u16(raw + i0 * 6u + c * 2u);
                        v1[c] = (float)skel_rd_u16(raw + i1 * 6u + c * 2u);
                    }
                }
                out_frame0->has_trans[b] = 1u;
                for (c = 0u; c < 3u; c++) {
                    float vc = v0[c] * (1.0f - alpha) + v1[c] * alpha;
                    out_frame0->trans[b][c] = mins[c] + size[c] * vc;
                }
            } else if (part == 7u) {
                float o[3];
                for (c = 0u; c < 3u; c++) {
                    const uint8_t* q;
                    if (!skel_cur_take(&intc, 4u, &q)) return 0;
                    o[c] = skel_rd_f32(q);
                }
                out_frame0->has_trans[b] = 1u;
                memcpy(out_frame0->trans[b], o, sizeof(o));
            } else {
                out_frame0->has_trans[b] = 0u;
            }
        }
    }
    return 1;
}

int cod4_skel_decode_anim_frame0(const Cod4SkelAnim* anim, Cod4AnimFrame0* out_frame0) {
    return cod4_skel_decode_anim_at(anim, 0.0f, out_frame0);
}

void cod4_skel_xform_to_hx_mat34(const Cod4SkelXform* xf, float out12[12]) {
    /* Basis vectors of Helix space in IW3 space:
       hx_X = (0, -1, 0)_iw3, hx_Y = (0, 0, 1)_iw3, hx_Z = (1, 0, 0)_iw3.
       Column c of R_hx is P * (R_iw3 * hx_basis[c]). */
    static const float kBasis[3][3] = {
        { 0.0f, -1.0f, 0.0f },
        { 0.0f,  0.0f, 1.0f },
        { 1.0f,  0.0f, 0.0f }
    };
    int c;
    for (c = 0; c < 3; c++) {
        float r[3];
        skel_qrot(xf->quat, kBasis[c], r);
        out12[c * 3 + 0] = -r[1];
        out12[c * 3 + 1] =  r[2];
        out12[c * 3 + 2] =  r[0];
    }
    out12[9]  = -xf->pos[1];
    out12[10] =  xf->pos[2];
    out12[11] =  xf->pos[0];
}

void cod4_skel_delta_to_hx_mat34(const Cod4SkelXform* from_a, const Cod4SkelXform* to_b, float out12[12]) {
    /* D = B * inv(A): D.q = B.q * conj(A.q), D.p = B.p - rot(D.q, A.p) */
    float inv_aq[4], dq[4], rot_ap[3];
    Cod4SkelXform d;
    inv_aq[0] = -from_a->quat[0];
    inv_aq[1] = -from_a->quat[1];
    inv_aq[2] = -from_a->quat[2];
    inv_aq[3] =  from_a->quat[3];
    skel_qmul(to_b->quat, inv_aq, dq);
    skel_qnorm(dq);
    skel_qrot(dq, from_a->pos, rot_ap);
    d.quat[0] = dq[0]; d.quat[1] = dq[1]; d.quat[2] = dq[2]; d.quat[3] = dq[3];
    d.pos[0] = to_b->pos[0] - rot_ap[0];
    d.pos[1] = to_b->pos[1] - rot_ap[1];
    d.pos[2] = to_b->pos[2] - rot_ap[2];
    cod4_skel_xform_to_hx_mat34(&d, out12);
}

int cod4_skel_find_bone(const Cod4SkelModel* model, const char* name) {
    unsigned i, n;
    if (model == NULL || name == NULL || model->bone_names == NULL) return -1;
    n = model->num_bones;
    if (n == 0u || n > COD4_SKEL_MAX_BONES) return -1;
    for (i = 0u; i < n; i++) {
        const char* b = model->bone_names[i];
        if (b != NULL && skel_ci_eq(b, name)) return (int)i;
    }
    return -1;
}

int cod4_skel_compute_pose(const Cod4SkelModel* model,
                           const Cod4AnimFrame0* anim_opt,
                           const Cod4SkelXform* graft_parent_opt,
                           Cod4SkelXform* out_world,
                           Cod4SkelXform* out_bind) {
    unsigned n, roots, nonroot, i, k, j, c;
    int match;

    if (model == NULL || out_world == NULL || out_bind == NULL) return 0;
    n = model->num_bones;
    if (n == 0u || n > COD4_SKEL_MAX_BONES) return 0;
    roots = model->num_root_bones;
    if (roots > n) return 0;
    if (model->bone_names == NULL) return 0;
    nonroot = n - roots;
    if (nonroot > 0u && model->parent_list == NULL) return 0;

    for (i = 0u; i < n; i++) {
        if (model->base_mat != NULL) {
            const uint8_t* m = model->base_mat + 32u * (size_t)i;
            float q[4], p[3];
            for (c = 0u; c < 4u; c++) q[c] = skel_rd_f32(m + 4u * c);
            for (c = 0u; c < 3u; c++) p[c] = skel_rd_f32(m + 16u + 4u * c);
            skel_qnorm(q);
            memcpy(out_bind[i].quat, q, sizeof(q));
            memcpy(out_bind[i].pos, p, sizeof(p));
        } else if (i < roots) {
            out_bind[i].quat[0] = 0.0f;
            out_bind[i].quat[1] = 0.0f;
            out_bind[i].quat[2] = 0.0f;
            out_bind[i].quat[3] = 1.0f;
            out_bind[i].pos[0] = 0.0f;
            out_bind[i].pos[1] = 0.0f;
            out_bind[i].pos[2] = 0.0f;
        } else {
            unsigned off, p;
            float lr[4], lp[3], tmp[4];
            k = i - roots;
            off = model->parent_list[k];
            if (off < 1u || off > i) return 0;
            p = i - off;
            if (model->quats != NULL) {
                skel_quat_from_i16(model->quats + 8u * (size_t)k, lr);
            } else {
                lr[0] = 0.0f;
                lr[1] = 0.0f;
                lr[2] = 0.0f;
                lr[3] = 1.0f;
            }
            if (model->trans != NULL) {
                skel_vec3_from_f32(model->trans + 12u * (size_t)k, lp);
            } else {
                lp[0] = 0.0f;
                lp[1] = 0.0f;
                lp[2] = 0.0f;
            }
            {
                float rp[3];
                skel_qrot(out_bind[p].quat, lp, rp);
                for (c = 0u; c < 3u; c++) out_bind[i].pos[c] = out_bind[p].pos[c] + rp[c];
            }
            skel_qmul(out_bind[p].quat, lr, tmp);
            skel_qnorm(tmp);
            memcpy(out_bind[i].quat, tmp, sizeof(tmp));
        }
    }

    for (i = 0u; i < n; i++) {
        match = -1;
        if (anim_opt != NULL &&
            anim_opt->num_bones > 0u &&
            anim_opt->num_bones <= COD4_SKEL_MAX_BONES) {
            const char* mn = model->bone_names[i];
            if (mn != NULL) {
                for (j = 0u; j < anim_opt->num_bones; j++) {
                    const char* an = anim_opt->bone_names[j];
                    if (an != NULL && skel_ci_eq(an, mn)) {
                        match = (int)j;
                        break;
                    }
                }
            }
        }

        if (i < roots) {
            if (graft_parent_opt != NULL && i == 0u) {
                /* The grafted root bone IS the parent's attach bone (e.g. tag_weapon);
                   do not re-apply the animation track a second time. */
                memcpy(out_world[i].pos, graft_parent_opt->pos, sizeof(out_world[i].pos));
                memcpy(out_world[i].quat, graft_parent_opt->quat, sizeof(out_world[i].quat));
                skel_qnorm(out_world[i].quat);
            } else {
                float lr[4], lp[3];
                int use_anim = (match >= 0);
                if (use_anim && anim_opt->has_rot[match] != 0u) {
                    memcpy(lr, anim_opt->rot[match], sizeof(lr));
                } else if (model->base_mat != NULL) {
                    const uint8_t* m = model->base_mat + 32u * (size_t)i;
                    for (c = 0u; c < 4u; c++) lr[c] = skel_rd_f32(m + 4u * c);
                    skel_qnorm(lr);
                } else {
                    lr[0] = 0.0f;
                    lr[1] = 0.0f;
                    lr[2] = 0.0f;
                    lr[3] = 1.0f;
                }
                if (use_anim && anim_opt->has_trans[match] != 0u) {
                    memcpy(lp, anim_opt->trans[match], sizeof(lp));
                } else if (model->base_mat != NULL) {
                    const uint8_t* m = model->base_mat + 32u * (size_t)i;
                    for (c = 0u; c < 3u; c++) lp[c] = skel_rd_f32(m + 16u + 4u * c);
                } else {
                    lp[0] = 0.0f;
                    lp[1] = 0.0f;
                    lp[2] = 0.0f;
                }
                if (graft_parent_opt != NULL) {
                    float rp[3], tmp[4];
                    skel_qrot(graft_parent_opt->quat, lp, rp);
                    for (c = 0u; c < 3u; c++) out_world[i].pos[c] = graft_parent_opt->pos[c] + rp[c];
                    skel_qmul(graft_parent_opt->quat, lr, tmp);
                    skel_qnorm(tmp);
                    memcpy(out_world[i].quat, tmp, sizeof(tmp));
                } else {
                    skel_qnorm(lr);
                    memcpy(out_world[i].quat, lr, sizeof(lr));
                    memcpy(out_world[i].pos, lp, sizeof(lp));
                }
            }
        } else {
            unsigned off, p;
            float lr[4], lp[3], tmp[4];
            int use_anim = (match >= 0);
            k = i - roots;
            off = model->parent_list[k];
            if (off < 1u || off > i) return 0;
            p = i - off;
            if (model->quats != NULL) {
                skel_quat_from_i16(model->quats + 8u * (size_t)k, lr);
            } else {
                lr[0] = 0.0f;
                lr[1] = 0.0f;
                lr[2] = 0.0f;
                lr[3] = 1.0f;
            }
            if (model->trans != NULL) {
                skel_vec3_from_f32(model->trans + 12u * (size_t)k, lp);
            } else {
                lp[0] = 0.0f;
                lp[1] = 0.0f;
                lp[2] = 0.0f;
            }
            if (use_anim) {
                if (anim_opt->has_rot[match] != 0u) {
                    memcpy(lr, anim_opt->rot[match], sizeof(lr));
                }
                if (anim_opt->has_trans[match] != 0u) {
                    for (c = 0u; c < 3u; c++) {
                        lp[c] += anim_opt->trans[match][c];
                    }
                }
            }
            {
                float rp[3];
                skel_qrot(out_world[p].quat, lp, rp);
                for (c = 0u; c < 3u; c++) out_world[i].pos[c] = out_world[p].pos[c] + rp[c];
            }
            skel_qmul(out_world[p].quat, lr, tmp);
            skel_qnorm(tmp);
            memcpy(out_world[i].quat, tmp, sizeof(tmp));
        }
    }
    return 1;
}

static void skel_skin_vert(unsigned v,
                           const float* in_pos,
                           const float* in_nrm,
                           const int* bone_idx,
                           const float* weights,
                           int ninf,
                           unsigned num_bones,
                           const Cod4SkelXform* world,
                           const Cod4SkelXform* bind,
                           float* out_pos,
                           float* out_nrm) {
    float acc[3];
    float nacc[3];
    int have_nrm = (in_nrm != NULL && out_nrm != NULL);
    int i, c;
    size_t base = (size_t)v * 3u;

    acc[0] = 0.0f;
    acc[1] = 0.0f;
    acc[2] = 0.0f;
    nacc[0] = 0.0f;
    nacc[1] = 0.0f;
    nacc[2] = 0.0f;

    for (i = 0; i < ninf; i++) {
        unsigned b = (unsigned)bone_idx[i];
        const Cod4SkelXform* W = &world[b];
        const Cod4SkelXform* B = &bind[b];
        float d[3], lp[3], pp[3];
        float w = weights[i];
        (void)num_bones;
        for (c = 0; c < 3; c++) d[c] = in_pos[base + (size_t)c] - B->pos[c];
        skel_qrot_conj(B->quat, d, lp);
        skel_qrot(W->quat, lp, pp);
        for (c = 0; c < 3; c++) {
            pp[c] += W->pos[c];
            acc[c] += w * pp[c];
        }
        if (have_nrm) {
            float dn[3], ln[3], pn[3];
            for (c = 0; c < 3; c++) dn[c] = in_nrm[base + (size_t)c];
            skel_qrot_conj(B->quat, dn, ln);
            skel_qrot(W->quat, ln, pn);
            for (c = 0; c < 3; c++) nacc[c] += w * pn[c];
        }
    }

    for (c = 0; c < 3; c++) out_pos[base + (size_t)c] = acc[c];
    if (have_nrm) {
        float n = nacc[0] * nacc[0] + nacc[1] * nacc[1] + nacc[2] * nacc[2];
        if (n > 0.0f) {
            float s = 1.0f / sqrtf(n);
            for (c = 0; c < 3; c++) out_nrm[base + (size_t)c] = nacc[c] * s;
        } else {
            for (c = 0; c < 3; c++) out_nrm[base + (size_t)c] = 0.0f;
        }
    }
}

int cod4_skel_skin_surface(unsigned vert_count,
                           const float* in_pos,
                           const float* in_nrm,
                           int deformed,
                           const uint16_t blend_counts[4],
                           const uint8_t* verts_blend,
                           unsigned verts_blend_bytes,
                           const uint8_t* rigid_lists,
                           unsigned rigid_count,
                           unsigned num_bones,
                           const Cod4SkelXform* world,
                           const Cod4SkelXform* bind,
                           float* out_pos,
                           float* out_nrm) {
    unsigned v, e, r, j, total, words, at;
    int bi[4];
    float wt[4];

    if (out_pos == NULL || in_pos == NULL) return 0;
    if (num_bones == 0u || num_bones > COD4_SKEL_MAX_BONES) return 0;
    if (world == NULL || bind == NULL) return 0;

    memcpy(out_pos, in_pos, (size_t)vert_count * 3u * sizeof(float));
    if (in_nrm != NULL && out_nrm != NULL) {
        memcpy(out_nrm, in_nrm, (size_t)vert_count * 3u * sizeof(float));
    }
    if (vert_count == 0u) return 1;

    if (deformed != 0) {
        if (blend_counts == NULL || verts_blend == NULL) return 0;
        total = 0u;
        words = 0u;
        for (e = 0u; e < 4u; e++) {
            unsigned cnt = blend_counts[e];
            total += cnt;
            words += cnt * (1u + 2u * e);
        }
        if (total != vert_count) return 0;
        if ((size_t)verts_blend_bytes < (size_t)words * 2u) return 0;
        at = 0u;
        v = 0u;
        for (e = 0u; e < 4u; e++) {
            unsigned cnt = blend_counts[e];
            unsigned t;
            float sum;
            for (j = 0u; j < cnt; j++) {
                const uint8_t* w = verts_blend + (size_t)at * 2u;
                unsigned off0 = skel_rd_u16(w);
                if ((off0 & 63u) != 0u) return 0;
                bi[0] = (int)(off0 >> COD4_SKEL_BONE_SHIFT);
                if ((unsigned)bi[0] >= num_bones) return 0;
                sum = 0.0f;
                for (t = 0u; t < e; t++) {
                    unsigned o = skel_rd_u16(w + (size_t)(1u + 2u * t) * 2u);
                    unsigned g = skel_rd_u16(w + (size_t)(2u + 2u * t) * 2u);
                    if ((o & 63u) != 0u) return 0;
                    bi[1 + (int)t] = (int)(o >> COD4_SKEL_BONE_SHIFT);
                    if ((unsigned)bi[1 + (int)t] >= num_bones) return 0;
                    wt[1 + (int)t] = (float)g / COD4_SKEL_WSCALE;
                    sum += wt[1 + (int)t];
                }
                wt[0] = 1.0f - sum;
                skel_skin_vert(v, in_pos, in_nrm, bi, wt, (int)e + 1,
                               num_bones, world, bind, out_pos, out_nrm);
                at += 1u + 2u * e;
                v++;
            }
        }
        return 1;
    }

    if (rigid_count == 0u) {
        bi[0] = 0;
        wt[0] = 1.0f;
        for (v = 0u; v < vert_count; v++) {
            skel_skin_vert(v, in_pos, in_nrm, bi, wt, 1,
                           num_bones, world, bind, out_pos, out_nrm);
        }
        return 1;
    }

    if (rigid_lists == NULL) return 0;
    v = 0u;
    for (r = 0u; r < rigid_count; r++) {
        const uint8_t* ent = rigid_lists + (size_t)r * 12u;
        unsigned off = skel_rd_u16(ent);
        unsigned cnt = skel_rd_u16(ent + 2u);
        if ((off & 63u) != 0u) return 0;
        bi[0] = (int)(off >> COD4_SKEL_BONE_SHIFT);
        if ((unsigned)bi[0] >= num_bones) return 0;
        wt[0] = 1.0f;
        for (j = 0u; j < cnt; j++) {
            if (v >= vert_count) return 0;
            skel_skin_vert(v, in_pos, in_nrm, bi, wt, 1,
                           num_bones, world, bind, out_pos, out_nrm);
            v++;
        }
    }
    if (v != vert_count) return 0;
    return 1;
}

#endif /* COD4_SKEL_IMPLEMENTATION */
