#include "helix/game/iserver_game.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern hxServerGame* helix_sgame_create(void);

static int failures, errors, complete, writes, reject_update, invalid_fixture;
static const char* profile;
static int anim_case, played, wrong, removed;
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
    if(anim_case==4){++played;return 1;}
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
static int remove_entity(hxSGEngine* eng,int id){(void)eng;if(id!=100)return 0;++removed;return 1;}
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
    if(anim_case==2 && !strcmp(path,"cod/animation_roots/probe")){
        const float samples[]={1,2,3,0,5,6,7,0};
        *size=sizeof(samples);*out=malloc(*size);if(!*out)return 0;
        memcpy(*out,samples,*size);return 1;
    }
    if(anim_case==2)text=
        "#using_animtree(\"fixture\");main(){e=spawn(\"script_origin\",(0,0,0));"
        "e useAnimTree(#animtree);e animScripted(\"note\",(10,20,30),(0,0,0),%probe);}";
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
}
static void log_message(hxSGEngine* eng,const char* text){(void)eng; if(strstr(text,"GSC"))puts(text);}
static int spawn(hxSGEngine* eng,const char* type,const float* pos){
    (void)eng;if(strcmp(type,"script_origin"))return -1;memcpy(position,pos,sizeof(position));return 100;
}
static int transform(hxSGEngine* eng,int id,const float* pos,const float* ang,float* out_pos,float* out_ang){
    (void)eng;if(id!=100)return 0;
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
    /* A wall blocks every forward hull, independently of stance or width. */
    if(anim_case==4 && tx>x && bx>0){*fraction=0;*nx=-1;}
    return 0;
}
static void run(const char* mode,int bad,int reject){
    hxSGImports imp={0};hxServerGame* game=helix_sgame_create();
    profile=mode;invalid_fixture=bad;reject_update=reject;writes=complete=errors=0;
    memset(position,0,sizeof(position));memset(rotation,0,sizeof(rotation));
    imp.api_version=HELIX_SGAME_API_VERSION;imp.fs_read=read_file;imp.fs_free=release;
    imp.cvar_string=cvar;imp.cvar_set=set_cvar;imp.print=log_message;
    imp.entity_spawn=spawn;imp.entity_transform=transform;
    if(anim_case==2 || anim_case==4){imp.player_view=living_player;imp.trace=clear_trace;}
    if(anim_case){imp.animation_info=clip_info;imp.animation_note=clip_note;imp.entity_animation=play;
        imp.entity_remove=remove_entity;played=wrong=removed=0;}
    check(game!=NULL,"SP module factory");if(!game)return;
    game->init(game,NULL,&imp,"endpoint_fixture",0);
    if(anim_case==5){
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
    printf("SP endpoint fixtures: %d failures\n",failures);return failures?1:0;
}
