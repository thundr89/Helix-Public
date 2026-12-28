main(){
    box=getent("event_box","targetname");
    box thread watch();
    thread verify();
    e=spawn("script_origin",(1,2,3));e setOrigin((10,20,30));e.angles=(0,90,0);p=e LocalToWorldCoords((2,3,4));q=e getOrigin();if(abs(p[0]-7)<0.001 && abs(p[1]-22)<0.001 && abs(p[2]-34)<0.001 && q[0]==10 && q[1]==20 && q[2]==30){println("SP_ENDPOINT_ABI_OK");}else{println("SP_ENDPOINT_ABI_FAIL");}}

watch(){
    self waittill("trigger",actor);
    if(actor==level.player){
        level notify("entered",actor,7);
    }
}
verify(){
    level waittill("entered",actor,code);
    waittillframeend;
    if(actor==level.player && code==7)println("SP_TRIGGER_OK");
}
