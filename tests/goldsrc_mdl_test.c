#include "goldsrc/mdl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fails = 0;

#define CHECK(c)                                                               \
  do {                                                                         \
    if (!(c)) {                                                                \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);             \
      g_fails++;                                                               \
    }                                                                          \
  } while (0)

#pragma pack(push, 1)

typedef struct {
  int id;
  int version;
  char name[64];
  int length;
  float eyeposition[3];
  float min[3];
  float max[3];
  float bbmin[3];
  float bbmax[3];
  int flags;
  int numbones, boneindex;
  int numbonecontrollers, bonecontrollerindex;
  int numhitboxes, hitboxindex;
  int numseq, seqindex;
  int numseqgroups, seqgroupindex;
  int numtextures, textureindex, texturedataindex;
  int numskinref, numskinfamilies, skinindex;
  int numbodyparts, bodypartindex;
  int numattachments, attachmentindex;
  int soundtable, soundindex;
  int soundgroups, soundgroupindex;
  int numtransitions, transitionindex;
} SynthHdr;

typedef struct {
  char name[32];
  int parent;
  int flags;
  int bonecontroller[6];
  float value[6];
  float scale[6];
} SynthBone;

typedef struct {
  char name[64];
  int nummodels;
  int base;
  int modelindex;
} SynthBodypart;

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
} SynthModel;

typedef struct {
  int numtriangles;
  int triangleindex;
  int skinref;
  int numnorms;
  int normindex;
} SynthMesh;

typedef struct {
  char name[64];
  int flags;
  int width;
  int height;
  int index;
} SynthTex;

typedef struct {
  char label[32];
  float fps;
  int flags;
  int activity;
  int actweight;
  int numevents;
  int eventindex;
  int numframes;
  int numpivots;
  int pivotindex;
  int motiontype;
  int motionbone;
  float linearmovement[3];
  int automoveposindex;
  int automoveangleindex;
  float bbmin[3];
  float bbmax[3];
  int numblends;
  int animindex;
  int blendtype[2];
  float blendstart[2];
  float blendend[2];
  int blendparent;
  int seqgroup;
  int entrynode;
  int exitnode;
  int nodeflags;
  int nextseq;
} SynthSeq;

typedef struct {
  unsigned short offset[6];
} SynthAnim;

#pragma pack(pop)

