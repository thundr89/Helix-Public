#include "helix/game/iserver_game.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern hxServerGame* helix_sgame_create(void);

static int failures, errors, complete, writes, reject_update, invalid_fixture;
static const char* profile;
static int anim_case, played, wrong, removed, particles, explosions, dropped;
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
    (void)eng;if(strcmp(path,"cod/animations/probe.hxa"))return 0;
    *duration=2;*loop=0;*speed=0;return 1;
}
static int clip_note(hxSGEngine* eng,const char* path,int index,hxSGAnimationNote* note){
    (void)eng;(void)path;if(index==-1)return 1;if(index!=0)return 0;
    note->time=.25f;strcpy(note->name,"open");return 1;
}
static int play(hxSGEngine* eng,int id,const hxSGAnimation* cmd){
    (void)eng;if(id!=100 || !cmd || !cmd->clips[0])return 0;
    if(anim_case==4 || anim_case==10 || anim_case==11 || anim_case==12){++played;return 1;}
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
static int remove_entity(hxSGEngine* eng,int id){(void)eng;if(anim_case==12 && id>=104){++removed;return 1;}if(id!=(anim_case==7?101:100))return 0;++removed;return 1;}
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
        "if(e isSuppressed())return;e.health=100;e doDamage(10,e);"
        "if(!(e isSuppressed()))return;"
        "e cantAttackFromCover();e interruptPoint();"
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
    (void)eng;if(strcmp(path,"rawgsc/maps/endpoint_fixture.gsc"))return 0;
    *size=(unsigned int)strlen(text);*out=malloc(*size);if(!*out)return 0;
    memcpy(*out,text,*size);return 1;
}
static void release(hxSGEngine* eng,unsigned char* data){(void)eng;free(data);}
static const char* cvar(hxSGEngine* eng,const char* name){
    (void)eng;return !strcmp(name,"g_gsc_runtime")?profile:"";
}
static void set_cvar(hxSGEngine* eng,const char* name,const char* value){
    (void)eng;if(!strcmp(name,"g_gsc_errors"))errors=atoi(value);
    if(!strcmp(name,"wrong"))wrong=1;
    if(!strcmp(name,"g_gsc_threads") && anim_case && removed)check(!atoi(value),"deleted receiver has no waiters");
    if(!strcmp(name,"fixture_complete"))complete=atoi(value);
    if(!strcmp(name,"r_cullDist"))snprintf(cull_dist_cvar,sizeof(cull_dist_cvar),"%s",value);
}
static int history_lines, vector_lines;
static void log_message(hxSGEngine* eng,const char* text){
    (void)eng;
    if(anim_case==17){
        if(!strcmp(text,"H A: (4912, -3695, -64)"))vector_lines|=1;
        if(!strcmp(text,"(4912, -3695, -64) end"))vector_lines|=2;
        if(!strcmp(text,"direct (4912, -3695, -64)"))vector_lines|=4;
    }
    if(strstr(text,"AIHISTORY") && strstr(text,"[100] walk (test)"))++history_lines;
    if(strstr(text,"GSC"))puts(text);
}
static const char* brush_key(hxSGEngine* eng,int id,const char* key){
    (void)eng;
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
    if(strcmp(type,"script_origin"))return -1;memcpy(position,pos,sizeof(position));return 100;
}
static int transform(hxSGEngine* eng,int id,const float* pos,const float* ang,float* out_pos,float* out_ang){
    (void)eng;
    if((anim_case==12 || anim_case==15) && id==103){
        if(out_pos){out_pos[0]=200;out_pos[1]=0;out_pos[2]=0;}
        if(out_ang){out_ang[0]=out_ang[1]=out_ang[2]=0;}
        return 1;
    }
    if(anim_case==12 && id>=104)return 1;
    if(id!=100)return 0;
    if(pos){if(reject_update)return 0;++writes;memcpy(position,pos,sizeof(position));}
    if(ang)memcpy(rotation,ang,sizeof(rotation));
    if(out_pos)memcpy(out_pos,position,sizeof(position));
    if(out_ang)memcpy(out_ang,rotation,sizeof(rotation));
    return 1;
}
static int living_player(hxSGEngine* eng,int id,hxSGPlayerView* view){
    (void)eng;(void)id;memset(view,0,sizeof(*view));view->health=100;return 1;
}
static int clear_trace(hxSGEngine* eng,float x,float y,float z,float tx,float ty,float tz,
                       float ax,float ay,float az,float bx,float by,float bz,int mask,
                       float* fraction,float* nx,float* ny,float* nz){
    (void)eng;(void)x;(void)y;(void)z;(void)tx;(void)ty;(void)tz;
    (void)ax;(void)ay;(void)az;(void)bx;(void)by;(void)bz;(void)mask;
    *fraction=1;*nx=*ny=*nz=0;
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
    profile=mode;invalid_fixture=bad;reject_update=reject;writes=complete=errors=0;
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
    if(anim_case==15)imp.entity_key=brush_key;
    vector_lines=0;
    game->init(game,NULL,&imp,"endpoint_fixture",0);
    if(anim_case==17){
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
    printf("SP endpoint fixtures: %d failures\n",failures);return failures?1:0;
}
