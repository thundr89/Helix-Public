#include "helix/game/iserver_game.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern hxServerGame* helix_sgame_create(void);

static int failures, errors, complete, writes, reject_update, invalid_fixture;
static const char* profile;
static int anim_case, played, wrong, removed, particles, explosions, dropped;
static int d39_spawned, d39_parallel_layers, d39_sum_ok, d39_non_ai_actor_found;
static char cull_dist_cvar[32];
#ifdef HELIX_SCENE_CONTROL_SERVICE
static int cinematics, reverbs, velocities, light_locks;
static int sc_play_cinematic(void* ctx,const char* path){
    (void)ctx;
    if(!path || strcmp(path,"cod_end.roq"))return 0;
    ++cinematics;return 1;
}
static int sc_set_reverb(void* ctx,int client,const char* room,float dry,float wet,float fade){
    (void)ctx;
    if(client!=0 || !room || strcmp(room,"stoneroom"))return 0;
    if(fabsf(dry-0.7f)>0.01f || fabsf(wet-0.3f)>0.01f || fabsf(fade-3.0f)>0.01f)return 0;
    ++reverbs;return 1;
}
static int sc_set_velocity(void* ctx,int client,const float vel[3]){
    (void)ctx;
    if(client!=0 || !vel || vel[0]!=-400.f || vel[1]!=0.f || vel[2]!=100.f)return 0;
    ++velocities;return 1;
}
static int sc_lock_light_vis(void* ctx,int entity,int locked){
    (void)ctx;
    if(entity!=100 || !locked)return 0;
    ++light_locks;return 1;
}
static const hxSGSceneControl mock_scene_control={
    HELIX_SCENE_CONTROL_VERSION,sizeof(hxSGSceneControl),NULL,
    sc_play_cinematic,sc_set_reverb,sc_set_velocity,sc_lock_light_vis
};
static const void* mock_service_query(void* ctx,const char* name,uint32_t version,uint32_t min_size){
    (void)ctx;
    if(name && !strcmp(name,HELIX_SCENE_CONTROL_SERVICE) &&
       version==HELIX_SCENE_CONTROL_VERSION && min_size<=sizeof(hxSGSceneControl))
        return &mock_scene_control;
    return NULL;
}
static const hxSGHostServices mock_host_services={
    HELIX_SGAME_SERVICES_VERSION,sizeof(hxSGHostServices),NULL,mock_service_query
};
#endif
static int emit_particles(hxSGEngine* eng,const float* origin,const float* forward,
                          const hxSGParticle* list,int count){
    (void)eng;(void)origin;(void)forward;(void)list;
    particles+=count;return 1;
}
static int boom_damage(hxSGEngine* eng,const float* origin,float radius,int maximum,int minimum,
                       int attacker,int inflictor,int ignore_players){
    (void)eng;(void)origin;(void)radius;(void)maximum;(void)minimum;
    (void)attacker;(void)inflictor;(void)ignore_players;
    ++explosions;return 1;
}
static int clip_info(hxSGEngine* eng,const char* path,float* duration,int* loop,float* speed){
    (void)eng;
    if(!strcmp(path,"cod/animations/probe.hxa") ||
       !strcmp(path,"cod/animations/probe_multi.hxa") ||
       !strcmp(path,"cod/animations/probe_burst.hxa")){
        *duration=2;*loop=0;*speed=0;return 1;
    }
    return 0;
}
static int clip_note(hxSGEngine* eng,const char* path,int index,hxSGAnimationNote* note){
    (void)eng;
    if(!strcmp(path,"cod/animations/probe_multi.hxa")){
        if(index==-1)return 3;
        if(index==0){note->time=.125f;strcpy(note->name,"step1");return 1;}
        if(index==1){note->time=.25f;strcpy(note->name,"step2");return 1;}
        if(index==2){note->time=.375f;strcpy(note->name,"open");return 1;}
        return 0;
    }
    if(!strcmp(path,"cod/animations/probe_burst.hxa")){
        if(index==-1)return 64;
        if(index<0 || index>=64)return 0;
        note->time=.5f + (float)index*0.005f;
        snprintf(note->name,sizeof(note->name),"n%d",index);
        return 1;
    }
    if(index==-1)return 1;if(index!=0)return 0;
    note->time=.25f;strcpy(note->name,"open");return 1;
}
static int p31_spawned;
static int d35_blocked_trace(hxSGEngine* eng,float x0,float y0,float z0,float x1,float y1,float z1,
                             float minx,float miny,float minz,float maxx,float maxy,float maxz,int mask,
                             float* frac,float* nx,float* ny,float* nz){
    (void)eng;(void)x0;(void)y0;(void)z0;(void)x1;(void)y1;(void)z1;
    (void)minx;(void)miny;(void)minz;(void)maxx;(void)maxy;(void)maxz;(void)mask;
    if(frac)*frac=0.2f;if(nx)*nx=-1.f;if(ny)*ny=0.f;if(nz)*nz=0.f;
    return 1;
}
static int d36_touch_ray(hxSGEngine* eng,const float* s,const float* e,const float* mn,const float* mx,
                         int mask,int brush,hxSGTrace* out){
    (void)eng;(void)s;(void)e;(void)mn;(void)mx;(void)mask;(void)brush;
    memset(out,0,sizeof(*out));out->startsolid=1;out->fraction=0.f;return 1;
}
static int play(hxSGEngine* eng,int id,const hxSGAnimation* cmd){
    (void)eng;
    if(anim_case==39 && id>=400 && id<=721){
        if(cmd){
            if(id<710 && cmd->clips[0] && strstr(cmd->clips[0],"unarmed_standidle_officer"))wrong=1;
            if((id==400 || id==660 || id==699) && cmd->clips[0] && cmd->clips[2] &&
               !strcmp(cmd->clips[0],"cod/animations/probe.hxa") &&
               !strcmp(cmd->clips[2],"cod/animations/probe.hxa"))++d39_parallel_layers;
            if(cmd->clips[0])++played;
        }
        return 1;
    }
    if(anim_case==38 && id==290){if(cmd && cmd->clips[0])++played;return 1;}
    if(anim_case==35 && id>=260 && id<=262){if(cmd && cmd->clips[0])++played;return 1;}
    if((anim_case==31 || anim_case==32) && id>=300 && id<600){if(cmd && cmd->clips[0])++played;return 1;}
    if(id!=100 || !cmd || !cmd->clips[0])return 0;
    if(anim_case==4 || anim_case==10 || anim_case==11 || anim_case==12 || anim_case==19 || anim_case==21 || anim_case==23){++played;return 1;}
    if(anim_case==3){
        ++played;
        if(cmd->clips[2]) {
            if(cmd->restart_mask!=4 || cmd->once_mask!=5 || cmd->rates[0]!=2 ||
               cmd->rates[2]!=1 || strcmp(cmd->clips[0],"cod/animations/probe.hxa"))wrong=1;
        } else if(played>2) wrong=1;
        return 1;
    }
    if(anim_case==2){++played;return !strcmp(cmd->clips[0],"cod/animations/probe.hxa");}
    if(strcmp(cmd->clips[0],"cod/animations/probe.hxa") || cmd->rates[0]!=2 ||
       cmd->restart_mask!=1 || cmd->fade_seconds!=.125f)return 0;
    ++played;return 1;
}
static int remove_entity(hxSGEngine* eng,int id){(void)eng;if(anim_case==39 && id==701){++removed;return 1;}if(anim_case==12 && id>=104){++removed;return 1;}if(id!=(anim_case==7?101:100))return 0;++removed;return 1;}
static float position[3], rotation[3];
static void check(int ok,const char* label){
    if(!ok){fprintf(stderr,"FAIL %s (%s)\n",label,profile);++failures;}
}
static int read_file(hxSGEngine* eng,const char* path,unsigned char** out,unsigned int* size){
    const char* text=invalid_fixture?
        "main(){e=spawn(\"script_origin\",(0,0,0));e setOrigin(100);setcvar(\"fixture_complete\",1);}":
        "main(){e=spawn(\"script_origin\",(1,2,3));e setOrigin((10,20,30));"
        "e.angles=(0,90,0);p=e LocalToWorldCoords((2,3,4));"
        "if(abs(p[0]-7)<0.001 && abs(p[1]-22)<0.001 && abs(p[2]-34)<0.001)"
        "setcvar(\"fixture_complete\",1);}";
    if((anim_case==2 || anim_case==6) && !strcmp(path,"cod/animation_roots/probe")){
        const float samples[]={1,2,3,0,5,6,7,0};
        *size=sizeof(samples);*out=malloc(*size);if(!*out)return 0;
        memcpy(*out,samples,*size);return 1;
    }
    if(anim_case==2)text=
        "#using_animtree(\"fixture\");main(){e=spawn(\"script_origin\",(0,0,0));"
        "e useAnimTree(#animtree);e animScripted(\"note\",(10,20,30),(0,0,0),%probe);}";
    if(anim_case==11 && !strcmp(path,"xmodelparts/hat")){
        static const unsigned char parts[6 + 11 + 24]={
            14,0, 0,0, 1,0,
            't','a','g','_','h','e','l','m','e','t',0
        };
        *size=sizeof(parts);*out=malloc(*size);if(!*out)return 0;
        memcpy(*out,parts,*size);return 1;
    }
    if(anim_case==39)text=
        "#using_animtree(\"fixture\");"
        "in_ai(ent){arr=getaiarray();for(i=0;i<arr.size;i++)if(arr[i]==ent)return 1;return 0;}"
        "watch_body(){self waittillmatch(\"body_act\",\"open\");level.body_notes++;}"
        "watch_face(){self waittillmatch(\"animscript faceanim\",\"open\");level.face_notes++;}"
        "main(){"
        "level.body_notes=0;level.face_notes=0;"
        "for(i=0;i<300;i++){"
        "m=spawn(\"script_model\",(i,0,0));"
        "m setModel(\"xmodel/valid_model\");"
        "m attach(\"xmodel/head_prop\",\"bip01_head\");"
        "m useAnimTree(#animtree);"
        "if(i==0 || i==260 || i==299){m thread watch_body();m thread watch_face();}"
        "m setFlaggedAnimKnobRestart(\"body_act\",%probe,1,0.1,1);"
        "if(i==0 || i==260 || i==299)m setFlaggedAnimKnobRestart(\"animscript faceanim\",%probe,1,0.1,1);"
        "if(isAI(m) || isSentient(m) || isAlive(m) || isdefined(m.team) || in_ai(m))setcvar(\"wrong\",1);"
        "if(m getAttachSize()!=1 || m getAttachModelName(0)!=\"xmodel/head_prop\" || m getAttachTagName(0)!=\"bip01_head\")setcvar(\"wrong\",1);"
        "}"
        "f=spawn(\"script_model\",(0,10,0));"
        "f makeFakeAI();"
        "f attach(\"xmodel/head_prop\",\"bip01_head\");"
        "if(isAI(f) || isSentient(f) || isAlive(f) || isdefined(f.team) || in_ai(f) || f getAttachSize()!=1)setcvar(\"wrong\",1);"
        "r=spawn(\"script_model\",(0,20,0));"
        "r attach(\"xmodel/head_prop\",\"bip01_head\");"
        "if(r getAttachSize()!=1)setcvar(\"wrong\",1);"
        "r delete();"
        "r2=spawn(\"script_model\",(999,0,0));"
        "if(r2 getAttachSize()!=0)setcvar(\"wrong\",1);"
        "v=getent(\"veh_prop\",\"targetname\");"
        "v attach(\"xmodel/prop_wheel\",\"tag_wheel\");"
        "if(isAI(v) || isSentient(v) || isAlive(v) || isdefined(v.team) || in_ai(v) || v getAttachSize()!=1)setcvar(\"wrong\",1);"
        "a1=getent(\"real_ai_1\",\"targetname\");"
        "a2=getent(\"real_ai_2\",\"targetname\");"
        "a1 setGoalPos((200,0,0));"
        "a2 setGoalPos((200,50,0));"
        "arr=getaiarray();"
        "if(!isAI(a1) || !isSentient(a1) || !isAlive(a1) || a1.team!=\"allies\" || arr.size!=2)setcvar(\"wrong\",1);"
        "wait 0.6;"
        "if(level.body_notes==3 && level.face_notes==3)setcvar(\"fixture_complete\",1);}";
    if(anim_case==38)text=
        "#using_animtree(\"fixture\");"
        "in_ai(ent){arr=getaiarray();for(i=0;i<arr.size;i++)if(arr[i]==ent)return 1;return 0;}"
        "probe_step(tag,m){"
        "t=\"<undef>\";if(isdefined(m.team))t=m.team;"
        "println(\"GSC_AUDIT \",tag,\" ai=\",isAI(m),\" sent=\",isSentient(m),\" alive=\",isAlive(m),\" team=\",t,\" in_ai=\",in_ai(m));}"
        "main(){"
        "m=spawn(\"script_model\",(0,0,0));"
        "if(m getAttachSize()!=0)setcvar(\"wrong\",1);"
        "probe_step(\"S0_SPAWN\",m);"
        "m setModel(\"xmodel/valid_model\");"
        "probe_step(\"S1_SETMODEL\",m);"
        "m attach(\"xmodel/head_valid\");"
        "if(m getAttachSize()!=1 || m getAttachModelName(0)!=\"xmodel/head_valid\")setcvar(\"wrong\",1);"
        "probe_step(\"S2_ATTACH\",m);"
        "m useAnimTree(#animtree);"
        "m animScripted(\"single anim\",(0,0,0),(0,0,0),%probe);"
        "probe_step(\"S3_ANIMSCRIPTED\",m);}";
    if(anim_case==37)text=
        "main(){"
        "e_pre=spawn(\"script_origin\",(0,0,0));"
        "e_post=spawn(\"script_origin\",(0,0,0));"
        "e_pre notify(\"ev_multi\",\"same\",\"wrong\");"
        "e_pre notify(\"ev_num\",1);"
        "e_pre notify(\"ev_many\",1,2,3,4,5,6,7,8,9);"
        "e_pre thread w_multi_pre();"
        "e_pre thread w_num_pre();"
        "e_pre thread w_many_pre();"
        "e_post thread w_multi_post();"
        "e_post thread w_num_post();"
        "e_post notify(\"ev_multi\",\"same\",\"wrong\");"
        "e_post notify(\"ev_num\",1);}"
        "w_multi_pre(){self waittillmatch(\"ev_multi\",\"same\",\"right\");}"
        "w_num_pre(){self waittillmatch(\"ev_num\",1.0);}"
        "w_many_pre(){self waittillmatch(\"ev_many\",1,2,3,4,5,6,7,8,9);}"
        "w_multi_post(){self waittillmatch(\"ev_multi\",\"same\",\"right\");setcvar(\"wrong\",1);}"
        "w_num_post(){self waittillmatch(\"ev_num\",1.0);setcvar(\"fixture_complete\",1);}";
    if(anim_case==36)text=
        "main(){"
        "a_prog=getent(\"prog_guy\",\"targetname\");"
        "a_chg=getent(\"chg_guy\",\"targetname\");"
        "a_prog setGoalPos((200,0,0));"
        "a_chg setGoalPos((100,0,0));"
        "d=spawn(\"script_origin\",(0,0,0));"
        "level thread wait_resolve();"
        "level thread wait_endon();"
        "d thread wait_deleted();"
        "wait 0.4;"
        "level notify(\"resolve_now\");"
        "level notify(\"stop_it\");"
        "d delete();"
        "a_chg setGoalPos((300,0,0));}"
        "wait_resolve(){level waittill(\"resolve_now\");}"
        "wait_endon(){level endon(\"stop_it\");level waittill(\"never_ev\");}"
        "wait_deleted(){self waittill(\"never_ev\");}";
    if(anim_case==35)text=
        "#using_animtree(\"fixture\");"
        "main(){"
        "a0=getent(\"idle_guy\",\"targetname\");"
        "a1=getent(\"scripted_guy\",\"targetname\");"
        "a2=getent(\"blocked_guy\",\"targetname\");"
        "a1 setFlaggedAnimKnobRestart(\"body_act\",%probe,1,0.1,1);"
        "a2 setGoalPos((200,0,0));"
        "a0 notify(\"anim_ev\",\"stale_wrong\");"
        "a0 notify(\"typed_early\",1);"
        "level notify(\"early_go\");"
        "level notify(\"same_ms_early\");"
        "level thread same_ms_waiter();"
        "a1 thread mismatch_waiter();"
        "a2 thread ended_waiter();"
        "a0 thread late_waiters();"
        "wait 0.5;"
        "a1 notify(\"anim_ev\",\"bad_arg\");"
        "a2 notify(\"cancel_me\");}"
        "same_ms_waiter(){level waittill(\"same_ms_early\");}"
        "mismatch_waiter(){self waittillmatch(\"anim_ev\",\"want_ok\");}"
        "ended_waiter(){self endon(\"cancel_me\");self waittill(\"never_arrives\");}"
        "late_waiters(){wait 0.5;self thread late_match();self thread late_typed();level thread late_early();}"
        "late_match(){self waittillmatch(\"anim_ev\",\"expected\");}"
        "late_typed(){self waittillmatch(\"typed_early\",\"1\");}"
        "late_early(){level waittill(\"early_go\");}";
    if(anim_case==34)text=
        "#using_animtree(\"fixture\");"
        "main(){"
        "e=spawn(\"script_origin\",(0,0,0));"
        "level thread listen_real();"
        "e thread listen_mismatch();"
        "level notify(\"ghost_event\",\"payload\");"
        "level notify(\"real_event\");"
        "e notify(\"anim_ev\",\"wrong_note\");"
        "e clearAnim(%probe,0.1);"
        "e setFlaggedAnimKnobRestart(\"body_act\",%missing_clip_xyz,1,0.1,1);"
        "e setGoalNode(undefined);}"
        "listen_real(){level waittill(\"real_event\");}"
        "listen_mismatch(){self waittillmatch(\"anim_ev\",\"expected\");}";
    if(anim_case==33)text=
        "#using_animtree(\"fixture\");"
        "main(){"
        "a=getent(\"diag_soldier\",\"targetname\");"
        "a setGoalPos((200,0,0));"
        "a thread wait_anim();"
        "a thread wait_order();}"
        "wait_anim(){"
        "self endon(\"death\");"
        "self waittillmatch(\"body_act\",\"open\");}"
        "wait_order(){"
        "level waittill(\"start_advance\");}";
    if(anim_case==32)text=
        "#using_animtree(\"fixture\");"
        "main(){"
        "for(i=0;i<64;i++){"
        "e=spawn(\"script_origin\",(0,0,0));"
        "e setFlaggedAnimKnobRestart(\"body_act\",%probe_burst,1,0.1,1);"
        "}"
        "setcvar(\"fixture_complete\",1);"
        "ov=spawn(\"script_origin\",(0,0,0));"
        "ov setFlaggedAnimKnobRestart(\"body_act\",%probe,1,0.1,1);"
        "setcvar(\"wrong\",1);}";
    if(anim_case==31)text=
        "#using_animtree(\"fixture\");"
        "main(){"
        "level.body_open=0;level.face_open=0;level.multi_steps=0;level.reenter_open=0;"
        "ents=[];"
        "for(i=0;i<128;i++){"
        "e=spawn(\"script_origin\",(0,0,0));"
        "ents[i]=e;"
        "e thread watch_body(i);"
        "e thread watch_face();"
        "e setFlaggedAnimKnobRestart(\"body_act\",%probe,1,0.1,1);"
        "e setFlaggedAnimKnobRestart(\"animscript faceanim\",%probe,1,0.1,1);"
        "}"
        "ents[0] stopUseAnimTree();"
        "ents[1] setAnimKnobRestart(%probe,1,0.1,1);"
        "ents[2] setFlaggedAnimKnobRestart(\"body_act\",%probe_multi,1,0.1,1);"
        "ents[3] setFlaggedAnimKnobRestart(\"body_act\",%probe_multi,1,0.1,1);}"
        "watch_body(idx){"
        "if(idx==2 || idx==3){"
        "self waittillmatch(\"body_act\",\"step1\");"
        "level.multi_steps++;"
        "if(idx==2){"
        "for(k=0;k<60;k++){"
        "x=spawn(\"script_origin\",(0,0,0));"
        "x thread watch_reenter();"
        "x setFlaggedAnimKnobRestart(\"body_act\",%probe_multi,1,0.1,1);"
        "x setFlaggedAnimKnobRestart(\"animscript faceanim\",%probe_multi,1,0.1,1);"
        "}}"
        "self waittillmatch(\"body_act\",\"step2\");"
        "level.multi_steps++;"
        "}"
        "self waittillmatch(\"body_act\",\"open\");"
        "level.body_open++;"
        "check_done();}"
        "watch_face(){"
        "self waittillmatch(\"animscript faceanim\",\"open\");"
        "level.face_open++;"
        "check_done();}"
        "watch_reenter(){"
        "self waittillmatch(\"body_act\",\"open\");"
        "level.reenter_open++;"
        "check_done();}"
        "check_done(){"
        "if(level.body_open==126 && level.face_open==127 && level.multi_steps==4 && level.reenter_open==60)"
        "setcvar(\"fixture_complete\",1);}";
    if(anim_case==30)text=
        "main(){"
        "a1=getent(\"beal\",\"targetname\");"
        "a2=getent(\"thorne\",\"targetname\");"
        "a3=getent(\"watson\",\"targetname\");"
        "if(a1.script_namenumber!=\"1\" || a2.script_namenumber!=\"2\" || a3.script_namenumber!=\"3\")return;"
        "a1 thread shield();a2 thread shield();a3 thread shield();"
        "a1 notify(\"stop magic bullet shield\");"
        "a2 notify(\"stop magic bullet shield\");"
        "a3 notify(\"stop magic bullet shield\");"
        "level.player.origin=(111,222,333);"
        "level.player.angles=(10,90,0);"
        "m=spawn(\"script_model\",(0,0,0));"
        "m setModel(\"xmodel/missing_cut_head\");"
        "m setModel(\"xmodel/valid_model\");"
        "fx=loadfx(\"fx/tagged/stukka_boom1.efx \");"
        "playfx(fx,(0,0,0));"
        "setcvar(\"fixture_complete\",1);}"
        "shield(){self endon(\"stop magic bullet shield\");self waittill(\"never\");}";
    if(anim_case==29)text=
        "main(){"
        "f=getent(\"foley\",\"targetname\");"
        "f setModel(\"xmodel/character_foley\");"
        "f attach(\"xmodel/head_foley\");"
        "eye=f getEye();"
        "if(abs(eye[0]-10)<0.01 && abs(eye[1]-20)<0.01 && abs(eye[2]-62)<0.01)"
        "setcvar(\"fixture_complete\",1);}";
    if(anim_case==27)text=
        "main(){"
        "v=getent(\"veh0\",\"targetname\");"
        "vn0=getvehiclenode(\"vn0\",\"targetname\");"
        "vn1=getvehiclenode(\"vn1\",\"targetname\");"
        "vn_detour=getvehiclenode(\"vn_detour\",\"targetname\");"
        "tr=getent(\"vtrig\",\"targetname\");"
        "tr thread on_vtrig(v);"
        "v thread on_reach(vn_detour);"
        "v attachPath(vn0);v setSwitchNode(vn1,vn_detour);v startPath();}"
        "on_vtrig(v){self waittill(\"trigger\",who);if(who==v)level.vtrig_ok=1;}"
        "on_reach(detour){for(;;){self waittill(\"reached_node\",n);"
        "if(n==detour && isdefined(level.vtrig_ok)){setcvar(\"fixture_complete\",1);return;}}}";
    if(anim_case==26 || anim_case==28)text=
        "main(){"
        "ai=getent(\"chain_ai\",\"targetname\");"
        "ai setGoalEntity(level.player);}";
    if(anim_case==25)text=
        "main(){"
        "s0=getent(\"sp_miss\",\"targetname\");"
        "s1=getent(\"sp_zero\",\"targetname\");"
        "if(s0.count!=1 || s1.count!=0)return;"
        "n=0;while(s0.count>0){ent=s0 doSpawn();if(isdefined(ent))n++;}"
        "if(n!=1 || s0.count!=0 || isdefined(s0 doSpawn()))return;"
        "spawners=[];spawners[0]=s0;spawners[1]=s1;"
        "for(i=0;i<spawners.size;i++)newspawners[spawners[i].script_hillgroup]=[];"
        "for(i=0;i<spawners.size;i++)newspawners[spawners[i].script_hillgroup][newspawners[spawners[i].script_hillgroup].size]=spawners[i];"
        "found=0;for(i=0;i<newspawners.size;i++)found+=newspawners[i].size;"
        "if(found==2)setcvar(\"fixture_complete\",1);}";
    if(anim_case==24)text=
        "main(){"
        "ai1=getent(\"ai_one\",\"targetname\");"
        "ai2=getent(\"ai_two\",\"targetname\");"
        "if(level.typed!=1 || ai1.type_ok!=1 || ai2.type_ok!=1)return;"
        "if(!isdefined(ai1.anim_StopCowering) || !isdefined(ai2.anim_StopCowering))return;"
        "if(ai1.anim_gunHand!=\"right\" || ai2.anim_gunHand!=\"right\")return;"
        "ai1 [[ai1.anim_StopCowering]]();ai2 [[ai2.anim_StopCowering]]();"
        "if(ai1.cower_called!=1 || ai2.cower_called!=1)return;"
        "s=spawnstruct();if(isAlive(s))return;"
        "e=spawn(\"script_origin\",(0,0,0));e delete();"
        "if(isAlive(e) || isdefined(e))return;"
        "setcvar(\"fixture_complete\",1);}";
    if(anim_case==23)text=
        "#using_animtree(\"fixture\");main(){"
        "tr=spawn(\"trigger_radius\",(0,0,0),4,128,64);"
        "if(tr.spawnflags!=4 || tr.radius!=128 || tr.height!=64)return;"
        "fx=playLoopedFX(1,.5,(10,20,30),256);"
        "if(!isdefined(fx))return;"
        "e=spawn(\"script_origin\",(0,0,0));"
        "e setSoundBlend(\"a\",\"b\",.5);"
        "e setAimAnims(%probe,%probe,%probe);"
        "e setLookAtAnimNodes(%probe,%probe,%probe);e setLookAtYawLimits(45,60,180);"
        "e setLookAt((100,0,0),1);e setProneAnimNodes(-45,45,%probe,%probe,%probe);"
        "e aimAtPos((0,100,0));"
        "e dropWeapon(\"mp40\",\"tag_weapon_right\",(50,0,100));"
        "e thread on_dmg();e doDamage(25,(0,100,0));"
        "e animScripted(\"as\",(0,0,0),(0,0,0),%probe,\"deathplant\");"
        "missionSuccess(\"burnville\",1);}"
        "on_dmg(){self waittill(\"damage\",amt,atk,dir,pos);"
        "if(amt==25 && pos[1]==100)setcvar(\"fixture_complete\",1);}";
    if(anim_case==22)text=
        "main(){e=spawn(\"script_origin\",(0,0,0));"
        "precacheShellShock(\"default\");earthquake(.4,1.5,(0,0,0),512);"
        "level.player viewKick(64,(10,0,0));"
        "e pushPlayer(1);e enableLinkto();"
        "level.player allowLeanLeft(0);level.player allowLeanRight(1);"
        "setcvar(\"fixture_complete\",1);}";
    if(anim_case==21)text=
        "#using_animtree(\"fixture\");main(){e=spawn(\"script_origin\",(0,0,0));"
        "e setGoalPos((60,0,0));"
        "e beginPrediction();e predictAnim(%probe);e predictOriginAndAngles();"
        "d=e isDeflected();ht=e getHitEntType();hy=e getHitYaw();gt=e getGroundEntType();"
        "e endPrediction();ca=e canAttackEnemyNode();e pickUpGrenade();"
        "e lerpPosition((10,20,30),(0,90,0));e launch((0,0,100));"
        "e startScriptedAnim(\"sn\",(10,20,30),(0,90,0),%probe,\"normal\",.2);"
        "if(d==0 && ht==\"none\" && gt==\"world\" && ca==1)setcvar(\"fixture_complete\",1);}";
    if(anim_case==20)text=
        "main(){e=spawn(\"script_origin\",(0,0,0));t=spawn(\"script_origin\",(200,0,0));"
        "if(e.script_exploder!=7 || e.script_vehiclegroup!=2 || e.script_startingposition!=3)return;"
        "if(e.script_firefxdelay<.49 || e.script_firefxdelay>.51)return;"
        "t setTurretAccuracy(.5);t setTurretTargetEnt(e);"
        "if(!isdefined(t getTurretTarget()))return;"
        "t fireTurret();if(!(t isFiringTurret()))return;"
        "t clearTurretTarget();if(isdefined(t getTurretTarget()))return;"
        "e setSpeed(20,5);e setWaitSpeed(20);e resumeSpeed(5);"
        "e makeVehicleUsable();e freeVehicle();level.player playerLinkTo(e,\"tag_player\");"
        "setcvar(\"fixture_complete\",1);}";
    if(anim_case==19)text=
        "#using_animtree(\"fixture\");main(){e=spawn(\"script_origin\",(0,0,0));"
        "t=spawn(\"script_origin\",(200,0,0));"
        "e setSpawnerTeam(\"allies\");e traverseMode(\"nogravity\");e traverseMode(\"noclip\");"
        "e setGoalPos((50,60,70));pos=e getNegotiationEndPos();"
        "e setTurretAnim(%probe);gt0=e getTurret();"
        "e setAnimKnobRestart(%probe,1,.1,1);e setFlaggedAnimRestart(\"note\",%probe,1,.1,1);"
        "e stopUseAnimTree();"
        "if(e.team==\"allies\" && !isdefined(gt0) && pos[0]==50 && pos[1]==60)setcvar(\"fixture_complete\",1);}";
    if(anim_case==18)text=
        "#using_animtree(\"fixture\");main(){e=spawn(\"script_origin\",(0,0,0));"
        "e setGoalPos((60,0,0));"
        "e orientMode(\"face enemy\");e orientMode(\"face motion\");"
        "e orientMode(\"face angle\",90);e orientMode(\"face point\",(100,100,0));"
        "e enterProne(1);e updateProne(%probe,%probe,1,.1,1);"
        "level.player setNormalHealth(.5);ph=level.player getNormalHealth();"
        "e setNormalHealth(.25);eh=e getNormalHealth();"
        "if(ph>.49 && ph<.51 && eh>.24 && eh<.26)setcvar(\"fixture_complete\",1);}";
    if(anim_case==17)text=
        "main(){v=(4912,-3695,-64);println(\"H A: \" + v);println(v + \" end\");"
        "println(\"direct \",v);}";
    if(anim_case==16)text=
        "main(){e=spawn(\"script_origin\",(0,0,0));t=spawn(\"script_origin\",(200,0,0));"
        "e useTurret(t);setcvar(\"fixture_complete\",1);}";
    if(anim_case==15)text=
        "main(){e=spawn(\"script_origin\",(0,0,0));n=spawn(\"script_origin\",(200,0,0));"
        "e allowedStances(\"crouch\");e setGoalNode(n);"
        "if((e getStance())==\"crouch\" && !(e isStanceAllowed(\"stand\")))setcvar(\"fixture_complete\",1);}";
    if(anim_case==14)text=
        "main(){p=level.player;w=p getCurrentWeapon();"
        "a=p getFractionMaxAmmo(w);b=p getFractionMaxAmmo(w);"
        "if(a>0 && a==b)setcvar(\"fixture_complete\",1);}";
    if(anim_case==13)text=
        "main(){e=spawn(\"script_origin\",(0,0,0));"
        "setCullDist(7200);cinematic(\"cod_end.roq\");"
        "level.player setReverb(\"stoneroom\",.7,3);"
        "level.player setVelocity((-400,0,100));"
        "e lockLightVis();setcvar(\"fixture_complete\",1);}";
    if(anim_case==12)text=
        "#using_animtree(\"fixture\");main(){e=spawn(\"script_origin\",(0,0,0));"
        "t=spawn(\"script_origin\",(200,0,0));e.enemy=t;"
        "e setAnimKnob(%probe,1,.1,1);"
        "if(abs(e getAnimTime(%probe))>.01)return;"
        "e cantAttackFromCover();e interruptPoint();"
        "if(e isSuppressed())return;e.health=100;e doDamage(10,e);"
        "if(!(e isSuppressed()))return;"
        "e setAimAnims(%probe,%probe,%probe);"
        "at=e aimAtPos((0,100,0));if(abs(at-.5)>.01)return;"
        "e setLookAtAnimNodes(%probe,%probe,%probe);"
        "e setLookAtYawLimits(45,90,.2);e setLookAt((100,0,0),180);e stopLookAt(100);"
        "e setProneAnimNodes(-45,45,%probe,%probe,%probe);"
        "e dropWeapon(\"mp40\",\"right\",(10,0,20));"
        "e disableGrenadeBounce();e enableGrenadeTouchDamage();"
        "v=e checkGrenadeThrow((0,0,40),\"min energy\");if(!isdefined(v))return;"
        "g=e throwGrenade();if(!isdefined(g))return;"
        "e magicGrenadeManual((0,0,40),(100,0,100),.5);"
        "wait 1;if(abs((e getAnimTime(%probe))-.5)<.05)setcvar(\"fixture_complete\",1);}";
    if(anim_case==11)text=
        "main(){e=spawn(\"script_origin\",(0,0,0));"
        "if(getPartName(\"xmodel/hat\",0)!=\"tag_helmet\" || isdefined(getPartName(\"xmodel/hat\",1)))return;"
        "bulletTracer((0,0,0),(100,0,0));"
        "e allowStand(false);if((e isStanceAllowed(\"stand\")) || !(e isStanceAllowed(\"crouch\")))return;"
        "e allowCrouch(false);e allowProne(true);"
        "if((e isStanceAllowed(\"crouch\")) || !(e isStanceAllowed(\"prone\")))return;"
        "e setAutoPickup(false);"
        "if(isdefined(e getVehicleOwner()) || !(e isTurretReady()))return;"
        "e thread on_trig();e useBy(e);if((e getVehicleOwner())!=e)return;"
        "e makeFakeAI();"
        "if((e getWheelSurface(\"left\"))!=\"metal\" || (e getWheelSurface(\"right\"))!=\"none\")return;}"
        "on_trig(){self waittill(\"trigger\",u);if(u==self)setcvar(\"fixture_complete\",1);}";
    if(anim_case==10)text=
        "main(){e=spawn(\"script_origin\",(0,0,0));e setGoalPos((100,0,0));"
        "e animMode(\"angle deltas\");e animMode(\"nogravity\");e animMode(\"none\");e animMode(\"nophysics\");"
        "e melee();e animCustom(::cb);}"
        "cb(){setcvar(\"fixture_complete\",1);}";
    if(anim_case==9)text=
        "main(){e=spawn(\"script_origin\",(0,0,0));e setGoalPos((100,0,0));"
        "e trackScriptState(\"walk\",\"test\");e dumpHistory();"
        "if(!(e mayMoveToPoint((80,0,0))))return;"
        "e disconnectPaths();e disconnectPaths();"
        "if(e mayMoveToPoint((80,0,0)))return;"
        "if(!(e mayMoveToPoint((0,80,0))))return;"
        "e connectPaths();if(!(e mayMoveToPoint((80,0,0))))return;"
        "setcvar(\"fixture_complete\",1);}";
    if(anim_case==8)text=
        "main(){e=spawn(\"script_origin\",(0,0,0));e setGoalPos((100,0,0));"
        "e allowedStances(\"crouch\",\"prone\");"
        "if((e isStanceAllowed(\"stand\")) || !(e isStanceAllowed(\"prone\")))return;"
        "if((e getStance())!=\"crouch\")return;"
        "if(!(e checkProne((0,0,0),0,false)) || e checkProne((0,0,0),180,true))return;"
        "e.accuracy=1;e shoot();e shoot(0);e shoot(1,(150,0,30));e shoot(1,(300,0,30));"
        "setcvar(\"fixture_complete\",1);}";
    if(anim_case==7)text=
        "main(){e=spawn(\"script_origin\",(0,0,0));"
        "t=spawnTurret(\"misc_turret\",(11,22,33),\"fixture_gun\");"
        "if(t.weaponinfo!=\"fixture_gun\" || isdefined(t getTurretTarget()))return;"
        "t makeTurretUnusable();t setTurretTeam(\"allies\");"
        "t setTargetEntity(e);if((t getTurretTarget())!=e)return;"
        "t clearTargetEntity();if(isdefined(t getTurretTarget()))return;"
        "drawCompassFriendlies(false);e addVehicleToCompass();e addVehicleToCompass();"
        "drawCompassFriendlies(true);t delete();setcvar(\"fixture_complete\",1);}";
    if(anim_case==6)text=
        "#using_animtree(\"fixture\");main(){e=spawn(\"script_origin\",(0,0,0));"
        "e setGoalPos((0,100,0));e.health=80;e.maxhealth=120;e doDamage(20,e);"
        "if(e.health!=60 || abs((e getNormalHealth())-.5)>.001)return;"
        "if(abs((e approxPathDist())-100)>.001 || abs((e getMotionAngle())-90)>.01)return;"
        "if(isdefined(e getStandingNode()) || isdefined(e getClosestEnemySqDist()))return;"
        "if(!(e mayMoveToPoint((0,80,0))) || (e mayMoveToPoint((0,0,500))))return;"
        "eye=e getEye();if(eye[2]!=50 || !(e canSee(e)))return;"
        "if(!(e canShoot((100,0,0),(1,2,3))) || e canShoot((200,0,0),(1,2,3)))return;"
        "delta=getMoveDelta(%probe,.25,.75);if(delta[0]!=2 || delta[1]!=2 || delta[2]!=2)return;"
        "if((e getSpeedMPH())!=0)return;e stopEngineSound();setcvar(\"fixture_complete\",1);}";
    if(anim_case==5)text=
        "main(){e=spawn(\"script_origin\",(0,0,0));"
        "if(e isInCriticalSection())return;e enterCriticalSection(\"pose\");"
        "if(!(e isInCriticalSection()))return;e leaveCriticalSection();"
        "if(e isInCriticalSection())return;level.n=0;thread duplicate(3,5,3,7);"
        "if(level.n==15 && !isdefined(getEntByNum(-1)))setcvar(\"fixture_complete\",1);}"
        "duplicate(a,b,a,d){level.n=a+b+d;}";
    if(anim_case==4)text=
        "#using_animtree(\"fixture\");main(){e=spawn(\"script_origin\",(0,0,0));"
        "e setGoalPos((60,0,0));e enterProne(1);"
        "if(e getStance()!=\"prone\")setcvar(\"wrong\",1);"
        "e orientMode(\"face default\");e exitProne(1);e updateProne(%probe,%probe,1,.1,1);"
        "if(e getStance()==\"stand\")setcvar(\"fixture_complete\",1);"
        "e waittill(\"goal\");setcvar(\"wrong\",1);}";
    if(anim_case==3)text=
        "#using_animtree(\"fixture\");main(){e=spawn(\"script_origin\",(0,0,0));"
        "e setGoalPos((100,0,0));e thread bodyNote();e thread faceNote();"
        "e setFlaggedAnimKnobRestart(\"body_action\",%probe,1,.125,2);"
        "e setFlaggedAnimKnobRestart(\"animscript faceanim\",%probe,1,.1,1);}"
        "bodyNote(){self waittillmatch(\"body_action\",\"open\");setcvar(\"fixture_complete\",1);}"
        "faceNote(){self waittillmatch(\"animscript faceanim\",\"open\");setcvar(\"fixture_complete\",2);}";
    if(anim_case==1)text=
        "#using_animtree(\"fixture\");main(){e=spawn(\"script_origin\",(0,0,0));"
        "e thread good();e thread bad();e thread stale();"
        "e setFlaggedAnimKnobRestart(\"old\",%probe,1,.125,2);"
        "e setFlaggedAnimKnobAllRestart(\"note\",%probe,%body,1,.125,2);"
        "wait 1;e delete();}"
        "good(){self waittillmatch(\"note\",\"open\");setcvar(\"fixture_complete\",1);}"
        "bad(){self waittillmatch(\"note\",\"closed\");setcvar(\"wrong\",1);}"
        "stale(){self waittillmatch(\"old\",\"open\");setcvar(\"wrong\",1);}";
    (void)eng;
    if(anim_case==24 && strstr(path,"aitype/ally_airborne_garand.gsc")){
        const char* ai="precache(){level.typed=1;}main(){self.type_ok=1;}";
        *size=(unsigned int)strlen(ai);*out=malloc(*size);if(!*out)return 0;
        memcpy(*out,ai,*size);return 1;
    }
    if(anim_case==24 && (!strcmp(path,"rawgsc/animscripts/init.gsc") || !strcmp(path,"animscripts/init.gsc"))){
        const char* init_txt=
            "main(){if(!isdefined(anim.NotFirstTime))anim.NotFirstTime=1;"
            "self.anim_pose=\"stand\";self.anim_gunHand=\"right\";"
            "self.anim_StopCowering=::DoNothing;}"
            "DoNothing(){self.cower_called=1;}";
        *size=(unsigned int)strlen(init_txt);*out=malloc(*size);if(!*out)return 0;
        memcpy(*out,init_txt,*size);return 1;
    }
    if(anim_case==30 && !strcmp(path,"fx/tagged/stukka_boom1.efx")){
        const char* efx="Particle\n{\n  count 2\n  life 500\n  shaders [ \"gfx/effects/smoke\" ]\n}\n";
        *size=(unsigned int)strlen(efx);*out=malloc(*size);if(!*out)return 0;
        memcpy(*out,efx,*size);return 1;
    }
    if(anim_case==30 && !strcmp(path,"xmodel/valid_model")){
        const char* stub="OK";
        *size=2;*out=malloc(2);if(!*out)return 0;
        memcpy(*out,stub,2);return 1;
    }
    if(strcmp(path,"rawgsc/maps/endpoint_fixture.gsc"))return 0;
    *size=(unsigned int)strlen(text);*out=malloc(*size);if(!*out)return 0;
    memcpy(*out,text,*size);return 1;
}
static void release(hxSGEngine* eng,unsigned char* data){(void)eng;free(data);}
static int diag_summary_ok, diag_actor_ok, diag_match_ok, diag_level_ok;
static int diag2_ghost_ok, diag2_real_ok, diag2_mismatch_ok, diag2_stub_ok, diag2_missing_ok, diag2_goal_ok;
static int d35_sum_ok, d35_idle_ok, d35_scr_ok, d35_noroute_ok, d35_early_ok, d35_same_ms_ok, d35_mis_ok, d35_ended_ok;
static int d35_false_mis, d35_false_early, d35_false_type_early, d35_stale_nolistener_ok;
static int d36_once_ok, d36_fc_ok, d36_notp_ok, d36_dmg_rej_ok, d36_dmg_fire_ok, d36_delta_ok, d36_snap_cnt;
static int d37_multi_nolist, d37_multi_false_early, d37_multi_post_mis, d37_num_pre_early, d37_num_post_deliv, d37_many_uncertain;
static int d37_spawned;
static int d38_s0_ok, d38_s1_ok, d38_s2_ok, d38_s3_ok, d38_actor_slot_polluted;
static float d36_prog_pos[3], d36_chg_pos[3];
static const char* cvar(hxSGEngine* eng,const char* name){
    (void)eng;
    if(anim_case==33 && !strcmp(name,"g_gsc_diag_dump_frame"))return "3";
    if(anim_case==36 && !strcmp(name,"g_gsc_diag_dump_times"))return "200,800";
    return !strcmp(name,"g_gsc_runtime")?profile:"";
}
static void set_cvar(hxSGEngine* eng,const char* name,const char* value){
    (void)eng;if(!strcmp(name,"g_gsc_errors"))errors=atoi(value);
    if(!strcmp(name,"wrong"))wrong=1;
    if(!strcmp(name,"g_gsc_threads") && anim_case==1 && removed)check(!atoi(value),"deleted receiver has no waiters");
    if(!strcmp(name,"fixture_complete"))complete=atoi(value);
    if(!strcmp(name,"r_cullDist"))snprintf(cull_dist_cvar,sizeof(cull_dist_cvar),"%s",value);
}
static int missing_model_warn, valid_model_set, pstate_origin_ok, pstate_angles_ok;
static int p30_player_state(hxSGEngine* eng,int client,const hxSGPlayerState* in,hxSGPlayerState* out){
    (void)eng;(void)out;
    if(client!=0 || !in)return 0;
    if((in->mask & HX_PLAYER_ORIGIN) && fabsf(in->origin[0]-111.f)<.01f && fabsf(in->origin[1]-222.f)<.01f && fabsf(in->origin[2]-333.f)<.01f)
        pstate_origin_ok=1;
    if((in->mask & HX_PLAYER_ANGLES) && fabsf(in->angles[0]-10.f)<.01f && fabsf(in->angles[1]-90.f)<.01f)
        pstate_angles_ok=1;
    return 1;
}
static int history_lines, vector_lines;
static void log_message(hxSGEngine* eng,const char* text){
    (void)eng;
    if(anim_case==39 && text){
        if(strstr(text,"GSC_DIAG SUMMARY") && strstr(text,"actors=2(") && strstr(text,"ent_states=304(") && strstr(text,"fake_ai=1)"))d39_sum_ok=1;
        if(strstr(text,"GSC_DIAG ACTOR") && (strstr(text,"host_cls=script_model") || strstr(text,"host_cls=script_vehicle")))d39_non_ai_actor_found=1;
    }
    if(anim_case==38 && text){
        if(strstr(text,"GSC_AUDIT S0_SPAWN ai=0 sent=0 alive=0 team=<undef> in_ai=0"))d38_s0_ok=1;
        if(strstr(text,"GSC_AUDIT S1_SETMODEL ai=0 sent=0 alive=0 team=<undef> in_ai=0"))d38_s1_ok=1;
        if(strstr(text,"GSC_AUDIT S2_ATTACH ai=0 sent=0 alive=0 team=<undef> in_ai=0"))d38_s2_ok=1;
        if(strstr(text,"GSC_AUDIT S3_ANIMSCRIPTED ai=0 sent=0 alive=0 team=<undef> in_ai=0"))d38_s3_ok=1;
        if(strstr(text,"GSC_DIAG ACTOR ent=290"))d38_actor_slot_polluted=1;
    }
    if(anim_case==37 && text){
        if(strstr(text,"GSC_DIAG MISSED_NOTIFY") && strstr(text,"ent=280") && strstr(text,"ev=ev_multi(same)") && strstr(text,"kind=NO_LISTENER"))d37_multi_nolist=1;
        if(strstr(text,"GSC_DIAG MISSED_NOTIFY") && strstr(text,"ent=280") && strstr(text,"ev=ev_multi") && strstr(text,"TOO_EARLY"))d37_multi_false_early=1;
        if(strstr(text,"GSC_DIAG UNSATISFIED_WAIT") && strstr(text,"wait=ev_multi@280") && strstr(text,"TOO_EARLY"))d37_multi_false_early=1;
        if(strstr(text,"GSC_DIAG UNSATISFIED_WAIT") && strstr(text,"wait=ev_multi[match=same]@281") && strstr(text,"reason=MISMATCHED_ARG"))d37_multi_post_mis=1;
        if(strstr(text,"GSC_DIAG MISSED_NOTIFY") && strstr(text,"ent=280") && strstr(text,"ev=ev_num(1)") && strstr(text,"kind=TOO_EARLY "))d37_num_pre_early|=1;
        if(strstr(text,"GSC_DIAG UNSATISFIED_WAIT") && strstr(text,"wait=ev_num@280") && strstr(text,"reason=TOO_EARLY_NOTIFY"))d37_num_pre_early|=2;
        if(strstr(text,"GSC_DIAG NOTIFY") && strstr(text,"ent=281") && strstr(text,"ev=ev_num(1)") && strstr(text,"kind=DELIVERED woken=1"))d37_num_post_deliv=1;
        if(strstr(text,"GSC_DIAG UNSATISFIED_WAIT") && strstr(text,"wait=ev_many@280") && strstr(text,"reason=TOO_EARLY_UNCERTAIN"))d37_many_uncertain=1;
    }
    if(anim_case==36 && text){
        if(strstr(text,"GSC_DIAG SUMMARY"))++d36_snap_cnt;
        if(strstr(text,"GSC_DIAG DELTA from=200ms to=800ms dt=600ms") &&
           strstr(text,"goals_changed=1 goals_progressed=1 goals_regressed=0") &&
           strstr(text,"waits_woken=1 waits_ended=1 waits_other_gone=1"))d36_delta_ok=1;
        if(strstr(text,"GSC_DIAG TRIGGER ent=270") && strstr(text,"fires=1 last_act=player#0") && strstr(text,"last_rej=ALREADY_FIRED"))d36_once_ok=1;
        if(strstr(text,"GSC_DIAG TRIGGER ent=271") && strstr(text,"cls=trigger_friendlychain") && strstr(text,"last_act=player#0"))d36_fc_ok=1;
        if(strstr(text,"GSC_DIAG TRIGGER ent=272") && strstr(text,"fires=0") && strstr(text,"last_rej=NOTPLAYER_MASK"))d36_notp_ok=1;
        if(strstr(text,"GSC_DIAG TRIGGER ent=273") && strstr(text,"fires=0") && strstr(text,"rejects=1 last_rej=SPAWNFLAGS_MASK"))d36_dmg_rej_ok=1;
        if(strstr(text,"GSC_DIAG TRIGGER ent=273") && strstr(text,"fires=1 last_act=player#0"))d36_dmg_fire_ok=1;
    }
    if(anim_case==35 && text){
        if(strstr(text,"GSC_DIAG SUMMARY") && strstr(text,"actors=3(goal=1,stalled=1,scripted=1)"))d35_sum_ok=1;
        if(strstr(text,"GSC_DIAG ACTOR ent=260") && strstr(text,"state=IDLE_INTENTIONAL"))d35_idle_ok=1;
        if(strstr(text,"GSC_DIAG ACTOR ent=261") && strstr(text,"state=SCRIPTED_ANIM"))d35_scr_ok=1;
        if(strstr(text,"GSC_DIAG ACTOR ent=262") && strstr(text,"state=NO_ROUTE_FOUND"))d35_noroute_ok=1;
        if(strstr(text,"GSC_DIAG UNSATISFIED_WAIT") && strstr(text,"wait=early_go@level") && strstr(text,"reason=TOO_EARLY_NOTIFY(at=0ms)"))d35_early_ok=1;
        if(strstr(text,"GSC_DIAG UNSATISFIED_WAIT") && strstr(text,"wait=same_ms_early@level") && strstr(text,"reason=TOO_EARLY_NOTIFY(at=0ms)"))d35_same_ms_ok=1;
        if(strstr(text,"GSC_DIAG UNSATISFIED_WAIT") && strstr(text,"wait=anim_ev[match=want_ok]@261") && strstr(text,"reason=MISMATCHED_ARG(got=bad_arg,cnt=1)"))d35_mis_ok=1;
        if(strstr(text,"GSC_DIAG NOTIFY") && strstr(text,"ev=cancel_me") && strstr(text,"kind=ENDED_THREAD") && strstr(text,"ended=1"))d35_ended_ok=1;
        if(strstr(text,"GSC_DIAG MISSED_NOTIFY") && strstr(text,"ev=anim_ev(stale_wrong)") && strstr(text,"kind=NO_LISTENER"))d35_stale_nolistener_ok=1;
        if(strstr(text,"GSC_DIAG UNSATISFIED_WAIT") && strstr(text,"wait=anim_ev[match=expected]@260") && strstr(text,"MISMATCHED_ARG"))d35_false_mis=1;
        if(strstr(text,"GSC_DIAG UNSATISFIED_WAIT") && strstr(text,"wait=anim_ev[match=expected]@260") && strstr(text,"TOO_EARLY_NOTIFY"))d35_false_early=1;
        if(strstr(text,"GSC_DIAG MISSED_NOTIFY") && strstr(text,"ev=anim_ev(stale_wrong)") && strstr(text,"kind=TOO_EARLY"))d35_false_early=1;
        if(strstr(text,"GSC_DIAG UNSATISFIED_WAIT") && strstr(text,"wait=typed_early") && strstr(text,"TOO_EARLY_NOTIFY"))d35_false_type_early=1;
        if(strstr(text,"GSC_DIAG MISSED_NOTIFY") && strstr(text,"ev=typed_early(1)") && strstr(text,"kind=TOO_EARLY"))d35_false_type_early=1;
    }
    if(anim_case==34 && text){
        if(strstr(text,"GSC_DIAG MISSED_NOTIFY") && strstr(text,"ev=ghost_event(payload)") && strstr(text,"woken=0 ended=0"))diag2_ghost_ok=1;
        if(strstr(text,"GSC_DIAG NOTIFY") && strstr(text,"ev=real_event") && strstr(text,"woken=1"))diag2_real_ok=1;
        if(strstr(text,"GSC_DIAG UNSATISFIED_WAIT") && strstr(text,"wait=anim_ev[match=expected]@100") && strstr(text,"reason=MISMATCHED_ARG"))diag2_mismatch_ok=1;
        if(strstr(text,"GSC_DIAG NOOP") && strstr(text,"native=clearanim") && strstr(text,"reason=STUB count=1"))diag2_stub_ok=1;
        if(strstr(text,"GSC_DIAG NOOP") && strstr(text,"native=setflaggedanim*") && strstr(text,"reason=MISSING_CLIP count=1"))diag2_missing_ok=1;
        if(strstr(text,"GSC_DIAG NOOP") && strstr(text,"native=setgoalnode") && strstr(text,"reason=UNRESOLVED_TARGET count=1"))diag2_goal_ok=1;
    }
    if(anim_case==33 && text){
        if(strstr(text,"GSC_DIAG SUMMARY") && strstr(text,"stuck1s=2") && strstr(text,"actors=1(goal=1"))diag_summary_ok=1;
        if(strstr(text,"GSC_DIAG ACTOR ent=250") && strstr(text,"tn=diag_soldier") && strstr(text,"goal=1("))diag_actor_ok=1;
        if(strstr(text,"GSC_DIAG THREAD") && strstr(text,"wait=body_act[match=open]@250") && strstr(text,"endon=[death]") && strstr(text,"age=1200ms"))diag_match_ok=1;
        if(strstr(text,"GSC_DIAG THREAD") && strstr(text,"wait=start_advance@level") && strstr(text,"age=1200ms"))diag_level_ok=1;
    }
    if(anim_case==30 && strstr(text,"setModel missing model"))missing_model_warn=1;
    if(anim_case==17){
        if(!strcmp(text,"H A: (4912, -3695, -64)"))vector_lines|=1;
        if(!strcmp(text,"(4912, -3695, -64) end"))vector_lines|=2;
        if(!strcmp(text,"direct (4912, -3695, -64)"))vector_lines|=4;
    }
    if(strstr(text,"AIHISTORY") && strstr(text,"[100] walk (test)"))++history_lines;
    if(strstr(text,"GSC"))puts(text);
}
static float phase3_actor_pos[3];
static float phase4_veh_pos[3];
static int monsterclip_mask_seen;
static int foley_body_set, foley_head_attached;
static int foley_set_model(hxSGEngine* eng,int id,const char* model){
    (void)eng;
    if(anim_case==29 && id==332 && model && !strcmp(model,"xmodel/character_foley")){
        foley_body_set=1;return 1;
    }
    if(anim_case==39 && id>=400 && id<=701 && model && !strcmp(model,"xmodel/valid_model"))return 1;
    if(anim_case==38 && id==290 && model && !strcmp(model,"xmodel/valid_model"))return 1;
    if(anim_case==30 && id==100 && model && !strcmp(model,"xmodel/valid_model")){
        valid_model_set=1;return 1;
    }
    return 0;
}
static int foley_attach(hxSGEngine* eng,int id,int op,const char* model,const char* tag){
    (void)eng;
    if(anim_case==39 && id>=400 && id<=721 && (op==1 || op==2))return 1;
    if(anim_case==38 && id==290 && op==1)return 1;
    if(anim_case==29 && id==332 && op==1 && model && !strcmp(model,"xmodel/head_foley") && (!tag || !tag[0])){
        foley_head_attached=1;return 1;
    }
    return op==2?1:0;
}
static int phase_find(hxSGEngine* eng,const char* key,const char* val,int* ids,int cap){
    int n=0;
    (void)eng;
    if(anim_case==39){
        if(!key[0]){
            int base[3]={710,720,721};
            for(int i=0;i<3 && n<cap;i++)ids[n++]=base[i];
            for(int i=0;i<d39_spawned && n<cap;i++)ids[n++]=400+i;
            return n;
        }
        if(!strcmp(key,"targetname") && !strcmp(val,"veh_prop")){if(n<cap)ids[n++]=710;return n;}
        if(!strcmp(key,"targetname") && !strcmp(val,"real_ai_1")){if(n<cap)ids[n++]=720;return n;}
        if(!strcmp(key,"targetname") && !strcmp(val,"real_ai_2")){if(n<cap)ids[n++]=721;return n;}
        if(!strcmp(key,"classname") && !strcmp(val,"actor_ally_airborne_garand")){
            if(n<cap)ids[n++]=720;
            if(n<cap)ids[n++]=721;
            return n;
        }
        return 0;
    }
    if(anim_case==38){
        if(!key[0]){if(n<cap)ids[n++]=290;return n;}
        return 0;
    }
    if(anim_case==36){
        if(!key[0]){int all[6]={270,271,272,273,274,275};for(int i=0;i<6 && n<cap;i++)ids[n++]=all[i];return n;}
        if(!strcmp(key,"classname") && !strcmp(val,"trigger_once")){if(n<cap)ids[n++]=270;return n;}
        if(!strcmp(key,"classname") && !strcmp(val,"trigger_friendlychain")){if(n<cap)ids[n++]=271;return n;}
        if(!strcmp(key,"classname") && !strcmp(val,"trigger_multiple")){if(n<cap)ids[n++]=272;return n;}
        if(!strcmp(key,"classname") && !strcmp(val,"trigger_damage")){if(n<cap)ids[n++]=273;return n;}
        if(!strcmp(key,"classname") && !strcmp(val,"actor_ally_airborne_garand")){
            int all[2]={274,275};for(int i=0;i<2 && n<cap;i++)ids[n++]=all[i];return n;
        }
        if(!strcmp(key,"targetname") && !strcmp(val,"prog_guy")){if(n<cap)ids[n++]=274;return n;}
        if(!strcmp(key,"targetname") && !strcmp(val,"chg_guy")){if(n<cap)ids[n++]=275;return n;}
        return 0;
    }
    if(anim_case==35){
        if(!key[0]){int all[3]={260,261,262};for(int i=0;i<3 && n<cap;i++)ids[n++]=all[i];return n;}
        if(!strcmp(key,"classname") && !strcmp(val,"actor_ally_airborne_garand")){
            int all[3]={260,261,262};for(int i=0;i<3 && n<cap;i++)ids[n++]=all[i];return n;
        }
        if(!strcmp(key,"targetname") && !strcmp(val,"idle_guy")){if(n<cap)ids[n++]=260;return n;}
        if(!strcmp(key,"targetname") && !strcmp(val,"scripted_guy")){if(n<cap)ids[n++]=261;return n;}
        if(!strcmp(key,"targetname") && !strcmp(val,"blocked_guy")){if(n<cap)ids[n++]=262;return n;}
        return 0;
    }
    if(anim_case==33){
        if(!key[0]){if(n<cap)ids[n++]=250;return n;}
        if(!strcmp(key,"classname") && !strcmp(val,"actor_ally_airborne_garand")){if(n<cap)ids[n++]=250;return n;}
        if(!strcmp(key,"targetname") && !strcmp(val,"diag_soldier")){if(n<cap)ids[n++]=250;return n;}
        return 0;
    }
    if(anim_case==30){
        if(!key[0]){int all[3]={340,341,342};for(int i=0;i<3 && n<cap;i++)ids[n++]=all[i];return n;}
        if(!strcmp(key,"targetname") && !strcmp(val,"beal")){if(n<cap)ids[n++]=340;return n;}
        if(!strcmp(key,"targetname") && !strcmp(val,"thorne")){if(n<cap)ids[n++]=341;return n;}
        if(!strcmp(key,"targetname") && !strcmp(val,"watson")){if(n<cap)ids[n++]=342;return n;}
    }
    if(anim_case==29){
        if(!key[0]){if(n<cap)ids[n++]=332;return n;}
        if(!strcmp(key,"targetname") && !strcmp(val,"foley")){if(n<cap)ids[n++]=332;return n;}
    }
    if(anim_case==24){
        if(!key[0]){if(n<cap)ids[n++]=200;if(n<cap)ids[n++]=201;return n;}
        if(!strcmp(key,"targetname") && !strcmp(val,"ai_one")){if(n<cap)ids[n++]=200;return n;}
        if(!strcmp(key,"targetname") && !strcmp(val,"ai_two")){if(n<cap)ids[n++]=201;return n;}
    }
    if(anim_case==25){
        if(!key[0]){if(n<cap)ids[n++]=210;if(n<cap)ids[n++]=211;return n;}
        if(!strcmp(key,"targetname") && !strcmp(val,"sp_miss")){if(n<cap)ids[n++]=210;return n;}
        if(!strcmp(key,"targetname") && !strcmp(val,"sp_zero")){if(n<cap)ids[n++]=211;return n;}
    }
    if(anim_case==26 || anim_case==28){
        int rev=(anim_case==28);
        if(!key[0]){
            int all[6]={220,rev?222:221,rev?221:222,rev?224:223,rev?223:224,225};
            for(int i=0;i<6 && n<cap;i++)ids[n++]=all[i];
            return n;
        }
        if(!strcmp(key,"classname") && !strcmp(val,"trigger_friendlychain")){if(n<cap)ids[n++]=220;return n;}
        if(!strcmp(key,"targetname") && !strcmp(val,"auto681")){
            if(n<cap)ids[n++]=rev?222:221;
            if(n<cap)ids[n++]=rev?221:222;
            return n;
        }
        if(!strcmp(key,"targetname") && !strcmp(val,"auto1445")){
            if(n<cap)ids[n++]=rev?224:223;
            if(n<cap)ids[n++]=rev?223:224;
            return n;
        }
        if(!strcmp(key,"targetname") && !strcmp(val,"chain_ai")){if(n<cap)ids[n++]=225;return n;}
    }
    if(anim_case==27){
        if(!key[0]){
            int all[6]={230,231,232,233,234,235};
            for(int i=0;i<6 && n<cap;i++)ids[n++]=all[i];
            return n;
        }
        if(!strcmp(key,"classname") && !strcmp(val,"script_vehicle")){if(n<cap)ids[n++]=230;return n;}
        if(!strcmp(key,"classname") && !strcmp(val,"trigger_multiple")){if(n<cap)ids[n++]=235;return n;}
        if(!strcmp(key,"targetname") && !strcmp(val,"veh0")){if(n<cap)ids[n++]=230;return n;}
        if(!strcmp(key,"targetname") && !strcmp(val,"vn0")){if(n<cap)ids[n++]=231;return n;}
        if(!strcmp(key,"targetname") && !strcmp(val,"vn1")){if(n<cap)ids[n++]=232;return n;}
        if(!strcmp(key,"targetname") && !strcmp(val,"vn_orig")){if(n<cap)ids[n++]=233;return n;}
        if(!strcmp(key,"targetname") && !strcmp(val,"vn_detour")){if(n<cap)ids[n++]=234;return n;}
        if(!strcmp(key,"targetname") && !strcmp(val,"vtrig")){if(n<cap)ids[n++]=235;return n;}
    }
    return 0;
}
static const char* brush_key(hxSGEngine* eng,int id,const char* key){
    (void)eng;
    if(anim_case==39){
        if(id>=400 && id<=701){
            if(!strcmp(key,"classname"))return "script_model";
            if(!strcmp(key,"origin"))return "0 0 0";
            return "";
        }
        if(id==710){
            if(!strcmp(key,"classname"))return "script_vehicle";
            if(!strcmp(key,"targetname"))return "veh_prop";
            if(!strcmp(key,"origin"))return "10 0 0";
            return "";
        }
        if(id==720 || id==721){
            if(!strcmp(key,"classname"))return "actor_ally_airborne_garand";
            if(!strcmp(key,"targetname"))return id==720?"real_ai_1":"real_ai_2";
            if(!strcmp(key,"origin"))return id==720?"20 0 0":"30 0 0";
            return "";
        }
        return "";
    }
    if(anim_case==38 && id==290){
        if(!strcmp(key,"classname"))return "script_model";
        if(!strcmp(key,"origin"))return "0 0 0";
        return "";
    }
    if(anim_case==36 && id>=270 && id<=275){
        if(id==274 || id==275){
            if(!strcmp(key,"classname"))return "actor_ally_airborne_garand";
            if(!strcmp(key,"targetname"))return id==274?"prog_guy":"chg_guy";
            if(!strcmp(key,"origin"))return "0 0 0";
            return "";
        }
        if(!strcmp(key,"classname"))return id==270?"trigger_once":id==271?"trigger_friendlychain":id==272?"trigger_multiple":"trigger_damage";
        if(!strcmp(key,"targetname"))return id==270?"t_once":id==271?"t_fc":id==272?"t_notp":"t_dmg";
        if(!strcmp(key,"model"))return "*11";
        if(!strcmp(key,"spawnflags"))return id==272?"8":id==273?"3":"0";
        return "";
    }
    if(anim_case==35 && id>=260 && id<=262){
        if(!strcmp(key,"classname"))return "actor_ally_airborne_garand";
        if(!strcmp(key,"targetname"))return id==260?"idle_guy":id==261?"scripted_guy":"blocked_guy";
        if(!strcmp(key,"origin"))return "0 0 0";
        return "";
    }
    if(anim_case==33 && id==250){
        if(!strcmp(key,"classname"))return "actor_ally_airborne_garand";
        if(!strcmp(key,"targetname"))return "diag_soldier";
        if(!strcmp(key,"origin"))return "0 0 0";
        return "";
    }
    if(anim_case==30 && id>=340 && id<=342){
        if(!strcmp(key,"classname"))return "actor_ally_britishairborne_sten";
        if(!strcmp(key,"targetname"))return id==340?"beal":id==341?"thorne":"watson";
        if(!strcmp(key,"script_namenumber"))return id==340?"1":id==341?"2":"3";
        if(!strcmp(key,"origin"))return "0 0 0";
        return "";
    }
    if(anim_case==29 && id==332){
        if(!strcmp(key,"classname"))return "actor_ally_airborne_officer_thompson";
        if(!strcmp(key,"targetname"))return "foley";
        if(!strcmp(key,"model"))return "xmodel/Airborne";
        if(!strcmp(key,"origin"))return "10 20 0";
        return "";
    }
    if(anim_case==24 && (id==200 || id==201)){
        if(!strcmp(key,"classname"))return "actor_ally_airborne_garand";
        if(!strcmp(key,"origin"))return id==200?"0 0 0":"40 0 0";
        if(!strcmp(key,"targetname"))return id==200?"ai_one":"ai_two";
        return "";
    }
    if(anim_case==25 && (id==210 || id==211)){
        if(!strcmp(key,"classname"))return "actor_ally_russianarmy_recruit_mosin";
        if(!strcmp(key,"spawnflags"))return "1";
        if(!strcmp(key,"count"))return id==211?"0":"";
        if(!strcmp(key,"script_hillgroup"))return id==210?"0":"1";
        if(!strcmp(key,"origin"))return id==210?"0 0 0":"50 0 0";
        return "";
    }
    if(anim_case==26 || anim_case==28){
        if(id==220){
            if(!strcmp(key,"classname"))return "trigger_friendlychain";
            if(!strcmp(key,"model"))return "*11";
            if(!strcmp(key,"target"))return "auto681";
            return "";
        }
        if(id==221){
            if(!strcmp(key,"classname"))return "node_pathnode";
            if(!strcmp(key,"targetname"))return "auto681";
            if(!strcmp(key,"origin"))return "10 0 0";
            return "";
        }
        if(id==222){
            if(!strcmp(key,"classname"))return "node_cover_left";
            if(!strcmp(key,"targetname"))return "auto681";
            if(!strcmp(key,"target"))return "auto1445";
            if(!strcmp(key,"origin"))return "100 0 0";
            return "";
        }
        if(id==223){
            if(!strcmp(key,"classname"))return "node_cover_right";
            if(!strcmp(key,"targetname"))return "auto1445";
            if(!strcmp(key,"origin"))return "150 50 0";
            return "";
        }
        if(id==224){
            if(!strcmp(key,"classname"))return "node_pathnode";
            if(!strcmp(key,"targetname"))return "auto1445";
            if(!strcmp(key,"origin"))return "400 0 0";
            return "";
        }
        if(id==225){
            if(!strcmp(key,"classname"))return "actor_ally_airborne_garand";
            if(!strcmp(key,"targetname"))return "chain_ai";
            if(!strcmp(key,"origin"))return "0 0 0";
            return "";
        }
    }
    if(anim_case==27){
        if(id==230){
            if(!strcmp(key,"classname"))return "script_vehicle";
            if(!strcmp(key,"targetname"))return "veh0";
            if(!strcmp(key,"origin"))return "0 0 0";
            return "";
        }
        if(id==231){
            if(!strcmp(key,"classname"))return "info_vehicle_node";
            if(!strcmp(key,"targetname"))return "vn0";
            if(!strcmp(key,"target"))return "vn1";
            if(!strcmp(key,"speed"))return "50";
            if(!strcmp(key,"origin"))return "0 0 0";
            return "";
        }
        if(id==232){
            if(!strcmp(key,"classname"))return "info_vehicle_node";
            if(!strcmp(key,"targetname"))return "vn1";
            if(!strcmp(key,"target"))return "vn_orig";
            if(!strcmp(key,"speed"))return "50";
            if(!strcmp(key,"origin"))return "100 0 0";
            return "";
        }
        if(id==233){
            if(!strcmp(key,"classname"))return "info_vehicle_node";
            if(!strcmp(key,"targetname"))return "vn_orig";
            if(!strcmp(key,"origin"))return "200 0 0";
            return "";
        }
        if(id==234){
            if(!strcmp(key,"classname"))return "info_vehicle_node";
            if(!strcmp(key,"targetname"))return "vn_detour";
            if(!strcmp(key,"origin"))return "100 200 0";
            return "";
        }
        if(id==235){
            if(!strcmp(key,"classname"))return "trigger_multiple";
            if(!strcmp(key,"targetname"))return "vtrig";
            if(!strcmp(key,"model"))return "*11";
            if(!strcmp(key,"spawnflags"))return "24";
            return "";
        }
    }
    if(anim_case==20 && id==100){
        if(!strcmp(key,"script_exploder"))return "7";
        if(!strcmp(key,"script_vehiclegroup"))return "2";
        if(!strcmp(key,"script_startingposition"))return "3";
        if(!strcmp(key,"script_firefxdelay"))return "0.5";
    }
    if(anim_case==16 && id==103 && !strcmp(key,"origin"))return "200 0 52";
    if(anim_case==15 && id==103){
        if(!strcmp(key,"classname"))return "node_negotiation_begin";
        if(!strcmp(key,"animscript"))return "wall_dive";
    }
    return id==100 && !strcmp(key,"model")?"*11":"";
}
static int spawn(hxSGEngine* eng,const char* type,const float* pos){
    (void)eng;
    if((anim_case==15 || anim_case==16) && pos[0]==200)return 103;
    if(anim_case==7 && !strcmp(type,"misc_turret") && pos[0]==11 && pos[1]==22 && pos[2]==33)return 101;
    if(anim_case==12){
        if(!strcmp(type,"weapon_mp40")){++dropped;return 102;}
        if(!strcmp(type,"script_model"))return 104+explosions;
        if(!strcmp(type,"script_origin") && pos[0]==200)return 103;
    }
    if(anim_case==39 && !strcmp(type,"script_model")){
        if(pos[0]>900.f)return 701; /* Explicit ID reuse after delete() */
        return 400+(d39_spawned++);
    }
    if(anim_case==38 && !strcmp(type,"script_model"))return 290;
    if(anim_case==37 && !strcmp(type,"script_origin"))return 280+(d37_spawned++);
    if((anim_case==31 || anim_case==32) && !strcmp(type,"script_origin"))return 300+(p31_spawned++);
    if(anim_case==30 && !strcmp(type,"script_model"))return 100;
    if(anim_case==25 && !strncmp(type,"actor_",6))return 215;
    if(anim_case==23){
        if(!strcmp(type,"trigger_radius"))return 101;
        if(!strcmp(type,"weapon_mp40")){++dropped;return 102;}
    }
    if(strcmp(type,"script_origin"))return -1;memcpy(position,pos,sizeof(position));return 100;
}
static int transform(hxSGEngine* eng,int id,const float* pos,const float* ang,float* out_pos,float* out_ang){
    (void)eng;
    if((anim_case==12 || anim_case==15) && id==103){
        if(out_pos){out_pos[0]=200;out_pos[1]=0;out_pos[2]=0;}
        if(out_ang){out_ang[0]=out_ang[1]=out_ang[2]=0;}
        return 1;
    }
    if(anim_case==39 && id>=400 && id<=721){
        if(out_pos){out_pos[0]=0.f;out_pos[1]=0.f;out_pos[2]=0.f;}
        if(out_ang){out_ang[0]=out_ang[1]=out_ang[2]=0.f;}
        return 1;
    }
    if(anim_case==38 && id==290){
        if(out_pos){out_pos[0]=0.f;out_pos[1]=0.f;out_pos[2]=0.f;}
        if(out_ang){out_ang[0]=out_ang[1]=out_ang[2]=0.f;}
        return 1;
    }
    if(anim_case==36 && (id==274 || id==275)){
        float* dst = (id==274) ? d36_prog_pos : d36_chg_pos;
        if(pos && id==274)memcpy(dst,pos,sizeof(d36_prog_pos));
        if(out_pos)memcpy(out_pos,dst,sizeof(d36_prog_pos));
        if(out_ang){out_ang[0]=out_ang[1]=out_ang[2]=0.f;}
        return 1;
    }
    if(anim_case==35 && id>=260 && id<=262){
        if(out_pos){out_pos[0]=0.f;out_pos[1]=0.f;out_pos[2]=0.f;}
        if(out_ang){out_ang[0]=out_ang[1]=out_ang[2]=0.f;}
        return 1;
    }
    if(anim_case==33 && id==250){
        if(out_pos){out_pos[0]=0.f;out_pos[1]=0.f;out_pos[2]=0.f;}
        if(out_ang){out_ang[0]=out_ang[1]=out_ang[2]=0.f;}
        return 1;
    }
    if(anim_case==29 && id==332){
        if(out_pos){out_pos[0]=10.f;out_pos[1]=20.f;out_pos[2]=0.f;}
        if(out_ang){out_ang[0]=out_ang[1]=out_ang[2]=0.f;}
        return 1;
    }
    if(anim_case==24 && (id==200 || id==201)){
        if(out_pos){out_pos[0]=id==200?0.f:40.f;out_pos[1]=out_pos[2]=0.f;}
        if(out_ang){out_ang[0]=out_ang[1]=out_ang[2]=0.f;}
        return 1;
    }
    if(anim_case==25 && (id==210 || id==211 || id==215)){
        if(out_pos){out_pos[0]=0.f;out_pos[1]=out_pos[2]=0.f;}
        if(out_ang){out_ang[0]=out_ang[1]=out_ang[2]=0.f;}
        return 1;
    }
    if(anim_case==26 || anim_case==28){
        if(id==225){
            if(pos)memcpy(phase3_actor_pos,pos,sizeof(phase3_actor_pos));
            if(out_pos)memcpy(out_pos,phase3_actor_pos,sizeof(phase3_actor_pos));
            if(out_ang){out_ang[0]=out_ang[1]=out_ang[2]=0.f;}
            return 1;
        }
        if(id>=221 && id<=224){
            if(out_pos){
                out_pos[0]=id==221?10.f:id==222?100.f:id==223?150.f:400.f;
                out_pos[1]=id==223?50.f:0.f;
                out_pos[2]=0.f;
            }
            if(out_ang){out_ang[0]=out_ang[1]=out_ang[2]=0.f;}
            return 1;
        }
    }
    if(anim_case==27){
        if(id==230){
            if(pos)memcpy(phase4_veh_pos,pos,sizeof(phase4_veh_pos));
            if(out_pos)memcpy(out_pos,phase4_veh_pos,sizeof(phase4_veh_pos));
            if(out_ang){out_ang[0]=out_ang[1]=out_ang[2]=0.f;}
            return 1;
        }
        if(id>=231 && id<=234){
            if(out_pos){
                out_pos[0]=id==231?0.f:id==232?100.f:id==233?200.f:100.f;
                out_pos[1]=id==234?200.f:0.f;
                out_pos[2]=0.f;
            }
            if(out_ang){out_ang[0]=out_ang[1]=out_ang[2]=0.f;}
            return 1;
        }
    }
    if((anim_case==12 || anim_case==23) && id==102)return 1;
    if(anim_case==12 && id>=104)return 1;
    if(id!=100)return 0;
    if(pos){if(reject_update)return 0;++writes;memcpy(position,pos,sizeof(position));}
    if(ang)memcpy(rotation,ang,sizeof(rotation));
    if(out_pos)memcpy(out_pos,position,sizeof(position));
    if(out_ang)memcpy(out_ang,rotation,sizeof(rotation));
    return 1;
}
static int living_player(hxSGEngine* eng,int id,hxSGPlayerView* view){
    (void)eng;(void)id;memset(view,0,sizeof(*view));view->health=100;
    if(anim_case==26 || anim_case==28)view->origin[0]=380.f;
    return 1;
}
static int clear_trace(hxSGEngine* eng,float x,float y,float z,float tx,float ty,float tz,
                       float ax,float ay,float az,float bx,float by,float bz,int mask,
                       float* fraction,float* nx,float* ny,float* nz){
    (void)eng;(void)x;(void)y;(void)z;(void)tx;(void)ty;(void)tz;
    (void)ax;(void)ay;(void)az;(void)bx;(void)by;(void)bz;(void)mask;
    *fraction=1;*nx=*ny=*nz=0;
    if((anim_case==26 || anim_case==28) && mask==49)monsterclip_mask_seen=1;
    if(anim_case==16 && x==168 && z>12 && tz<12){
        *fraction=(z-12)/(z-tz);*nz=1;
    }
    /* A wall blocks every forward hull, independently of stance or width. */
    if(anim_case==4 && tx>x && bx>0){*fraction=0;*nx=-1;}
    return 0;
}
static int markers;
static int marker(hxSGEngine* eng,int slot,const hxSGObjective* value){
    (void)eng;
    if(value && value->entity==100){
        check(slot==16,"explicit marker in first friendly slot");
        ++markers;
    }
    return 1;
}
static int rays,stops,damage;
static int take_hit(hxSGEngine* eng,int player,int attacker,int amount){
    (void)eng;(void)attacker;
    check(player==0 && amount>0,"scripted hit targets player");
    ++damage;
    return 1;
}
static int query_tag(hxSGEngine* eng,int id,const char* tag,float* pos,float* axes){
    (void)eng;(void)axes;
    if(anim_case==29 && id==332 && !strcmp(tag,"TAG_EYE")){
        /* TAG_EYE lives on the attached head_foley model, not on xmodel/Airborne or body. */
        if(!foley_body_set || !foley_head_attached || !pos)return 0;
        pos[0]=10.f;pos[1]=20.f;pos[2]=62.f;
        return 1;
    }
    if(anim_case==16 && id==103 && !strcmp(tag,"tag_player")){
        check(!axes && pos,"gunner requests position only");
        if(!pos)return 0;
        pos[0]=168;pos[1]=0;pos[2]=52;
        return 1;
    }
    if(id!=100 || !pos)return 0;
    pos[0]=pos[1]=0;
    if(!strcmp(tag,"TAG_EYE")){pos[2]=50;return 1;}
    if(!strcmp(tag,"tag_flash")){pos[2]=30;return 1;}
    return 0;
}
static int query_ray(hxSGEngine* eng,const float* start,const float* end,const float* mins,
                     const float* maxs,int mask,int ignore,hxSGTrace* hit){
    (void)eng;(void)mins;(void)maxs;(void)mask;
    if(anim_case==26 || anim_case==28){
        hit->entity=-1;
        hit->startsolid=(ignore==-1035)?1:0;
        hit->fraction=hit->startsolid?0.f:1.f;
        return 1;
    }
    if(anim_case==27){
        hit->entity=-1;
        hit->startsolid=(ignore==-1035 && start[0]>=50.f)?1:0;
        hit->fraction=hit->startsolid?0.f:1.f;
        return 1;
    }
    if(anim_case==12){
        hit->fraction=1.f;hit->entity=-1;
        ++rays;return 1;
    }
    if(anim_case==11){
        hit->entity=-1;
        if(start[1]>0){hit->fraction=.5f;hit->surface_flags=13<<20;}
        else{hit->fraction=1.f;hit->surface_flags=0;}
        ++rays;return 1;
    }
    if(anim_case==10){
        check(ignore==100 && mask==131,"melee ray uses body mask");
        hit->fraction=.5f;hit->entity=-3;
        ++rays;return 1;
    }
    if(anim_case==9){
        check(ignore==-1035,"path filter queries only the selected BSP brush");
        hit->fraction=end[0]>40?.5f:1.f;
        ++rays;
        return 1;
    }
    check(ignore==100,"ray ignores shooter");
    if(anim_case==8){
        if(mask==19){
            check(start[2]==8 && maxs[2]==16,"prone hull");
            hit->fraction=end[0]>0?0.f:1.f;
            return 1;
        }
        check(mask==131 && start[2]==30,"shot uses body mask and muzzle");
        if(rays<2)check(end[0]==2048,"forward shot without override");
        else check(end[0]==(rays==2?150:300),"explicit target vector");
        hit->entity=rays==3?-1:-3;
        hit->fraction=.5f;
        ++rays;
        return 1;
    }
    if(end[0]>0)check(start[0]==1 && start[1]==2 && start[2]==33,"muzzle offset applied");
    else check(start[2]==50 && end[2]==50,"visibility uses eye tags");
    ++rays;
    hit->fraction=end[0]>150?.5f:1.f;
    return 1;
}
static int loop_sound(hxSGEngine* eng,int id,const char* alias){
    (void)eng;
    if(id!=100 || alias)return 0;
    ++stops;
    return 1;
}
static int mag, stock, ammo_reads, ammo_writes;
static const char* weapon_name(hxSGEngine* eng,int client,int slot){
    (void)eng;
    return client==0 && (slot==-1 || slot==1) ? "m1carbine" : "none";
}
static int weapon_op(hxSGEngine* eng,int client,int op,int slot,const char* name,int value){
    (void)eng;(void)name;
    if(client!=0 || slot!=1)return -1;
    switch(op){
    case HX_WEAPON_GET_CLIP: ++ammo_reads;return mag;
    case HX_WEAPON_GET_STOCK: ++ammo_reads;return stock;
    case HX_WEAPON_SET_CLIP: ++ammo_writes;mag=value;return 1;
    case HX_WEAPON_SET_STOCK: ++ammo_writes;stock=value;return 1;
    default:return -1;
    }
}
static void run(const char* mode,int bad,int reject){
    hxSGImports imp={0};hxServerGame* game=helix_sgame_create();
    profile=mode;invalid_fixture=bad;reject_update=reject;writes=complete=errors=dropped=0;
    memset(position,0,sizeof(position));memset(rotation,0,sizeof(rotation));
    imp.api_version=HELIX_SGAME_API_VERSION;imp.fs_read=read_file;imp.fs_free=release;
    imp.cvar_string=cvar;imp.cvar_set=set_cvar;imp.print=log_message;
    imp.entity_spawn=spawn;imp.entity_transform=transform;
    if(anim_case==8){
        damage=rays=0;imp.entity_tag_transform=query_tag;imp.trace_query=query_ray;
        imp.player_finish_damage=take_hit;
    }
    if(anim_case==10){
        damage=rays=0;imp.entity_tag_transform=query_tag;imp.trace_query=query_ray;
        imp.player_finish_damage=take_hit;imp.trace=clear_trace;
    }
    if(anim_case==11){
        particles=rays=0;imp.particle_emit=emit_particles;imp.trace_query=query_ray;
    }
    if(anim_case==13){
#ifdef HELIX_SCENE_CONTROL_SERVICE
        cinematics=reverbs=velocities=light_locks=0;
        cull_dist_cvar[0]=0;
        imp.services=&mock_host_services;
#endif
    }
    if(anim_case==12){
        particles=explosions=dropped=rays=0;
        imp.particle_emit=emit_particles;imp.trace_query=query_ray;
        imp.radius_damage=boom_damage;
    }
    if(anim_case==9){
        history_lines=rays=0;imp.trace=clear_trace;imp.trace_query=query_ray;imp.entity_key=brush_key;
    }
    if(anim_case==7){markers=0;imp.objective_update=marker;}
    if(anim_case==6){
        rays=stops=0;imp.entity_tag_transform=query_tag;imp.trace_query=query_ray;
        imp.entity_loop_sound=loop_sound;imp.trace=clear_trace;
    }
    if(anim_case==2 || anim_case==4){imp.player_view=living_player;imp.trace=clear_trace;}
    if(anim_case){imp.animation_info=clip_info;imp.animation_note=clip_note;imp.entity_animation=play;
        imp.entity_remove=remove_entity;played=wrong=removed=0;}
    check(game!=NULL,"SP module factory");if(!game)return;
    if(anim_case==14){
        mag=15;stock=90;ammo_reads=ammo_writes=0;
        imp.player_weapon_name=weapon_name;imp.player_weapon=weapon_op;
    }
    if(anim_case==16){
        imp.entity_key=brush_key;imp.entity_tag_transform=query_tag;imp.trace=clear_trace;
    }
    if(anim_case==15 || anim_case==20)imp.entity_key=brush_key;
    if(anim_case==24 || anim_case==25){
        imp.entity_find=phase_find;imp.entity_key=brush_key;
    }
    if(anim_case==26 || anim_case==28){
        memset(phase3_actor_pos,0,sizeof(phase3_actor_pos));
        monsterclip_mask_seen=0;
        imp.entity_find=phase_find;imp.entity_key=brush_key;
        imp.player_view=living_player;imp.trace=clear_trace;imp.trace_query=query_ray;
    }
    if(anim_case==27){
        memset(phase4_veh_pos,0,sizeof(phase4_veh_pos));
        imp.entity_find=phase_find;imp.entity_key=brush_key;
        imp.player_view=living_player;imp.trace=clear_trace;imp.trace_query=query_ray;
    }
    if(anim_case==39){
        d39_spawned=d39_parallel_layers=d39_sum_ok=d39_non_ai_actor_found=0;
        imp.entity_find=phase_find;imp.entity_key=brush_key;
        imp.entity_model=foley_set_model;imp.entity_attach=foley_attach;
    }
    if(anim_case==38){
        d38_s0_ok=d38_s1_ok=d38_s2_ok=d38_s3_ok=d38_actor_slot_polluted=0;
        imp.entity_find=phase_find;imp.entity_key=brush_key;
        imp.entity_model=foley_set_model;imp.entity_attach=foley_attach;
    }
    if(anim_case==37){
        d37_multi_nolist=d37_multi_false_early=d37_multi_post_mis=d37_num_pre_early=d37_num_post_deliv=d37_many_uncertain=d37_spawned=0;
    }
    if(anim_case==36){
        d36_once_ok=d36_fc_ok=d36_notp_ok=d36_dmg_rej_ok=d36_dmg_fire_ok=d36_delta_ok=d36_snap_cnt=0;
        memset(d36_prog_pos,0,sizeof(d36_prog_pos));memset(d36_chg_pos,0,sizeof(d36_chg_pos));
        imp.entity_find=phase_find;imp.entity_key=brush_key;
        imp.player_view=living_player;imp.trace_query=d36_touch_ray;
    }
    if(anim_case==35){
        d35_sum_ok=d35_idle_ok=d35_scr_ok=d35_noroute_ok=d35_early_ok=d35_same_ms_ok=d35_mis_ok=d35_ended_ok=0;
        d35_false_mis=d35_false_early=d35_false_type_early=d35_stale_nolistener_ok=0;
        imp.entity_find=phase_find;imp.entity_key=brush_key;imp.trace=d35_blocked_trace;
    }
    if(anim_case==34){
        diag2_ghost_ok=diag2_real_ok=diag2_mismatch_ok=diag2_stub_ok=diag2_missing_ok=diag2_goal_ok=0;
    }
    if(anim_case==33){
        diag_summary_ok=diag_actor_ok=diag_match_ok=diag_level_ok=0;
        imp.entity_find=phase_find;imp.entity_key=brush_key;
    }
    if(anim_case==31 || anim_case==32){p31_spawned=0;}
    if(anim_case==30){
        particles=missing_model_warn=valid_model_set=pstate_origin_ok=pstate_angles_ok=0;
        imp.entity_find=phase_find;imp.entity_key=brush_key;
        imp.entity_model=foley_set_model;imp.player_state=p30_player_state;
        imp.particle_emit=emit_particles;
    }
    if(anim_case==29){
        foley_body_set=foley_head_attached=0;
        imp.entity_find=phase_find;imp.entity_key=brush_key;
        imp.entity_model=foley_set_model;imp.entity_attach=foley_attach;
        imp.entity_tag_transform=query_tag;
    }
    vector_lines=0;
    game->init(game,NULL,&imp,"endpoint_fixture",0);
    if(anim_case==39){
        for(int t=0;t<=700;t+=100)game->run_frame(game,t);
        game->console_command(game,"gsc_diag summary");
        game->console_command(game,"gsc_diag actors");
        check(!errors && complete && !wrong && removed==1 && d39_parallel_layers>=3 && d39_sum_ok && !d39_non_ai_actor_found,
              "CodEntState separation: 300 animated script_models (256->512 growth) + parallel body/face + fakeAI + script_vehicle + delete/ID-reuse alongside real AIs");
    }
    else if(anim_case==38){
        game->console_command(game,"gsc_diag actors");
        check(!errors && !wrong && d38_s0_ok && d38_s1_ok && d38_s2_ok && d38_s3_ok && !d38_actor_slot_polluted,
              "entity identity: script_model stays non-AI across spawn, setModel, attach, animScripted and allocates zero CodActor slots");
    }
    else if(anim_case==37){
        game->run_frame(game,0);
        game->console_command(game,"gsc_diag missed");
        game->console_command(game,"gsc_diag events");
        check(!errors && complete && !wrong && d37_multi_nolist && !d37_multi_false_early &&
              d37_multi_post_mis && d37_num_pre_early==3 && d37_num_post_deliv && d37_many_uncertain,
              "GSC runtime diag VM val_eq parity: multi-arg mismatch, int==float (1 vs 1.0) before/after controls, and >8-arg TOO_EARLY_UNCERTAIN");
    }
    else if(anim_case==36){
        hxSGWorldImpact imp_bullet, imp_blast;
        game->client_begin(game,0);
        game->run_frame(game,0);
        game->run_frame(game,100);
        game->run_frame(game,200);
        memset(&imp_bullet,0,sizeof(imp_bullet));
        imp_bullet.attacker=0;imp_bullet.cause=1;imp_bullet.amount=20;
        game->world_impact(game,&imp_bullet);
        game->console_command(game,"gsc_diag triggers 273");
        memset(&imp_blast,0,sizeof(imp_blast));
        imp_blast.attacker=0;imp_blast.radius=64.f;imp_blast.amount=100;
        game->world_impact(game,&imp_blast);
        for(int t=300;t<=800;t+=100)game->run_frame(game,t);
        game->console_command(game,"gsc_diag triggers");
        check(!errors && d36_snap_cnt==2 && d36_delta_ok && d36_once_ok && d36_fc_ok &&
              d36_notp_ok && d36_dmg_rej_ok && d36_dmg_fire_ok,
              "GSC runtime diag phase 3: trigger diag (pos+neg) and multi-snapshot temporal delta");
    }
    else if(anim_case==35){
        game->run_frame(game,0);
        game->run_frame(game,500);
        game->run_frame(game,1200);
        game->console_command(game,"gsc_diag all");
        game->console_command(game,"gsc_diag events");
        check(!errors && d35_sum_ok && d35_idle_ok && d35_scr_ok && d35_noroute_ok &&
              d35_early_ok && d35_same_ms_ok && d35_mis_ok && d35_ended_ok &&
              d35_stale_nolistener_ok && !d35_false_mis && !d35_false_early && !d35_false_type_early,
              "GSC runtime diag phase 3: NO_ROUTE_FOUND, type-safe TOO_EARLY, same-ms seq ordering, wait_id attribution");
    }
    else if(anim_case==34){
        check(!errors &&
              game->console_command(game,"gsc_diag events")==1 &&
              game->console_command(game,"gsc_diag missed")==1 &&
              game->console_command(game,"gsc_diag noops")==1 &&
              diag2_ghost_ok && diag2_real_ok && diag2_mismatch_ok &&
              diag2_stub_ok && diag2_missing_ok && diag2_goal_ok,
              "GSC runtime diag phase 2: notify ring, unmatched/mismatched waits, and STUB/MISSING_CLIP/UNRESOLVED_TARGET no-op natives");
    }
    else if(anim_case==33){
        game->run_frame(game,0);
        game->run_frame(game,500);
        game->run_frame(game,1200);
        check(!errors && diag_summary_ok && diag_actor_ok && diag_match_ok && diag_level_ok &&
              game->console_command(game,"gsc_diag threads 250")==1,
              "GSC runtime diag: headless frame dump, thread wait/match/endon/age, and actor goal/stall");
    }
    else if(anim_case==32){
        check(complete && errors>0 && !wrong && played==64,"pending_notifies 4096 ceiling succeeds at 4096 and rejects 4097 without silent drop");
    }
    else if(anim_case==31){
        for(int t=0;t<=1500;t+=50)game->run_frame(game,t);
        check(complete && !errors && played==379,"pending_notifies 256->512->1024 growth, multi-notetrack, cancel, and realloc-triggering reentrancy");
    }
    else if(anim_case==30){
        check(complete && !errors && pstate_origin_ok && pstate_angles_ok && missing_model_warn && valid_model_set && particles>=1,
              "v2 batch: script_namenumber string, player origin/angles write, setModel missing warn + valid set, loadfx trailing space");
    }
    else if(anim_case==29){
        check(complete && !errors && foley_body_set && foley_head_attached,"Foley getEye resolves TAG_EYE via setModel + attached head_foley");
    }
    else if(anim_case==27){
        game->client_begin(game,0);
        for(int t=0;t<=1200;t+=100)game->run_frame(game,t);
        check(complete && !errors && fabsf(phase4_veh_pos[1]-200.f)<1.f,"Phase 4: setSwitchNode reaches detour node and VEHICLE trigger fires");
    }
    else if(anim_case==26 || anim_case==28){
        game->client_begin(game,0);
        for(int t=0;t<=1000;t+=100)game->run_frame(game,t);
        check(!errors && monsterclip_mask_seen && phase3_actor_pos[0]>20.f,"Phase 3: multi-start + branching friendlychain reaches far node in both orders and uses monsterclip mask 49");
    }
    else if(anim_case==25){
        check(complete && !errors,"Phase 2: spawner missing/zero/consumed count and script_hillgroup integer array indexing");
    }
    else if(anim_case==24){
        check(complete && !errors,"Phase 1: per-actor animscripts/init.gsc on 2 AIs + deleted/struct entity isAlive/isDefined");
    }
    else if(anim_case==23){
        check(complete && !errors && dropped==1,"Sprint 4C (P3+P4) doDamage notify/pos, spawn flags/radius, playLoopedFX, setSoundBlend, aimAtPos, dropWeapon vel, animScripted 5-arg, missionSuccess persistent");
    }
    else if(anim_case==22){
        check(complete && !errors,"Sprint 4B (3D) earthquake, viewKick, precacheShellShock, lean/push/linkto");
    }
    else if(anim_case==21){
        check(complete && !errors && played>=1,"Sprint 4A (2B) 13 animscripts prediction/combat natives");
    }
    else if(anim_case==20){
        check(complete && !errors,"numeric BSP keys (script_exploder/vehiclegroup/firefxdelay) and Sprint 3 vehicle/turret natives");
    }
    else if(anim_case==19){
        check(complete && !errors && played>=2,"Sprint 2 SP natives and anim restarts");
    }
    else if(anim_case==18){
        check(complete && !errors,"orientMode 1/2-arg, prone updateProne and player/actor normalHealth");
    }
    else if(anim_case==17){
        check(vector_lines==7 && !errors,"println direct and concatenated vectors");
    }
    else if(anim_case==16){
        check(complete && !errors && position[0]==168 && fabsf(position[2]-12)<.01f,
              "gunner feet rest on local floor below stock");
    }
    else if(anim_case==15){
        check(complete && !errors,"approaching a vault respects crouch-only stance");
    }
    else if(anim_case==14){
        check(complete && !errors && ammo_reads==4 && !ammo_writes && mag==15 && stock==90,
              "repeated ammo queries leave clip and stock intact");
    }
    else if(anim_case==13){
#ifdef HELIX_SCENE_CONTROL_SERVICE
        check(complete && !errors && cinematics==1 && reverbs==1 && velocities==1 && light_locks==1 &&
              !strcmp(cull_dist_cvar,"7200"),"scene control SDK services and r_cullDist");
#else
        check(errors && !complete,"missing scene control service rejects cinematic");
#endif
    }
    else if(anim_case==12){
        game->run_frame(game,0);game->run_frame(game,500);game->run_frame(game,1000);
        check(complete && !errors && dropped==1 && explosions==1 && particles>=1,"anim time, suppression, aim/lookat, dropWeapon and grenade simulation");
    }
    else if(anim_case==11){
        check(complete && !errors && particles==1 && rays==2,"part names, tracer, stance toggles, vehicle owner, fake AI and wheel surface");
    }
    else if(anim_case==10){
        game->run_frame(game,0);game->run_frame(game,50);game->run_frame(game,100);
        check(complete && !errors && rays==1 && damage==1 && position[0]==0,"animMode nophysics, melee damage and animCustom");
    }
    else if(anim_case==9){
        check(complete && !errors && rays==2 && history_lines==1,"dynamic path gate and AI state history");
    }
    else if(anim_case==8){
        check(complete && !errors && rays==4 && damage==2,"stance, shot arities, zero accuracy and occlusion");
    }
    else if(anim_case==7){
        check(!errors && complete && markers==1 && removed==1,"turret lifecycle and compass deduplication");
    }
    else if(anim_case==6){
        check(complete && !errors && rays==3 && stops==1,"SP queries and motion samples");
    }
    else if(anim_case==5){
        check(complete && !errors,"duplicate positional slots and negative entity sentinel");
    }
    else if(anim_case==2){
        check(played==1 && !errors,"scripted pose reached SDK");
        check(position[0]==11 && position[1]==22 && position[2]==33,"first root sample offsets scene origin");
        game->run_frame(game,0);game->run_frame(game,1000);
        check(position[0]==13 && position[1]==24 && position[2]==35,"root interpolates in scene time");
        game->run_frame(game,2000);
        game->run_frame(game,2500);
        check(played==1,"animated prop retains final pose after the actor recovery interval");
        check(position[0]==15 && position[1]==26 && position[2]==37,"root finishes at the authored endpoint");
    }
    else if(anim_case==4){
        check(complete && !wrong && !errors,"scripted prone exit restores stance");
        game->run_frame(game,0);game->run_frame(game,50);game->run_frame(game,100);
        check(position[0]==0,"wall blocks forward movement");
        check(!wrong && !errors,"wall contact does not signal goal");
    }
    else if(anim_case==3){
        check(played==3 && !wrong && !errors,"facial layer preserves body rate and playback");
        game->run_frame(game,0);game->run_frame(game,250);
        check(complete==1,"face does not cancel body notes");
        game->run_frame(game,500);
        check(complete==2 && !errors,"face notes retain their own clock");
    }
    else if(anim_case){
        check(played==2 && !errors,"both flagged restarts reach the SDK");
        game->run_frame(game,0);game->run_frame(game,249);
        check(!complete && !wrong,"no early note");
        game->run_frame(game,250);check(complete && !wrong,"only matching note at scaled clip time");
        game->run_frame(game,800);check(!wrong,"no wildcard timeout or stale note");
        game->run_frame(game,1000);check(removed==1 && !errors,"delete receiver");
    }
    else if(bad||reject){check(errors>0,"invalid operation reports VM error");check(!complete,"invalid operation cannot continue");check(!writes,"invalid operation leaves position unchanged");}
    else{check(!errors,"VM error-free");check(complete==1,"local position transformed using world pose");
        check(writes==1 && position[0]==10 && position[1]==20 && position[2]==30,"setOrigin updates ABI entity transform");}
    game->shutdown(game,0);game->destroy(game);
}
int main(void){
    run("legacy",0,0);run("linked",0,0);run("legacy",1,0);run("linked",1,0);
    run("legacy",0,1);run("linked",0,1);
    anim_case=1;run("legacy",0,0);run("linked",0,0);
    anim_case=2;run("legacy",0,0);run("linked",0,0);
    anim_case=3;run("legacy",0,0);run("linked",0,0);
    anim_case=4;run("legacy",0,0);run("linked",0,0);
    anim_case=5;run("legacy",0,0);run("linked",0,0);
    anim_case=6;run("legacy",0,0);run("linked",0,0);
    anim_case=7;run("legacy",0,0);run("linked",0,0);
    anim_case=8;run("legacy",0,0);run("linked",0,0);
    anim_case=9;run("legacy",0,0);run("linked",0,0);
    anim_case=10;run("legacy",0,0);run("linked",0,0);
    anim_case=11;run("legacy",0,0);run("linked",0,0);
    anim_case=12;run("legacy",0,0);run("linked",0,0);
    anim_case=13;run("legacy",0,0);run("linked",0,0);
    anim_case=14;run("legacy",0,0);run("linked",0,0);
    anim_case=15;run("legacy",0,0);run("linked",0,0);
    anim_case=16;run("legacy",0,0);run("linked",0,0);
    anim_case=17;run("legacy",0,0);run("linked",0,0);
    anim_case=18;run("legacy",0,0);run("linked",0,0);
    anim_case=19;run("legacy",0,0);run("linked",0,0);
    anim_case=20;run("legacy",0,0);run("linked",0,0);
    anim_case=21;run("legacy",0,0);run("linked",0,0);
    anim_case=22;run("legacy",0,0);run("linked",0,0);
    anim_case=23;run("legacy",0,0);run("linked",0,0);
    anim_case=24;run("legacy",0,0);run("linked",0,0);
    anim_case=25;run("legacy",0,0);run("linked",0,0);
    anim_case=26;run("legacy",0,0);run("linked",0,0);
    anim_case=27;run("legacy",0,0);run("linked",0,0);
    anim_case=28;run("legacy",0,0);run("linked",0,0);
    anim_case=29;run("legacy",0,0);run("linked",0,0);
    anim_case=30;run("legacy",0,0);run("linked",0,0);
    anim_case=31;run("legacy",0,0);run("linked",0,0);
    anim_case=32;run("legacy",0,0);run("linked",0,0);
    anim_case=33;run("legacy",0,0);run("linked",0,0);
    anim_case=34;run("legacy",0,0);run("linked",0,0);
    anim_case=35;run("legacy",0,0);run("linked",0,0);
    anim_case=36;run("legacy",0,0);run("linked",0,0);
    anim_case=37;run("legacy",0,0);run("linked",0,0);
    anim_case=38;run("legacy",0,0);run("linked",0,0);
    anim_case=39;run("legacy",0,0);run("linked",0,0);
    printf("SP endpoint fixtures: %d failures\n",failures);return failures?1:0;
}
