/* GPL-2.0-or-later. Path blockers are separate from physical solidity.
 * A hidden brush may temporarily prevent navigation (maps/burnville.gsc).
 * Cache handles only. The actual state is saved with each VM entity. */
static void sp_paths_restore(CodGame *g) {
    g->block_count = gsc_runtime_find_entities(g->runtime,"@blockedPath","yes",
                                               g->blockers,COD_PATH_BLOCKERS);
}

static void sp_paths_remove(CodGame *g, int id) {
    for (int i=0; i<g->block_count; ++i) {
        if (g->blockers[i] != id) continue;
        g->blockers[i] = g->blockers[--g->block_count];
        break;
    }
}

static int sp_paths_toggle(CodGame *g, int id, int block) {
    GscArgument flag = {0};
    int i;
    for (i=0; i<g->block_count && g->blockers[i]!=id; ++i) {}
    if (block == (i<g->block_count)) return 1;
    if (block && i == COD_PATH_BLOCKERS) return -1;
    flag.kind = GSC_NATIVE_STRING;
    flag.text = block ? "yes" : "no";
    if (!gsc_runtime_set_entity_value(g->runtime,id,"@blockedPath",NULL,&flag)) return -1;
    if (block) g->blockers[g->block_count++] = id;
    else sp_paths_remove(g,id);
    return 1;
}

static int sp_path_blocked(CodGame *g, const float from[3], const float to[3], int stance) {
    if (!g->block_count) return 0;
    float mins[3] = {-10,-10,stance==2 ? 8.f : stance==1 ? 12.f : 20.f};
    float maxs[3] = {10,10,mins[2]+(stance==2 ? 16.f : stance==1 ? 28.f : 40.f)};
    for (int i=0; i<g->block_count; ++i) {
        int id = g->blockers[i];
        const char *model = host_key(g,id,"model");
        if (model && model[0]=='*') {
            char *tail;
            long number = strtol(model+1,&tail,10);
            hxSGTrace hit = {0};
            if (*tail || number<=0 || number>INT_MAX-1024) continue;
            if (!g->imp->trace_query ||
                !g->imp->trace_query(g->eng,from,to,mins,maxs,1|4|16|32,
                                     -1024-(int)number,&hit)) return 1;
            if (hit.startsolid || hit.allsolid || hit.fraction<1.f) return 1;
        } else {
            /* Dynamic model: project the live origin onto this segment.
             * Without an authored radius only the actor's footprint is known. */
            float pos[3], dx=to[0]-from[0], dy=to[1]-from[1], length2=dx*dx+dy*dy;
            if (!g->imp->entity_transform ||
                !g->imp->entity_transform(g->eng,id,NULL,NULL,pos,NULL)) continue;
            float t=length2>0 ? ((pos[0]-from[0])*dx+(pos[1]-from[1])*dy)/length2 : 0;
            t=fmaxf(0,fminf(1,t));
            const char *raw=host_key(g,id,"radius");
            float radius=raw ? strtof(raw,NULL) : 0;
            if (!isfinite(radius) || radius<0) radius=0;
            float dz=pos[2]-(from[2]+t*(to[2]-from[2]));
            if (dz < -radius || dz > maxs[2]+radius) continue;
            dx=pos[0]-from[0]-t*dx;
            dy=pos[1]-from[1]-t*dy;
            if (dx*dx+dy*dy <= (radius+maxs[0])*(radius+maxs[0])) return 1;
        }
    }
    return 0;
}