static float read_f32_le(const unsigned char *p) {
  unsigned int u = (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
                   ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
  float f = 0.0f;
  memcpy(&f, &u, sizeof(f));
  return f;
}

static unsigned char *build_synth_multi_seq_mdl(const char *name, int num_seqs,
                                                const char *const *labels,
                                                const float *bbmin_z,
                                                const float *bbmax_z,
                                                size_t *out_size) {
  size_t sz = 16384;
  unsigned char *buf = (unsigned char *)calloc(1, sz);
  if (!buf)
    return NULL;
  SynthHdr *h = (SynthHdr *)buf;
  h->id = 0x54534449;
  h->version = 10;
  strncpy(h->name, name, sizeof(h->name) - 1);

  int off = (int)sizeof(SynthHdr);
  h->numbones = 2;
  h->boneindex = off;
  SynthBone *bones = (SynthBone *)(buf + off);
  strcpy(bones[0].name, "Bip01");
  bones[0].parent = -1;
  bones[0].value[0] = 2.0f;
  bones[0].value[1] = 4.0f;
  bones[0].value[2] = 0.0f;
  strcpy(bones[1].name, "Bip01 Spine");
  bones[1].parent = 0;
  bones[1].value[2] = 25.0f;
  off += (int)sizeof(SynthBone) * 2;

  h->numseq = num_seqs;
  h->seqindex = off;
  SynthSeq *seqs = (SynthSeq *)(buf + off);
  off += (int)sizeof(SynthSeq) * num_seqs;

  for (int s = 0; s < num_seqs; ++s) {
    strncpy(seqs[s].label, labels[s], sizeof(seqs[s].label) - 1);
    seqs[s].fps = 30.0f;
    seqs[s].numframes = 4;
    seqs[s].numblends = 1;
    seqs[s].bbmin[2] = bbmin_z[s];
    seqs[s].bbmax[2] = bbmax_z[s];
    seqs[s].animindex = off;
    off += (int)sizeof(SynthAnim) * 2;
  }

  h->numbodyparts = 1;
  h->bodypartindex = off;
  SynthBodypart *bp = (SynthBodypart *)(buf + off);
  strcpy(bp->name, "body");
  bp->nummodels = 1;
  off += (int)sizeof(SynthBodypart);
  bp->modelindex = off;

  SynthModel *mdl = (SynthModel *)(buf + off);
  strcpy(mdl->name, "mesh");
  mdl->numverts = 3;
  mdl->numnorms = 3;
  mdl->nummesh = 1;
  off += (int)sizeof(SynthModel);

  mdl->vertinfoindex = off;
  buf[off + 0] = 0;
  buf[off + 1] = 1;
  buf[off + 2] = 1;
  off += 4;
  mdl->vertindex = off;
  float *v = (float *)(buf + off);
  v[0] = 0.0f;
  v[1] = 0.0f;
  v[2] = -36.7f;
  v[3] = 10.0f;
  v[4] = 0.0f;
  v[5] = 0.0f;
  v[6] = 0.0f;
  v[7] = 0.0f;
  v[8] = 2.0f;
  off += 3 * 3 * (int)sizeof(float);

  mdl->norminfoindex = off;
  buf[off + 0] = 0;
  buf[off + 1] = 1;
  buf[off + 2] = 1;
  off += 4;
  mdl->normindex = off;
  float *n = (float *)(buf + off);
  for (int i = 0; i < 3; ++i) {
    n[i * 3 + 0] = 0.0f;
    n[i * 3 + 1] = 0.0f;
    n[i * 3 + 2] = 1.0f;
  }
  off += 3 * 3 * (int)sizeof(float);

  mdl->meshindex = off;
  SynthMesh *mesh = (SynthMesh *)(buf + off);
  mesh->numtriangles = 1;
  mesh->skinref = 0;
  off += (int)sizeof(SynthMesh);
  mesh->triangleindex = off;
  short *tri = (short *)(buf + off);
  tri[0] = 3;
  tri[1] = 0;
  tri[2] = 0;
  tri[3] = 0;
  tri[4] = 0;
  tri[5] = 1;
  tri[6] = 1;
  tri[7] = 1;
  tri[8] = 0;
  tri[9] = 2;
  tri[10] = 2;
  tri[11] = 0;
  tri[12] = 1;
  tri[13] = 0;
  off += 14 * (int)sizeof(short);

  h->length = off;
  *out_size = (size_t)off;
  return buf;
}

static void test_crouch_and_player_scale(void) {
  const char *labels[12] = {"dummy", "idle1", "crouch_idle", "crouchrun",
                            "walk",  "run",   "jump",        "s7",
                            "s8",    "s9",    "s10",         "s11"};
  const float bbmin_z[12] = {-43.4f, -36.7f, -18.9f, -19.4f, -37.0f, -36.6f,
                             -45.4f, -36.7f, -36.7f, -36.7f, -36.7f, -36.7f};
  const float bbmax_z[12] = {27.8f, 25.6f, 27.9f, 32.1f, 28.5f, 26.6f,
                             25.4f, 25.6f, 25.6f, 25.6f, 25.6f, 25.6f};
  size_t sz = 0;
  unsigned char *mdl = build_synth_multi_seq_mdl(
      "models/player/gign/gign.mdl", 12, labels, bbmin_z, bbmax_z, &sz);
  CHECK(mdl != NULL);

  /* Standing idle1 vs crouch_idle root Z in HXAC1 */
  unsigned char *stand_hxac = NULL;
  unsigned int stand_sz = 0;
  CHECK(goldsrc_mdl_seq_to_hxac(mdl, sz, "idle1", 1, 1, &stand_hxac,
                                &stand_sz) == 1);
  unsigned char *crouch_hxac = NULL;
  unsigned int crouch_sz = 0;
  CHECK(goldsrc_mdl_seq_to_hxac(mdl, sz, "crouch_idle", 1, 1, &crouch_hxac,
                                &crouch_sz) == 1);

  if (stand_hxac && crouch_hxac) {
    /* Header = 36 + 1*64 = 100 bytes; first sample pos_z at +24 */
    float stand_z = read_f32_le(stand_hxac + 100 + 24);
    float crouch_z = read_f32_le(crouch_hxac + 100 + 24);
    /* Standing ~ 36.7 * 0.875 = 32.11; Crouching ~ 18.9 * 0.875 = 16.54
     * (NOT 37.0!) */
    CHECK(stand_z > 30.0f && stand_z < 34.0f);
    CHECK(crouch_z > 14.0f && crouch_z < 19.0f);
    CHECK(stand_z - crouch_z > 12.0f);
  }
  free(stand_hxac);
  free(crouch_hxac);

  /* Player OBJ vertices must be scaled into Helix 56-unit hull (not 64-unit) */
  unsigned char *obj = NULL;
  unsigned int obj_sz = 0;
  CHECK(goldsrc_mdl_to_obj(mdl, sz, &obj, &obj_sz) == 1);
  if (obj) {
    float max_z = -1e9f;
    const char *p = (const char *)obj;
    while ((p = strstr(p, "v ")) != NULL) {
      float x, y, z;
      if (sscanf(p, "v %f %f %f", &x, &y, &z) == 3 && z > max_z)
        max_z = z;
      p += 2;
    }
    /* Top vertex in MDL was 25 + 2 = 27 -> (+36.7)*0.875 = 55.7 (was 64.0
     * before scale) */
    CHECK(max_z > 52.0f && max_z < 58.0f);
    free(obj);
  }
  free(mdl);
}

static void test_viewmodel_skin_and_clips(void) {
  const char *labels[7] = {"idle",       "shoot1",       "reload",      "draw",
                           "idle_unsil", "reload_unsil", "add_silencer"};
  const float bbmin_z[7] = {-10, -10, -10, -10, -10, -10, -10};
  const float bbmax_z[7] = {10, 10, 10, 10, 10, 10, 10};
  size_t sz = 0;
  unsigned char *mdl =
      build_synth_multi_seq_mdl("v_usp.mdl", 7, labels, bbmin_z, bbmax_z, &sz);
  CHECK(mdl != NULL);

  /* Viewmodel OBJ must now include bone and skin lines for skeletal animation
   */
  unsigned char *obj = NULL;
  unsigned int obj_sz = 0;
  CHECK(goldsrc_mdl_to_obj(mdl, sz, &obj, &obj_sz) == 1);
  if (obj) {
    CHECK(strstr((const char *)obj, "bone \"") != NULL);
    CHECK(strstr((const char *)obj, "skin ") != NULL);
    free(obj);
  }

  /* Sequence lookup: unsilenced vs silenced */
  CHECK(goldsrc_mdl_find_vm_seq(mdl, sz, "idle", 0) == 4);
  CHECK(goldsrc_mdl_find_vm_seq(mdl, sz, "idle", 1) == 0);
  CHECK(goldsrc_mdl_find_vm_seq(mdl, sz, "reload", 0) == 5);
  CHECK(goldsrc_mdl_find_vm_seq(mdl, sz, "reload", 1) == 2);
  CHECK(goldsrc_mdl_find_vm_seq(mdl, sz, "altraise", 1) == 6);

  unsigned char *hxac = NULL;
  unsigned int hxac_sz = 0;
  CHECK(goldsrc_mdl_vm_seq_to_hxac(mdl, sz, "reload", 0, &hxac, &hxac_sz) == 1);
  if (hxac) {
    CHECK(memcmp(hxac, "HXAC1\0\0\0", 8) == 0);
    /* Root bone in viewmodel space must NOT have +37 player lift */
    float root_z = read_f32_le(hxac + 36 + 2 * 64 + 24);
    CHECK(root_z > -10.0f && root_z < 10.0f);
    free(hxac);
  }
  free(mdl);

  /* Knife viewmodel sequence lookup */
  const char *klabels[6] = {"idle", "slash1",    "draw",
                            "stab", "midslash1", "midslash2"};
  size_t ksz = 0;
  unsigned char *kmdl = build_synth_multi_seq_mdl("v_knife.mdl", 6, klabels,
                                                  bbmin_z, bbmax_z, &ksz);
  CHECK(kmdl != NULL);
  CHECK(goldsrc_mdl_find_vm_seq(kmdl, ksz, "slash", 0) ==
        4); /* prefers midslash1 */
  CHECK(goldsrc_mdl_find_vm_seq(kmdl, ksz, "slash1", 0) == 4);
  CHECK(goldsrc_mdl_find_vm_seq(kmdl, ksz, "slash2", 0) ==
        5); /* prefers midslash2 */
  CHECK(goldsrc_mdl_find_vm_seq(kmdl, ksz, "midslash1", 0) == 4);
  CHECK(goldsrc_mdl_find_vm_seq(kmdl, ksz, "midslash2", 0) == 5);
  CHECK(goldsrc_mdl_find_vm_seq(kmdl, ksz, "stab", 0) == 3);
  free(kmdl);
}

static unsigned char *build_synthetic_mdl(size_t *out_size) {
  size_t total = 4096;
  unsigned char *buf = (unsigned char *)calloc(1, total);
  if (!buf)
    return NULL;

  SynthHdr *hdr = (SynthHdr *)buf;
  hdr->id = 0x54534449; /* "IDST" */
  hdr->version = 10;
  snprintf(hdr->name, sizeof(hdr->name), "synth.mdl");

  size_t cur = sizeof(SynthHdr);

  /* 1 Bone */
  hdr->numbones = 1;
  hdr->boneindex = (int)cur;
  SynthBone *bone = (SynthBone *)(buf + cur);
  snprintf(bone->name, sizeof(bone->name), "root");
  bone->parent = -1;
  cur += sizeof(SynthBone);

  /* 1 Texture: 4x4 */
  hdr->numtextures = 1;
  hdr->textureindex = (int)cur;
  SynthTex *tex = (SynthTex *)(buf + cur);
  snprintf(tex->name, sizeof(tex->name), "synth_tex.bmp");
  tex->width = 4;
  tex->height = 4;
  cur += sizeof(SynthTex);

  tex->index = (int)cur;
  /* 16 pixels + 768 palette */
  memset(buf + cur, 1, 16);
  cur += 16;
  /* Palette: color 1 = RGB(255, 128, 0) */
  buf[cur + 3] = 255;
  buf[cur + 4] = 128;
  buf[cur + 5] = 0;
  cur += 768;

  /* 1 Bodypart */
  hdr->numbodyparts = 1;
  hdr->bodypartindex = (int)cur;
  SynthBodypart *bp = (SynthBodypart *)(buf + cur);
  snprintf(bp->name, sizeof(bp->name), "body");
  bp->nummodels = 1;
  cur += sizeof(SynthBodypart);

  /* 1 Model */
  bp->modelindex = (int)cur;
  SynthModel *mdl = (SynthModel *)(buf + cur);
  snprintf(mdl->name, sizeof(mdl->name), "submodel");
  mdl->nummesh = 1;
  mdl->numverts = 3;
  mdl->numnorms = 3;
  cur += sizeof(SynthModel);

  /* Vertices */
  mdl->vertindex = (int)cur;
  float *v = (float *)(buf + cur);
  v[0] = 0.f;
  v[1] = 0.f;
  v[2] = 0.f;
  v[3] = 1.f;
  v[4] = 0.f;
  v[5] = 0.f;
  v[6] = 0.f;
  v[7] = 1.f;
  v[8] = 0.f;
  cur += 3 * 3 * sizeof(float);

  /* Normals */
  mdl->normindex = (int)cur;
  float *n = (float *)(buf + cur);
  n[0] = 0.f;
  n[1] = 0.f;
  n[2] = 1.f;
  n[3] = 0.f;
  n[4] = 0.f;
  n[5] = 1.f;
  n[6] = 0.f;
  n[7] = 0.f;
  n[8] = 1.f;
  cur += 3 * 3 * sizeof(float);

  /* Bone mappings */
  mdl->vertinfoindex = (int)cur;
  buf[cur + 0] = 0;
  buf[cur + 1] = 0;
  buf[cur + 2] = 0;
  cur += 3;

  mdl->norminfoindex = (int)cur;
  buf[cur + 0] = 0;
  buf[cur + 1] = 0;
  buf[cur + 2] = 0;
  cur += 3;

  /* 1 Mesh */
  mdl->meshindex = (int)cur;
  SynthMesh *mesh = (SynthMesh *)(buf + cur);
  mesh->numtriangles = 1;
  mesh->skinref = 0;
  cur += sizeof(SynthMesh);

  /* Triangle commands: strip of 3 points (count = 3) */
  mesh->triangleindex = (int)cur;
  short *cmd = (short *)(buf + cur);
  cmd[0] = 3; /* 3 pts strip */
  /* pt 0: v=0, n=0, s=0, t=0 */
  cmd[1] = 0;
  cmd[2] = 0;
  cmd[3] = 0;
  cmd[4] = 0;
  /* pt 1: v=1, n=1, s=4, t=0 */
  cmd[5] = 1;
  cmd[6] = 1;
  cmd[7] = 4;
  cmd[8] = 0;
  /* pt 2: v=2, n=2, s=0, t=4 */
  cmd[9] = 2;
  cmd[10] = 2;
  cmd[11] = 0;
  cmd[12] = 4;
  /* terminator */
  cmd[13] = 0;
  cur += 14 * sizeof(short);

  hdr->length = (int)cur;
  *out_size = cur;
  return buf;
}

typedef struct {
  int count;
  char last_name[64];
  int last_index;
  int last_masked;
} MdlTexVisitState;

static void on_test_mdl_tex(void *user, const char *clean_name, int tex_index,
                            int is_masked) {
  MdlTexVisitState *st = (MdlTexVisitState *)user;
  st->count++;
  snprintf(st->last_name, sizeof(st->last_name), "%s", clean_name);
  st->last_index = tex_index;
  st->last_masked = is_masked;
}

int main(void) {
  printf("=== GoldSrc StudioMDL v10 Parser Tests ===\n");

  /* 1. Test error handling */
  {
    unsigned char *obj = NULL;
    unsigned int obj_size = 0;
    CHECK(goldsrc_mdl_to_obj(NULL, 0, &obj, &obj_size) == 0);
    unsigned char dummy[64] = {0};
    CHECK(goldsrc_mdl_to_obj(dummy, sizeof(dummy), &obj, &obj_size) == 0);

    unsigned char *tga = NULL;
    unsigned int tga_size = 0;
    CHECK(goldsrc_mdl_extract_texture(NULL, 0, 0, &tga, &tga_size, NULL, 0) ==
          0);
    CHECK(goldsrc_mdl_extract_texture(dummy, sizeof(dummy), 0, &tga, &tga_size,
                                      NULL, 0) == 0);

    MdlTexVisitState st = {0};
    CHECK(goldsrc_mdl_visit_textures(NULL, 0, on_test_mdl_tex, &st) == 0);
    CHECK(goldsrc_mdl_visit_textures(dummy, sizeof(dummy), on_test_mdl_tex,
                                     &st) == 0);
  }

  /* 2. Synthetic model mesh, texture extraction, texture visitor */
  {
    size_t syn_size = 0;
    unsigned char *syn_data = build_synthetic_mdl(&syn_size);
    CHECK(syn_data != NULL);

    unsigned char *syn_obj = NULL;
    unsigned int syn_obj_size = 0;
    int ok = goldsrc_mdl_to_obj(syn_data, syn_size, &syn_obj, &syn_obj_size);
    CHECK(ok == 1);
    CHECK(syn_obj != NULL);
    CHECK(syn_obj_size > 0);
    if (syn_obj) {
      const char *str = (const char *)syn_obj;
      CHECK(strstr(str, "v ") != NULL);
      CHECK(strstr(str, "vn ") != NULL);
      CHECK(strstr(str, "vt ") != NULL);
      CHECK(strstr(str, "f ") != NULL);
      free(syn_obj);
    }

    MdlTexVisitState vst = {0};
    CHECK(goldsrc_mdl_visit_textures(syn_data, syn_size, on_test_mdl_tex,
                                     &vst) == 1);
    CHECK(vst.count == 1);
    CHECK(vst.last_index == 0);
    CHECK(strcmp(vst.last_name, "synth_tex") == 0);

    unsigned char *syn_tga = NULL;
    unsigned int syn_tga_size = 0;
    char syn_tex_name[64] = {0};
    int tex_ok = goldsrc_mdl_extract_texture(syn_data, syn_size, 0, &syn_tga,
                                             &syn_tga_size, syn_tex_name,
                                             sizeof(syn_tex_name));
    CHECK(tex_ok == 1);
    CHECK(syn_tga != NULL);
    CHECK(syn_tga_size == 18 + 4 * 4 * 4);
    if (syn_tga) {
      CHECK(syn_tga[2] == 2);
      unsigned short w = (unsigned short)(syn_tga[12] | (syn_tga[13] << 8));
      unsigned short h = (unsigned short)(syn_tga[14] | (syn_tga[15] << 8));
      CHECK(w == 4);
      CHECK(h == 4);
      CHECK(syn_tga[16] == 32);
      free(syn_tga);
    }

    unsigned char *bad_tga = NULL;
    unsigned int bad_tga_size = 0;
    CHECK(goldsrc_mdl_extract_texture(syn_data, syn_size, 99, &bad_tga,
                                      &bad_tga_size, NULL, 0) == 0);

    free(syn_data);
  }

  test_crouch_and_player_scale();
  test_viewmodel_skin_and_clips();

  if (g_fails == 0) {
    printf("ALL GOLDSRC MDL TESTS PASSED!\n");
    return 0;
  } else {
    printf("GOLDSRC MDL TESTS FAILED with %d errors!\n", g_fails);
    return 1;
  }
}
