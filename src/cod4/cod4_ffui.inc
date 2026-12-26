/* Private IW3 compiled MenuList reader. Included after the shared zone helpers.
 * The output uses Helix's text menu format; IW3 expressions and UIScript remain
 * engine-specific and are deliberately not executed by this asset reader. */
typedef struct UiLocalizedText { char *key,*value; } UiLocalizedText;
typedef struct UiLocalization { UiLocalizedText* entries;unsigned count;struct UiLocalization* materials; } UiLocalization;
static void ui_loc_free(UiLocalization* loc) {
    unsigned i;for(i=0;i<loc->count;i++){free(loc->entries[i].key);free(loc->entries[i].value);}
    free(loc->entries);memset(loc,0,sizeof(*loc));
}
static int ui_loc_store(UiLocalization* loc,const char* key,const char* value) {
    UiLocalizedText* grown;char *k,*v;size_t kn=strlen(key)+1,vn=strlen(value)+1;
    if(loc->count>=100000)return 0;
    k=(char*)malloc(kn);v=(char*)malloc(vn);
    if(!k || !v){free(k);free(v);return 0;}
    memcpy(k,key,kn);memcpy(v,value,vn);
    grown=(UiLocalizedText*)realloc(loc->entries,(loc->count+1u)*sizeof(*grown));
    if(!grown){free(k);free(v);return 0;}
    loc->entries=grown;grown[loc->count].key=k;grown[loc->count].value=v;loc->count++;
    return 1;
}
static const char* ui_loc_text(const UiLocalization* loc,const char* text) {
    unsigned i;
    if(!loc || !text || *text!='@')return text;
    for(i=loc->count;i>0;i--)if(!strcmp(loc->entries[i-1].key,text+1))return loc->entries[i-1].value;
    return text; /* Keep unresolved keys visible for diagnosis. */
}
static const char* ui_string(Cur* c,unsigned ptr) {
    unsigned i,offset;
    if(!ptr)return "";
    if(is_neg(ptr)) {
        const char* value;
        if(!remain(c,1))return NULL;
        value=(const char*)c->d+c->o;
        return xstr(c,ptr)?value:NULL;
    }
    if(!c->virtual_absolute || !c->world_valid || ((ptr-1u)>>28)!=4u)return c->ui_assets>=2?"":NULL;
    offset=(ptr-1u)&0x0fffffffu;
    for(i=0;i<c->world_alloc_n;i++) {
        const WorldAlloc* a=c->world_allocs+i;
        if(a->offset==offset && a->string_offset!=FF_NEG1)return (const char*)c->d+a->string_offset;
    }
    return c->ui_assets>=2?"":NULL;
}
static int ui_keys(Cur* c,unsigned ptr,unsigned depth) {
    const unsigned char* b;
    if(!is_neg(ptr))return 1;
    if(depth>128)return 0;
    world_alloc(c,4,12);
    b=take(c,12);
    return b && xstr(c,rd_u32(b+4)) && ui_keys(c,rd_u32(b+8),depth+1u);
}
typedef struct UiExprToken { unsigned offset,type,kind,value;const char* string; } UiExprToken;
typedef struct UiExprStatement { unsigned offset,count;UiExprToken* tokens; } UiExprStatement;
typedef struct UiExprState {
    UiExprToken* entries;unsigned entry_count,entry_cap;
    UiExprStatement* statements;unsigned count,cap;
} UiExprState;
static void ui_expr_free(Cur* c) {
    unsigned i;UiExprState* e=c->ui_expr;if(!e)return;
    for(i=0;i<e->count;i++)free(e->statements[i].tokens);
    free(e->entries);free(e->statements);free(e);c->ui_expr=NULL;
}
static const UiExprToken* ui_expr_entry(UiExprState* e,unsigned ptr) {
    unsigned lo=0,hi=e->entry_count,offset;
    if(ptr<=1u || ((ptr-1u)>>28)!=4u)return NULL;
    offset=(ptr-1u)&0x0fffffffu;
    while(lo<hi){unsigned m=lo+(hi-lo)/2;if(e->entries[m].offset<offset)lo=m+1;else hi=m;}
    return lo<e->entry_count && e->entries[lo].offset==offset?e->entries+lo:NULL;
}
static int ui_read_statement(Cur* c,const unsigned char* s,const UiExprStatement** result) {
    unsigned n=rd_u32(s),ptr=rd_u32(s+4),i,event,offset;
    const unsigned char* ptrs;UiExprState* e;UiExprStatement decoded;
    static UiExprToken unknown_token={0,2,0,0,NULL};
    static UiExprStatement unknown_statement={0,1,&unknown_token};
    *result=NULL;if(n>4096)return 0;if(!n)return 1;if(!ptr)return 0;
    if(!c->ui_expr){c->ui_expr=(UiExprState*)calloc(1,sizeof(UiExprState));if(!c->ui_expr)return 0;}
    e=c->ui_expr;
    if(!is_neg(ptr)) {
        unsigned lo=0,hi=e->count;
        *result=&unknown_statement;
        if(ptr<=1u || ((ptr-1u)>>28)!=4u)return 1;
        offset=(ptr-1u)&0x0fffffffu;
        while(lo<hi){unsigned m=lo+(hi-lo)/2;if(e->statements[m].offset<offset)lo=m+1;else hi=m;}
        if(lo<e->count && e->statements[lo].offset==offset) {
            if(e->statements[lo].count!=n)return 0;*result=e->statements+lo;
        }
        return 1;
    }
    event=world_alloc(c,4,n*4u);offset=event?c->world_allocs[event-1u].offset:0;
    ptrs=take(c,n*4u);if(!ptrs)return 0;
    decoded.offset=offset;decoded.count=n;decoded.tokens=(UiExprToken*)calloc(n,sizeof(UiExprToken));
    if(!decoded.tokens)return 0;
    for(i=0;i<n;i++) {
        UiExprToken* t=decoded.tokens+i;unsigned p=rd_u32(ptrs+i*4u);
        t->type=2; /* Explicit unresolved token; never fabricate an operand. */
        if(is_neg(p)) {
            const unsigned char* raw;UiExprToken* grown;
            event=world_alloc(c,4,12);raw=take(c,12);if(!raw)goto fail;
            t->offset=event?c->world_allocs[event-1u].offset:0;
            t->type=rd_u32(raw);t->kind=rd_u32(raw+4);t->value=rd_u32(raw+8);
            if(t->type==1 && t->kind==2) {
                t->string=ui_string(c,t->value);
                if(!t->string && is_neg(t->value))goto fail;
                if(!t->string)t->type=2;
            }
            if(e->entry_count==e->entry_cap) {
                unsigned cap=e->entry_cap?e->entry_cap*2:128;if(cap>1000000)goto fail;
                grown=(UiExprToken*)realloc(e->entries,cap*sizeof(*grown));if(!grown)goto fail;
                e->entries=grown;e->entry_cap=cap;
            }
            e->entries[e->entry_count++]=*t;
        } else {
            const UiExprToken* known=ui_expr_entry(e,p);if(known)*t=*known;
        }
    }
    if(e->count==e->cap) {
        unsigned cap=e->cap?e->cap*2:64;UiExprStatement* grown;
        if(cap>100000)goto fail;
        grown=(UiExprStatement*)realloc(e->statements,cap*sizeof(*grown));if(!grown)goto fail;
        e->statements=grown;e->cap=cap;
    }
    e->statements[e->count]=decoded;*result=e->statements+e->count++;return 1;
fail:
    free(decoded.tokens);return 0;
}
static int ui_quote(Buf* out,const char* s);
static int ui_statement_expr(Cur* c,const unsigned char* s,const char** literal,Buf* expression) {
    const UiExprStatement* stmt;unsigned i;char line[64];
    if(literal)*literal=NULL;
    if(!ui_read_statement(c,s,&stmt))return 0;
    if(!stmt)return 1;
    if(literal && stmt->count==2 && stmt->tokens[0].type==0 && stmt->tokens[0].kind==16 &&
       stmt->tokens[1].type==1 && stmt->tokens[1].kind==2)*literal=stmt->tokens[1].string;
    if(!expression)return 1;
    for(i=0;i<stmt->count;i++) {
        const UiExprToken* t=stmt->tokens+i;
        if(t->type==0)snprintf(line,sizeof(line)," op %u",t->kind);
        else if(t->type==1 && t->kind==0)snprintf(line,sizeof(line)," int %d",(int)t->value);
        else if(t->type==1 && t->kind==1) {
            float value;memcpy(&value,&t->value,4);
            if(finite_f(value))snprintf(line,sizeof(line)," float %.9g",value);else snprintf(line,sizeof(line)," unknown 0");
        } else if(t->type==1 && t->kind==2 && t->string) {
            if(!buf_str(expression," string ") || !ui_quote(expression,t->string))return 0;continue;
        } else snprintf(line,sizeof(line)," unknown 0");
        if(!buf_str(expression,line))return 0;
    }
    return 1;
}
static int ui_statement_text(Cur* c,const unsigned char* s,const char** literal) {
    return ui_statement_expr(c,s,literal,NULL);
}
static int ui_statement(Cur* c,const unsigned char* s) {return ui_statement_text(c,s,NULL);}
static int ui_window(Cur* c,const unsigned char* b,const char** name,char* image,unsigned cap,unsigned material_slot) {
    unsigned ptr=rd_u32(b+152),first=c->mat_n;const char *mat=NULL,*mapped;
    *name=ui_string(c,rd_u32(b));
    if(image && cap)image[0]=0;
    if(!*name || !xstr(c,rd_u32(b+52)))return 0;
    if(is_neg(ptr)) {
        if(ptr==FF_NEG2)world_alloc(c,4,4);
        if(!material(c))return 0;
        if(c->mat_n>first) {
            mat=c->mat_names+first*64u;
            if(material_slot)remember_mat_addr(material_slot,mat);
        }
        resolve_world_images(c,0);
    } else if(ptr>1u && ((ptr-1u)>>28)==4u)mat=mat_addr_name((ptr-1u)&0x0fffffffu);
    if(!image || !cap || !mat)return 1;
    mapped=color_image(c->colors,c->color_n,mat);
    if((!mapped || !*mapped) && c->ui_localization && c->ui_localization->materials) {
        UiLocalization* lib=c->ui_localization->materials;unsigned i;
        const char* canonical=*mat==','?mat+1:mat;
        for(i=lib->count;i>0;i--)if(!strcmp(lib->entries[i-1].key,canonical)){mapped=lib->entries[i-1].value;break;}
    }
    if(mapped && *mapped && *mapped!='$')snprintf(image,cap,"images/%s",mapped);
    return 1;
}
static int ui_quote(Buf* out,const char* s) {
    if(!buf_str(out,"\""))return 0;
    for(;*s;s++) {
        char ch=*s;
        if(ch=='"' || ch=='\\') { if(!buf_str(out,"\\"))return 0; }
        if(ch=='\n' || ch=='\r' || ch=='\t')ch=' ';
        if(!buf_add(out,&ch,1))return 0;
    }
    return buf_str(out,"\"");
}
/* Compiled action strings use quoted command names and semicolon separators.
 * Unknown commands are skipped as whole statements, including nested blocks. */
static int ui_action_token(const char** p,const char* end,char* out,unsigned cap) {
    unsigned n=0;int quoted;
    while(*p<end && (unsigned char)**p<=32)(*p)++;
    if(*p==end)return 0;
    quoted=**p=='"';if(quoted)(*p)++;
    while(*p<end) {
        char ch=*(*p)++;
        if(quoted && ch=='"'){out[n]=0;return 1;}
        if(!quoted && (unsigned char)ch<=32){out[n]=0;return 1;}
        if(quoted && ch=='\\' && *p<end)ch=*(*p)++;
        if(n+1>=cap)return -1;
        out[n++]=ch;
    }
    out[n]=0;return quoted?-1:1;
}
static int ui_emit_actions(Buf* out,const char* key,const char* script,const char* menu) {
    const char* p=script;int deferred_profile=0;
    if(!script || !*script)return 1;
    if(!buf_str(out," ") || !buf_str(out,key) || !buf_str(out," {"))return 0;
    while(*p) {
        const char *start=p,*end,*token;
        unsigned depth=0,count=0;int quoted=0,bad=0;
        char args[5][1024],discard[1024];const char* cmd=NULL;
        for(;*p;p++) {
            if(quoted && *p=='\\' && p[1]){p++;continue;}
            if(*p=='"'){quoted=!quoted;continue;}
            if(quoted)continue;
            if(*p=='{')depth++;
            else if(*p=='}'){if(!depth)return 0;depth--;}
            else if(*p==';' && !depth)break;
        }
        if(quoted || depth)return 0;
        end=p;if(*p)p++;token=start;
        while(token<end) {
            int status=ui_action_token(&token,end,count<5?args[count]:discard,1024);
            if(status<0){bad=1;break;}if(!status)break;count++;
        }
        if(bad || !count)continue;
        if(count==2 && !strcmp(args[0],"uiScript")) {
            const char* host=!strcmp(args[1],"quit")?"quit":
                !strcmp(args[1],"StartServer")?"start_server 0":
                !strcmp(args[1],"startServer")?"start_server 0":
                !strcmp(args[1],"leave")?"disconnect":
                !strcmp(args[1],"RefreshServers")?"refresh_servers":
                !strcmp(args[1],"JoinServer")?"join_server":
                !strcmp(args[1],"addPlayerProfiles")?"cod4_profiles_refresh":
                !strcmp(args[1],"createPlayerProfile")?"cod4_profile_create":
                !strcmp(args[1],"loadPlayerProfile")?"cod4_profile_load":
                !strcmp(args[1],"deletePlayerProfile")?"cod4_profile_delete":
                !strcmp(args[1],"selectActivePlayerProfile")?"setfromdvar ui_playerProfileSelected com_playerProfile":NULL;
            if(host){if(!buf_str(out," exec ") || !ui_quote(out,host) || !buf_str(out," ;"))return 0;deferred_profile=1;continue;}
        }
        if(count==2 && !strcmp(args[0],"scriptMenuResponse")) {
            Buf command={0};int ok=buf_str(&command,"menuresponse ") && buf_str(&command,menu) && buf_str(&command," ") && buf_str(&command,args[1]);
            if(ok)ok=buf_str(out," exec ") && ui_quote(out,command.p) && buf_str(out," ;");
            free(command.p);if(!ok)return 0;continue;
        }
        if(deferred_profile && count==2 && (!strcmp(args[0],"close") || !strcmp(args[0],"open"))) {
            Buf command={0};int ok=buf_str(&command,args[0]) && buf_str(&command," ") &&
                ui_quote(&command,!strcmp(args[1],"self")?menu:args[1]);
            if(ok)ok=buf_str(out," exec ") && ui_quote(out,command.p) && buf_str(out," ;");
            free(command.p);if(!ok)return 0;continue;
        }
        if(count==5 && !strcmp(args[0],"uiScript") &&
           (!strcmp(args[1],"openMenuOnDvar") || !strcmp(args[1],"openMenuOnDvarNot") ||
            !strcmp(args[1],"closeMenuOnDvar") || !strcmp(args[1],"closeMenuOnDvarNot"))) {
            Buf command={0},open={0};int ok;
            ok=buf_str(&open,!strncmp(args[1],"close",5)?"close ":"open ") && ui_quote(&open,args[4]) &&
               buf_str(&command,strstr(args[1],"Not")?"exec_if_string_not ":"exec_if_string ") &&
               ui_quote(&command,args[2]) && buf_str(&command," ") && ui_quote(&command,args[3]) &&
               buf_str(&command," ") && ui_quote(&command,open.p);
            if(ok)ok=buf_str(out," exec ") && ui_quote(out,command.p) && buf_str(out," ;");
            free(open.p);free(command.p);if(!ok)return 0;continue;
        }
        if(count==2 && (!strcmp(args[0],"open") || !strcmp(args[0],"close") ||
           !strcmp(args[0],"play") || !strcmp(args[0],"exec") ||
           !strcmp(args[0],"show") || !strcmp(args[0],"hide")))cmd=args[0];
        else if(count==3 && (!strcmp(args[0],"setdvar") || !strcmp(args[0],"setcvar")))cmd="set";
        else if(count==3 && (!strcmp(args[0],"setLocalVarInt") || !strcmp(args[0],"setLocalVarBool") ||
            !strcmp(args[0],"setLocalVarFloat") || !strcmp(args[0],"setLocalVarString")))cmd="setlocal";
        if(count==4) {
            const char* condition=NULL;Buf command={0};int ok;
            char lower[1024];unsigned j;
            snprintf(lower,sizeof(lower),"%s",args[0]);
            for(j=0;lower[j];j++)if(lower[j]>='A' && lower[j]<='Z')lower[j]=(char)(lower[j]-'A'+'a');
            if(!strcmp(lower,"execondvarintvalue"))condition="exec_if_int ";
            else if(!strcmp(lower,"execondvarfloatvalue"))condition="exec_if_float ";
            else if(!strcmp(lower,"execondvarstringvalue"))condition="exec_if_string ";
            if(!condition)continue;
            ok=buf_str(&command,condition) && ui_quote(&command,args[1]) && buf_str(&command," ") &&
               ui_quote(&command,args[2]) && buf_str(&command," ") && ui_quote(&command,args[3]);
            if(ok)ok=buf_str(out," exec ") && ui_quote(out,command.p) && buf_str(out," ;");
            free(command.p);if(!ok)return 0;continue;
        }
        if(!cmd)continue;
        if(!buf_str(out," ") || !buf_str(out,cmd) || !buf_str(out," ") ||
           !ui_quote(out,!strcmp(cmd,"close") && !strcmp(args[1],"self")?menu:args[1]))return 0;
        if(count==3 && (!buf_str(out," ") || !ui_quote(out,args[2])))return 0;
        if(!buf_str(out," ;"))return 0;
    }
    return buf_str(out," }");
}
static unsigned ui_widget_kind(unsigned type) {
    if(type==6 || type==12 || type==13)return type;
    return type==0 || type==4 || type==9 || type==10 || type==11 || type==14 || type==16 || type==17 || type==18?1:0;
}
static void ui_widgets_free(Cur* c) {
    if(c->ui_widgets){ui_loc_free(c->ui_widgets);free(c->ui_widgets);c->ui_widgets=NULL;}
}
/* Reused widget definitions are VIRTUAL allocations, independent of the item.
   Cache translated properties so shared definitions never reread inline strings. */
static int ui_widget(Cur* c,Buf* out,unsigned type,unsigned ptr,int* known) {
    unsigned kind=ui_widget_kind(type),event,offset,i;const unsigned char* b;
    char key[48],line[160];Buf props={0};int ok=0;
    *known=0;if(!ptr)return 1;
    if(!kind)return !is_neg(ptr);
    if(kind==13) {
        const char* value=ui_string(c,ptr);
        if(!value)return 0;
        if(!strcmp(value,"r_mode")){*known=1;return buf_str(out," feeder \"cod4_video_modes\"");}
        return 1;
    }
    if(!is_neg(ptr)) {
        if(ptr<=1u || ((ptr-1u)>>28)!=4u || !c->world_valid || !c->ui_widgets)return 1;
        snprintf(key,sizeof(key),"%u:%x",kind,(ptr-1u)&0x0fffffffu);
        for(i=0;i<c->ui_widgets->count;i++)if(!strcmp(c->ui_widgets->entries[i].key,key)) {
            *known=strstr(c->ui_widgets->entries[i].value," numericRange 1")?2:1;return buf_str(out,c->ui_widgets->entries[i].value);
        }
        return 1;
    }
    event=world_alloc(c,4,kind==6?340:kind==12?392:32);
    offset=event?c->world_allocs[event-1u].offset:0;
    b=take(c,kind==6?340:kind==12?392:32);if(!b)return 0;
    if(kind==12) {
        const char* labels[32];const char* values[32];unsigned count=rd_u32(b+384),strings=rd_u32(b+388);
        int resolved=1;
        if(count>32 || strings>1)goto done;
        for(i=0;i<32;i++) {
            unsigned p=rd_u32(b+i*4u);labels[i]=ui_string(c,p);
            if(!labels[i] && is_neg(p))goto done;
            if(i<count && !labels[i])resolved=0;
        }
        for(i=0;i<32;i++) {
            unsigned p=rd_u32(b+128+i*4u);values[i]=ui_string(c,p);
            if(!values[i] && is_neg(p))goto done;
            if(i<count && strings && !values[i])resolved=0;
        }
        if(!resolved){ok=1;goto done;}
        if(!buf_str(&props," choices {"))goto done;
        for(i=0;i<count;i++) {
            const char* value=values[i];
            if(!strings){float n=rd_f32(b+256+i*4u);if(!finite_f(n))goto done;snprintf(line,sizeof(line),"%.9g",n);value=line;}
            if(!buf_str(&props," ") || !ui_quote(&props,value) || !buf_str(&props," ") ||
               !ui_quote(&props,ui_loc_text(c->ui_localization,labels[i])))goto done;
        }
        if(!buf_str(&props," }"))goto done;
    } else if(kind==6) {
        if(!xstr(c,rd_u32(b+288)))goto done;
        if(is_neg(rd_u32(b+336)) && !material(c))goto done;
        if(finite_f(rd_f32(b+20)) && rd_f32(b+20)>=1 && rd_f32(b+20)<=480) {
            snprintf(line,sizeof(line)," rowHeight %.9g",rd_f32(b+20));if(!buf_str(&props,line))goto done;
        }
    } else {
        float min=rd_f32(b),max=rd_f32(b+4);unsigned chars=rd_u32(b+16);
        if(finite_f(min) && finite_f(max) && max>min) {
            snprintf(line,sizeof(line)," min %.9g max %.9g step 0 numericRange 1",min,max);if(!buf_str(&props,line))goto done;
        }
        if(chars>0 && chars<=4096){snprintf(line,sizeof(line)," maxChars %u",chars);if(!buf_str(&props,line))goto done;}
    }
    if(!props.p && !buf_str(&props," "))goto done;
    if(!c->ui_widgets){c->ui_widgets=(UiLocalization*)calloc(1,sizeof(UiLocalization));if(!c->ui_widgets)goto done;}
    snprintf(key,sizeof(key),"%u:%x",kind,offset);
    if(!ui_loc_store(c->ui_widgets,key,props.p) || !buf_add(out,props.p,props.n))goto done;
    *known=strstr(props.p," numericRange 1")?2:1;ok=1;
done:
    free(props.p);return ok;
}
/* Resolve screen-edge/center anchors into Helix's canonical 640x480 frame.
   Native pixel and inverse-scale modes still require host viewport support. */
static float ui_rect_coord(float position,unsigned align,float extent) {
    if(align==2 || align==7)return position+extent*0.5f;
    if(align==3)return position+extent;
    return position;
}
static int ui_item_relative(Cur* c,Buf* out,unsigned index,const char* menu,float parent_x,float parent_y) {
    const unsigned char* b;
    world_alloc(c,4,372);b=take(c,372);
    const char *name,*text,*action=NULL,*on_focus=NULL,*leave_focus=NULL,*dvar="";
    int widget_known=0;const char* native_type;
    unsigned i,type;
    char line[512],image[128];
    if(!b || !ui_window(c,b,&name,image,sizeof(image),c->world_alloc_n?c->world_allocs[c->world_alloc_n-1u].offset+152u:0))return 0;
    text=ui_string(c,rd_u32(b+224));if(!text)return 0;
    for(i=236;i<=272;i+=4) {
        const char* s=ui_string(c,rd_u32(b+i));if(!s)return 0;
        if(i==252)action=s;
        if(i==260)on_focus=s;
        if(i==264)leave_focus=s;
        if(i==268)dvar=s;
    }
    if(!ui_keys(c,rd_u32(b+276),0) || !xstr(c,rd_u32(b+280)))return 0;
    if(is_neg(rd_u32(b+288)) && !sound_alias(c))return 0;
    type=rd_u32(b+180);
    if(!buf_str(out," itemDef {"))return 0;
    /* IW3 windowDef_t::staticFlags, WINDOW_FLAG_AUTO_WRAPPED. */
    if((rd_u32(b+76)&0x800000u) && !buf_str(out," textWrap 1"))return 0;
    /* Scroll the complete stock row, including its highlight/background layers.
       Tabs, headings, Back and Apply stay outside the content viewport. */
    if(!strcmp(menu,"options_graphics") && ui_rect_coord(rd_f32(b+28),rd_u32(b+44),640)>=246.f &&
       ui_rect_coord(rd_f32(b+32),rd_u32(b+48),480)>=98.f &&
       ui_rect_coord(rd_f32(b+32),rd_u32(b+48),480)<=406.f && rd_f32(b+40)<=22.f &&
       !buf_str(out," scrollable 1"))return 0;
    if(!ui_widget(c,out,type,rd_u32(b+300),&widget_known))return 0;
    /* Emit visibility IR before the remaining item properties; the Helix parser
       accepts item fields in any order. Shared entries keep their decoded strings. */
    for(i=308;i<372;i+=8) {
        const char* literal=NULL;Buf expression={0};int ok;
        ok=ui_statement_expr(c,b+i,i==316?&literal:NULL,(i==308 || i>=332)?&expression:NULL);
        if(ok && expression.n) {
            const char* key=i==308?" iw3Visible {":i==332?" iw3RectX {":i==340?" iw3RectY {":i==348?" iw3RectW {":i==356?" iw3RectH {":" iw3Alpha {";
            ok=buf_str(out,key) && buf_add(out,expression.p,expression.n) && buf_str(out," }");
        }
        free(expression.p);if(!ok)return 0;
        if(literal)text=literal;
    }
    /* Native action equivalents are translated here; IW3-specific commands
       and dynamic widget semantics still require the runtime bridge. */
    if(!buf_str(out," name "))return 0;
    if(*name){if(!ui_quote(out,name))return 0;}
    else {snprintf(line,sizeof(line),"\"item_%u\"",index);if(!buf_str(out,line))return 0;}
    native_type=(action && *action)?"button":*image?"image":"label";
    if(type==6) {
        native_type="listbox";
        if(!strcmp(name,"profilelist")) {
            dvar="ui_playerProfileSelected";
            if(!buf_str(out," feeder \"cod4_profiles\""))return 0;
        } else if(!strcmp(name,"maplist") || !strcmp(name,"maplist_mp") ||
                  !strcmp(menu,"createserver") || !strcmp(menu,"changemap")) {
            dvar="ui_map";
            if(!buf_str(out," feeder \"FEEDER_ALLMAPS\""))return 0;
        } else if(!strcmp(name,"modslist") || !strcmp(menu,"mods_menu")) {
            dvar="ui_modSelected";
            if(!buf_str(out," feeder \"FEEDER_MODS\""))return 0;
        } else if(!strcmp(name,"playerlist") || !strcmp(menu,"kickplayer") || !strcmp(menu,"muteplayer")) {
            dvar="ui_selectedPlayer";
            if(!buf_str(out," feeder \"FEEDER_PLAYER_LIST\""))return 0;
        }
    }
    if(*dvar) {
        if(type==2 || type==3)native_type="checkbox";
        else if(type==11)native_type="multi";
        else if((type==12 || type==13) && widget_known)native_type="multi";
        else if(type==10 && widget_known==2)native_type="slider";
        else if(type==4 || type==9 || type==16 || type==17 || type==18)native_type="editfield";
    }
    snprintf(line,sizeof(line)," type %s rect %.5g %.5g %.5g %.5g text ",
             native_type,ui_rect_coord(rd_f32(b+28),rd_u32(b+44),640)-(ui_rect_coord(0,rd_u32(b+44),640)!=0?parent_x:0),ui_rect_coord(rd_f32(b+32),rd_u32(b+48),480)-(ui_rect_coord(0,rd_u32(b+48),480)!=0?parent_y:0),rd_f32(b+36),rd_f32(b+40));
    if(!buf_str(out,line) || !ui_quote(out,ui_loc_text(c->ui_localization,text)))return 0;
    if(*dvar && (!buf_str(out," cvar ") || !ui_quote(out,!strcmp(dvar,"snd_volume")?"s_volume":dvar)))return 0;
    if(type==11 && !buf_str(out," choices { \"0\" \"No\" \"1\" \"Yes\" }"))return 0;
    if((type==9 || type==17) && !buf_str(out," numeric 1"))return 0;
    if(*image && (!buf_str(out," image ") || !ui_quote(out,image)))return 0;
    snprintf(line,sizeof(line)," iw3TextAlign %u textalign %s textalignx %.5g textaligny %.5g",rd_u32(b+196),(rd_u32(b+196)&3u)==1?"center":(rd_u32(b+196)&3u)==2?"right":"left",rd_f32(b+200),rd_f32(b+204));
    if(!buf_str(out,line))return 0;
    snprintf(line,sizeof(line)," textscale %.5g forecolor %.5g %.5g %.5g %.5g ",rd_f32(b+208),rd_f32(b+88),rd_f32(b+92),rd_f32(b+96),rd_f32(b+100));
    return buf_str(out,line) && ui_emit_actions(out,"action",action,menu) &&
        ui_emit_actions(out,"onFocus",on_focus,menu) && ui_emit_actions(out,"onLeave",leave_focus,menu) && buf_str(out," }\n");
}
static int ui_item(Cur* c,Buf* out,unsigned index,const char* menu) { return ui_item_relative(c,out,index,menu,0,0); }
static int ui_helix_graphics(Buf* out) {
    static const struct {const char* key;const char* label;const char* choices;} rows[]={
#ifdef _WIN32
        {"r_renderer","Renderer","\"vulkan\" \"Vulkan\" \"opengl\" \"OpenGL\" \"opengl33\" \"OpenGL 3.3\" \"d3d9\" \"Direct3D 9\" \"d3d11\" \"Direct3D 11\" \"d3d12\" \"Direct3D 12\" \"software\" \"Software\""},
#else
        {"r_renderer","Renderer","\"vulkan\" \"Vulkan\" \"opengl\" \"OpenGL\" \"opengl33\" \"OpenGL 3.3\" \"software\" \"Software\""},
#endif
        {"r_borderless","Borderless Window",NULL},
        {"r_anisotropy","Anisotropic Filtering","\"0\" \"Off\" \"2\" \"2x\" \"4\" \"4x\" \"8\" \"8x\" \"16\" \"16x\""},
        {"r_pbr","Dynamic PBR Lighting",NULL},
        {"r_aces","ACES Tonemapping",NULL},
        {"r_physical_falloff","Physical Light Falloff",NULL},
        {"r_shadowAtlas","Shadow Atlas",NULL},
        {"r_surfaceDetail","Surface Relief",NULL},
        {"r_bumpScale","Normal Mapping",NULL}
    };
    unsigned i;char line[768];
    for(i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
        snprintf(line,sizeof(line)," itemDef { name hx_%s type multi rect 246 %u 300 20 text \"%s\" cvar \"%s\" scrollable 1 iw3TextAlign 8 textalign left textalignx 0 textscale .33 forecolor .69 .69 .69 1 choices { %s } action { setlocal \"ui_showApply\" \"1\" ; } }\n",
            rows[i].key,428+i*22,rows[i].label,rows[i].key,rows[i].choices?rows[i].choices:"\"0\" \"Off\" \"1\" \"On\"");
        if(!buf_str(out,line))return 0;
    }
    return buf_str(out," scrollRegion 98 404 626\n");
}
static int ui_ingame_menu_allowed(const char* name) {
    static const char* const kAllowed[] = {
        "class", "class_marines", "class_opfor", "initteam_marines", "initteam_opfor",
        "team_marinesopfor", "team_sasopfor", "team_marinesarab", "team_sasarab",
        "changeclass", "changeclass_offline", "changeclass_marines", "changeclass_opfor",
        "changeclass_marines_mw", "changeclass_opfor_mw", "changeclass_sas", "changeclass_arab",
        "endofgame", "popup_unlock", "popup_summary", "popup_unlock_page1", "popup_unlock_page2",
        "callvote", "changemap", "changegametype", "kickplayer", "muteplayer",
        "popup_leavegame", "popup_endgame", "quickmessage", "quickcommands",
        "quickstatements", "quickresponses", "scoreboard"
    };
    unsigned i;
    if (!name || !*name) return 0;
    for (i = 0; i < sizeof(kAllowed) / sizeof(kAllowed[0]); i++) {
        if (strcmp(name, kAllowed[i]) == 0) return 1;
    }
    return 0;
}
static int ui_menu(Cur* c,Buf* out) {
    const unsigned char* b=take(c,284),*items;
    const char* name;
    const char* scripts[3];
    unsigned n,i;
    char line[256];
    Buf dummy={0};
    Buf* dst=out;
    if(!b || !ui_window(c,b,&name,NULL,0,0) || !xstr(c,rd_u32(b+156)))return 0;
    for(i=0;i<3;i++){scripts[i]=ui_string(c,rd_u32(b+196+i*4));if(!scripts[i])return 0;}
    if(!ui_keys(c,rd_u32(b+208),0) || !ui_statement(c,b+212) ||
       !xstr(c,rd_u32(b+220)) || !xstr(c,rd_u32(b+224)) ||
       !ui_statement(c,b+264) || !ui_statement(c,b+272))return 0;
    if(c->ui_assets==4 && !ui_ingame_menu_allowed(name)) dst=&dummy;
    if(!buf_str(dst,"menuDef { name ") || !ui_quote(dst,name)){free(dummy.p);return 0;}
    snprintf(line,sizeof(line)," rect %.5g %.5g %.5g %.5g fullscreen %u codstyle 1 visible 0\n",ui_rect_coord(rd_f32(b+4),rd_u32(b+20),640),ui_rect_coord(rd_f32(b+8),rd_u32(b+24),480),rd_f32(b+12),rd_f32(b+16),rd_u32(b+160));
    if(!buf_str(dst,line)){free(dummy.p);return 0;}
    if(!ui_emit_actions(dst,"onOpen",scripts[0],name) || !ui_emit_actions(dst,"onClose",scripts[1],name) ||
       !ui_emit_actions(dst,"onESC",scripts[2],name) || !buf_str(dst,"\n")){free(dummy.p);return 0;}
    n=rd_u32(b+164);if(n>4096){free(dummy.p);return 0;}
    if(is_neg(rd_u32(b+280))) {
        world_alloc(c,4,n*4u);
        items=take(c,n*4u);if(!items){free(dummy.p);return 0;}
        for(i=0;i<n;i++)if(is_neg(rd_u32(items+i*4u)) && !ui_item_relative(c,dst,i,name,ui_rect_coord(0,rd_u32(b+20),640),ui_rect_coord(0,rd_u32(b+24),480))){free(dummy.p);return 0;}
    }
    if(!strcmp(name,"options_graphics") && !ui_helix_graphics(dst)){free(dummy.p);return 0;}
    if(!strcmp(name,"createserver") && !buf_str(dst,
        " itemDef { name \"cod4_map_preview\" type image rect 380 86 200 150 text \"\" image \"images/loadscreen_mp_backlot.iwi\" cvar \"ui_map\" forecolor 1 1 1 1 "
        "choices { "
        "\"mp_backlot\" \"images/loadscreen_mp_backlot.iwi\" "
        "\"mp_bloc\" \"images/loadscreen_mp_bloc.iwi\" "
        "\"mp_bog\" \"images/loadscreen_mp_bog.iwi\" "
        "\"mp_broadcast\" \"images/loadscreen_mp_broadcast.iwi\" "
        "\"mp_carentan\" \"images/loadscreen_mp_carentan.iwi\" "
        "\"mp_cargoship\" \"images/loadscreen_mp_cargoship.iwi\" "
        "\"mp_citystreets\" \"images/loadscreen_mp_citystreets.iwi\" "
        "\"mp_convoy\" \"images/loadscreen_mp_convoy.iwi\" "
        "\"mp_countdown\" \"images/loadscreen_mp_countdown.iwi\" "
        "\"mp_crash\" \"images/loadscreen_mp_crash.iwi\" "
        "\"mp_crash_snow\" \"images/loadscreen_mp_crash_snow.iwi\" "
        "\"mp_creek\" \"images/loadscreen_mp_creek.iwi\" "
        "\"mp_crossfire\" \"images/loadscreen_mp_crossfire.iwi\" "
        "\"mp_farm\" \"images/loadscreen_mp_farm.iwi\" "
        "\"mp_killhouse\" \"images/loadscreen_mp_killhouse.iwi\" "
        "\"mp_overgrown\" \"images/loadscreen_mp_overgrown.iwi\" "
        "\"mp_pipeline\" \"images/loadscreen_mp_pipeline.iwi\" "
        "\"mp_shipment\" \"images/loadscreen_mp_shipment.iwi\" "
        "\"mp_showdown\" \"images/loadscreen_mp_showdown.iwi\" "
        "\"mp_strike\" \"images/loadscreen_mp_strike.iwi\" "
        "\"mp_vacant\" \"images/loadscreen_mp_vacant.iwi\" "
        "} }\n")){free(dummy.p);return 0;}
    if(!strcmp(name,"quickmessage") && !buf_str(dst,
        " execKey \"1\" { close quickmessage; open quickcommands }\n"
        " execKey \"2\" { close quickmessage; open quickstatements }\n"
        " execKey \"3\" { close quickmessage; open quickresponses }\n")){free(dummy.p);return 0;}
    if(!strcmp(name,"quickcommands") && !buf_str(dst,
        " execKey \"1\" { close quickcommands; mr quickcommands 1 }\n"
        " execKey \"2\" { close quickcommands; mr quickcommands 2 }\n"
        " execKey \"3\" { close quickcommands; mr quickcommands 3 }\n"
        " execKey \"4\" { close quickcommands; mr quickcommands 4 }\n"
        " execKey \"5\" { close quickcommands; mr quickcommands 5 }\n"
        " execKey \"6\" { close quickcommands; mr quickcommands 6 }\n"
        " execKey \"7\" { close quickcommands; mr quickcommands 7 }\n"
        " execKey \"8\" { close quickcommands; mr quickcommands 8 }\n")){free(dummy.p);return 0;}
    if(!strcmp(name,"quickstatements") && !buf_str(dst,
        " execKey \"1\" { close quickstatements; mr quickstatements 1 }\n"
        " execKey \"2\" { close quickstatements; mr quickstatements 2 }\n"
        " execKey \"3\" { close quickstatements; mr quickstatements 3 }\n"
        " execKey \"4\" { close quickstatements; mr quickstatements 4 }\n"
        " execKey \"5\" { close quickstatements; mr quickstatements 5 }\n"
        " execKey \"6\" { close quickstatements; mr quickstatements 6 }\n"
        " execKey \"7\" { close quickstatements; mr quickstatements 7 }\n")){free(dummy.p);return 0;}
    if(!strcmp(name,"quickresponses") && !buf_str(dst,
        " execKey \"1\" { close quickresponses; mr quickresponses 1 }\n"
        " execKey \"2\" { close quickresponses; mr quickresponses 2 }\n"
        " execKey \"3\" { close quickresponses; mr quickresponses 3 }\n"
        " execKey \"4\" { close quickresponses; mr quickresponses 4 }\n"
        " execKey \"5\" { close quickresponses; mr quickresponses 5 }\n"
        " execKey \"6\" { close quickresponses; mr quickresponses 6 }\n")){free(dummy.p);return 0;}
    { int ok = buf_str(dst,"}\n"); free(dummy.p); return ok; }
}
static int ui_list(Cur* c,Buf* out) {
    const unsigned char* b=take(c,12),*menus;
    unsigned n,i;
    if(!b || !xstr(c,rd_u32(b)))return 0;
    n=rd_u32(b+4);if(n>4096)return 0;
    if(!is_neg(rd_u32(b+8)))return 1;
    world_alloc(c,4,n*4u);
    menus=take(c,n*4u);if(!menus)return 0;
    for(i=0;i<n;i++)if(is_neg(rd_u32(menus+i*4u)) && !ui_menu(c,out))return 0;
    return 1;
}

/* Font children must be walked before localized entries in code_post_gfx. */
static int ui_font(Cur* c) {
    const unsigned char* b=take(c,24);unsigned n;
    if(!b || !xstr(c,rd_u32(b)))return 0;
    n=rd_u32(b+8);if(n>65536)return 0;
    /* Inserted TEMP material pointers still reserve a VIRTUAL pointer slot. */
    if(rd_u32(b+12)==FF_NEG2)world_alloc(c,4,4);
    if(is_neg(rd_u32(b+12)) && !material(c))return 0;
    if(rd_u32(b+16)==FF_NEG2)world_alloc(c,4,4);
    if(is_neg(rd_u32(b+16)) && !material(c))return 0;
    if(is_neg(rd_u32(b+20))) {
        world_alloc(c,4,n*24u);if(!take(c,n*24u))return 0;
    }
    return 1;
}
static int ui_localize(Cur* c,Buf* out) {
    const unsigned char* b=take(c,8);const char *value,*name;
    if(!b)return 0;
    value=ui_string(c,rd_u32(b));name=ui_string(c,rd_u32(b+4));
    if(!value || !name || !*name)return 0;
    if(c->ui_localization && !ui_loc_store(c->ui_localization,name,value))return 0;
    return ui_quote(out,name) && buf_str(out," ") && ui_quote(out,value) && buf_str(out,"\n");
}

/* Additional typed children used by the common UI asset zones. */
static int ui_string_table_export(Cur* c,Buf* out) {
    const unsigned char* b,*values;unsigned columns,rows,n,i;const char* name;char line[80];
    world_alloc(c,4,16);
    b=take(c,16);
    if(!b)return 0;
    if(out){name=ui_string(c,rd_u32(b));if(!name)return 0;}
    else {name="";if(!xstr(c,rd_u32(b)))return 0;}
    columns=rd_u32(b+4);rows=rd_u32(b+8);
    if(columns>4096 || rows>100000 || (columns && rows>1000000u/columns))return 0;
    n=columns*rows;if(!is_neg(rd_u32(b+12)))return 1;
    world_alloc(c,4,n*4u);values=take(c,n*4u);if(!values)return 0;
    if(!out){for(i=0;i<n;i++)if(!xstr(c,rd_u32(values+i*4u)))return 0;return 1;}
    if(out){snprintf(line,sizeof(line)," %u %u {\n",columns,rows);if(!buf_str(out,"stringTable ") || !ui_quote(out,name) || !buf_str(out,line))return 0;}
    for(i=0;i<n;i++){
        const char* cell;int mode=c->ui_assets;if(out)c->ui_assets=1;
        cell=ui_string(c,rd_u32(values+i*4u));c->ui_assets=mode;if(!cell)return 0;
        if(out && (!ui_quote(out,cell) || !buf_str(out,(i+1)%columns?" ":"\n")))return 0;
    }
    return !out || buf_str(out,"}\n");
}
static int ui_string_table(Cur* c) {return ui_string_table_export(c,NULL);}
static int ui_named_asset(Cur* c,unsigned size,unsigned extra_string) {
    const unsigned char* b=take(c,size);
    return b && xstr(c,rd_u32(b)) && (!extra_string || xstr(c,rd_u32(b+extra_string)));
}
static int ui_impact_table(Cur* c) {
    const unsigned char* b=take(c,8),*entries;unsigned i;
    /* Serialized table has 12 entries, each with 29 surfaces + 4 flesh variants.
       See OpenAssetTools src/ZoneCode/Game/IW3/XAssets/FxImpactTable.txt. */
    if(!b || !xstr(c,rd_u32(b)))return 0;
    if(!is_neg(rd_u32(b+4)))return 1;
    world_alloc(c,4,12u*33u*4u);
    entries=take(c,12u*33u*4u);if(!entries)return 0;
    for(i=0;i<12u*33u;i++)if(is_neg(rd_u32(entries+i*4u)) && !fx_effect(c))return 0;
    return 1;
}

/* Original layout import with optional localization and native action mapping.
   Dynamic expressions, material bindings and IW3 UIScript remain incomplete. */
static int ui_export_zone(const unsigned char* data,unsigned size,unsigned char** out_buf,unsigned* out_size,int localization,UiLocalization* loc) {
    unsigned char* zone=NULL;
    unsigned zn=0,ns,na,i,asset_base;
    const unsigned char *strings,*assets;
    Cur c={0};Buf out={0},discard={0};int ok=0;
    if(!out_buf || !out_size)return 0;
    *out_buf=NULL;*out_size=0;
    if(!data || size<16 || memcmp(data,"IWffu100",8) || rd_u32(data+8)!=5)return 0;
    if(!inflate_zlib(data+12,size-12,&zone,&zn) || zn<60)goto done;
    c.ui_assets=localization==4?4:(localization>=2?2:1);c.ui_localization=loc;
    c.d=zone;c.n=zn;c.o=60;c.world_tracking=c.world_valid=c.virtual_absolute=1;
    ns=rd_u32(zone+44);na=rd_u32(zone+52);
    if(ns>100000 || !na || na>100000 || !is_neg(rd_u32(zone+56)))goto done;
    if(is_neg(rd_u32(zone+48))) {
        world_alloc(&c,4,ns*4u);
        strings=take(&c,ns*4u);if(!strings)goto done;
        for(i=0;i<ns;i++)if(!xstr(&c,rd_u32(strings+i*4u)))goto done;
    }
    if(!world_alloc(&c,4,na*8u))goto done;
    asset_base=c.world_allocs[c.world_alloc_n-1u].offset;
    assets=take(&c,na*8u);if(!assets)goto done;
    g_inl_n=0;g_mat_addr_n=0;
    for(i=0;i<na;i++) {
        unsigned t=rd_u32(assets+i*8u),ptr=rd_u32(assets+i*8u+4u);
        if(!is_neg(ptr))continue;
        {
        if(t==5) { if(!techset(&c))goto done; }
        else if(t==4) {
            unsigned first=c.mat_n;
            if(!material(&c))goto done;
            if(c.mat_n>first)remember_mat_addr(asset_base+i*8u+4u,c.mat_names+first*64u);
        }
        else if(t==20 && localization!=1) { resolve_world_images(&c,0);if(!ui_list(&c,localization==3?&discard:&out))goto done; }
        else if(t==22 && (localization==1 || localization==3)) { if(!ui_localize(&c,localization==3?&discard:&out))goto done; }
        else if(t==19) { if(!ui_font(&c))goto done; }
        else if(t==7) { if(!sound_alias(&c))goto done; }
        else if(t==6) { if(!image_ptr(&c,ptr))goto done; }
        else if(t==32) { if(!ui_string_table_export(&c,localization==3?&out:NULL))goto done; }
        else if(t==8) { if(!ui_named_asset(&c,72,0))goto done; }
        else if(t==24) { if(!ui_named_asset(&c,4,0))goto done; }
        else if(t==1) { if(!ui_named_asset(&c,44,28))goto done; }
        else if(t==2) { if(!anim_parts(&c))goto done; }
        else if(t==3) { if(!xmodel(&c))goto done; }
        else if(t==17) { if(!light_def(&c))goto done; }
        else if(t==25) { if(!fx_effect(&c))goto done; }
        else if(t==26) { if(!ui_impact_table(&c))goto done; }
        else if(t==23) { if(!weapon_def(&c))goto done; }
        else if(t==31) { if(!raw_file(&c))goto done; }
        else goto done;
        }
    }
    if(localization==2) {
        if(c.o!=c.n)goto done;
        out.n=0;if(out.p)out.p[0]=0;
        for(i=0;i<c.color_n;i++)if(c.colors[i].mat[0] && c.colors[i].mat[0]!=',' && c.colors[i].image[0]) {
            if(!ui_quote(&out,c.colors[i].mat) || !buf_str(&out," ") || !ui_quote(&out,c.colors[i].image) || !buf_str(&out,"\n"))goto done;
            if(loc && loc->materials && !ui_loc_store(loc->materials,c.colors[i].mat,c.colors[i].image))goto done;
        }
    }
    if(localization==3 && c.o!=c.n)goto done;
    if(!out.n)goto done;
    *out_buf=(unsigned char*)out.p;*out_size=out.n;out.p=NULL;ok=1;
done:
    ui_widgets_free(&c);ui_expr_free(&c);
    for(i=0;i<c.prop_n;i++){free(c.props[i].surfs);free(c.props[i].coll);}free(c.props);
    free(discard.p);free(out.p);free(c.world_allocs);free(c.colors);free(c.mat_names);free(zone);
    return ok;
}

int cod4_ff_to_menu_layout(const unsigned char* data,unsigned size,unsigned char** out_buf,unsigned* out_size) {
    return ui_export_zone(data,size,out_buf,out_size,0,NULL);
}
int cod4_ff_to_localization(const unsigned char* data,unsigned size,unsigned char** out_buf,unsigned* out_size) {
    return ui_export_zone(data,size,out_buf,out_size,1,NULL);
}

int cod4_ff_to_localized_menu_layout(const unsigned char* data,unsigned size,
    const unsigned char* localized_data,unsigned localized_size,unsigned char** out_buf,unsigned* out_size) {
    return cod4_ff_to_menu_bundle(data,size,localized_data,localized_size,NULL,0,out_buf,out_size);
}
int cod4_ff_to_menu_bundle(const unsigned char* data,unsigned size,
    const unsigned char* localized_data,unsigned localized_size,
    const Cod4UiZone* shared_zones,unsigned shared_count,unsigned char** out_buf,unsigned* out_size) {
    UiLocalization loc={0},materials={0};unsigned char* scratch=NULL;unsigned scratch_size=0,i;int ok=0;
    if(!out_buf || !out_size)return 0;
    *out_buf=NULL;*out_size=0;
    if(shared_count>32 || (shared_count && !shared_zones))return 0;
    loc.materials=&materials;
    for(i=0;i<shared_count;i++) {
        if(!ui_export_zone(shared_zones[i].data,shared_zones[i].size,&scratch,&scratch_size,2,&loc))goto done;
        free(scratch);scratch=NULL;
    }
    if(!ui_export_zone(localized_data,localized_size,&scratch,&scratch_size,1,&loc))goto done;
    free(scratch);scratch=NULL;
    ok=ui_export_zone(data,size,out_buf,out_size,0,&loc);
done:
    free(scratch);ui_loc_free(&loc);ui_loc_free(&materials);return ok;
}

int cod4_ff_to_ingame_menu_bundle(const unsigned char* data,unsigned size,
    const unsigned char* localized_data,unsigned localized_size,
    const Cod4UiZone* shared_zones,unsigned shared_count,unsigned char** out_buf,unsigned* out_size) {
    UiLocalization loc={0},materials={0};unsigned char* scratch=NULL;unsigned scratch_size=0,i;int ok=0;
    if(!out_buf || !out_size)return 0;
    *out_buf=NULL;*out_size=0;
    if(shared_count>32 || (shared_count && !shared_zones))return 0;
    loc.materials=&materials;
    for(i=0;i<shared_count;i++) {
        if(!ui_export_zone(shared_zones[i].data,shared_zones[i].size,&scratch,&scratch_size,2,&loc))goto done;
        free(scratch);scratch=NULL;
    }
    if(!ui_export_zone(localized_data,localized_size,&scratch,&scratch_size,1,&loc))goto done;
    free(scratch);scratch=NULL;
    ok=ui_export_zone(data,size,out_buf,out_size,4,&loc);
done:
    free(scratch);ui_loc_free(&loc);ui_loc_free(&materials);return ok;
}

int cod4_ff_to_ui_materials(const unsigned char* data,unsigned size,unsigned char** out_buf,unsigned* out_size) {
    return ui_export_zone(data,size,out_buf,out_size,2,NULL);
}

int cod4_ff_to_string_tables(const unsigned char* data,unsigned size,unsigned char** out_buf,unsigned* out_size) {return ui_export_zone(data,size,out_buf,out_size,3,NULL);}

static int surf_is_unused_attachment(const char* weapon_id, const char* mat, const char* img) {
    static const char* const kAttach[] = { "acog", "reflex", "red_dot", "reddot", "eotech", "silencer", "suppressor", "m203", "gp25" };
    int i;
    if (!weapon_id) return 0;
    for (i = 0; i < (int)(sizeof(kAttach) / sizeof(kAttach[0])); ++i) {
        if (strstr(weapon_id, kAttach[i])) continue;
        if ((mat && strstr(mat, kAttach[i])) || (img && strstr(img, kAttach[i])))
            return 1;
    }
    if (!strstr(weapon_id, "m40a3") && !strstr(weapon_id, "r700") &&
        !strstr(weapon_id, "barrett") && !strstr(weapon_id, "dragunov") &&
        !strstr(weapon_id, "m21") && !strstr(weapon_id, "acog")) {
        if ((mat && strstr(mat, "scope")) || (img && strstr(img, "scope")))
            return 1;
    }
    return 0;
}

static void build_hide_bone_mask(const Cod4SkelModel* skel, const char* weapon_id,
                                 uint8_t hide_bone[COD4_SKEL_MAX_BONES]) {
    static const char* const kHideTags[] = {
        "tag_acog", "tag_red_dot", "tag_reflex", "tag_eotech",
        "tag_silencer", "tag_m203", "tag_gp25", "tag_rail", "tag_sight_off"
    };
    unsigned i, roots;
    int is_sniper;
    memset(hide_bone, 0, COD4_SKEL_MAX_BONES);
    if (!skel || !skel->bone_names || !weapon_id) return;
    is_sniper = strstr(weapon_id, "m40a3") || strstr(weapon_id, "r700") ||
                strstr(weapon_id, "barrett") || strstr(weapon_id, "dragunov") ||
                strstr(weapon_id, "m21");
    roots = skel->num_root_bones;
    for (i = 0; i < skel->num_bones && i < COD4_SKEL_MAX_BONES; ++i) {
        const char* bn = skel->bone_names[i];
        int k;
        if (!bn) continue;
        for (k = 0; k < (int)(sizeof(kHideTags) / sizeof(kHideTags[0])); ++k) {
            if (strstr(bn, kHideTags[k])) {
                if (strstr(kHideTags[k], "acog") && strstr(weapon_id, "acog")) continue;
                if (strstr(kHideTags[k], "red_dot") && strstr(weapon_id, "reflex")) continue;
                if (strstr(kHideTags[k], "silencer") && strstr(weapon_id, "silencer")) continue;
                if (strstr(kHideTags[k], "m203") && strstr(weapon_id, "gl")) continue;
                hide_bone[i] = 1;
                break;
            }
        }
        if (!is_sniper && !strstr(weapon_id, "acog") && strstr(bn, "tag_scope"))
            hide_bone[i] = 1;
        /* Propagate hide flag from parent bone to children */
        if (!hide_bone[i] && i >= roots && skel->parent_list) {
            unsigned d = skel->parent_list[i - roots];
            if (d > 0 && d <= i && hide_bone[i - d]) hide_bone[i] = 1;
        }
    }
}

static int emit_xmodel_obj_surfs_skinned(Buf* out, const PropModel* model, unsigned* vbase,
                                         const Cod4SkelXform* world, const Cod4SkelXform* bind,
                                         unsigned num_bones, int posed_camera_space,
                                         const char* filter_weapon_id,
                                         const uint8_t* hide_bone) {
    unsigned srf;
    char line[256], mat[160];
    if (!model || !model->surfs) return 1;
    for (srf = model->lod_first; srf < model->lod_first + model->lod_count && srf < model->surf_n; srf++) {
        const PropSurf* surf = &model->surfs[srf];
        unsigned v, t, base = *vbase;
        float *in_pos = NULL, *in_nrm = NULL, *out_pos = NULL, *out_nrm = NULL;
        int n, skinned = 0;
        if (!surf->vert || !surf->tri || !surf->vc || !surf->tc) continue;
        if (filter_weapon_id && surf_is_unused_attachment(filter_weapon_id, surf->mat_name, surf->image))
            continue;
        if (hide_bone && !surf->deformed && surf->rigid_count > 0 && surf->rigid_lists) {
            unsigned off = (unsigned)surf->rigid_lists[0] | ((unsigned)surf->rigid_lists[1] << 8);
            unsigned bi = off >> COD4_SKEL_BONE_SHIFT;
            if (bi < num_bones && bi < COD4_SKEL_MAX_BONES && hide_bone[bi])
                continue;
        }
        if (surf->image[0]) {
            if (strncmp(surf->image, "images/", 7) == 0 || strncmp(surf->image, "textures/", 9) == 0)
                snprintf(mat, sizeof(mat), "%s", surf->image);
            else
                snprintf(mat, sizeof(mat), "images/%s", surf->image);
            {
                char* star = strchr(mat, '*');
                if (star) *star = 0;
            }
        } else {
            snprintf(mat, sizeof(mat), "images/me_metal_grey01_col");
        }
        n = snprintf(line, sizeof(line), "g surf_%u_%u\nusemtl %s\n", base, srf, mat);
        if (n <= 0 || n >= (int)sizeof(line) || !buf_add(out, line, (unsigned)n)) return 0;

        if (world && bind && num_bones > 0u) {
            in_pos = (float*)malloc((size_t)surf->vc * 3u * sizeof(float));
            in_nrm = (float*)malloc((size_t)surf->vc * 3u * sizeof(float));
            out_pos = (float*)malloc((size_t)surf->vc * 3u * sizeof(float));
            out_nrm = (float*)malloc((size_t)surf->vc * 3u * sizeof(float));
            if (in_pos && in_nrm && out_pos && out_nrm) {
                for (v = 0; v < surf->vc; v++) {
                    const unsigned char* vert = surf->vert + v * 32u;
                    float x = rd_f32(vert), y = rd_f32(vert + 4), z = rd_f32(vert + 8);
                    if (!finite_f(x) || !finite_f(y) || !finite_f(z)) x = y = z = 0.f;
                    in_pos[v * 3u + 0u] = x;
                    in_pos[v * 3u + 1u] = y;
                    in_pos[v * 3u + 2u] = z;
                    unpack_normal(vert + 24, in_nrm + v * 3u);
                }
                skinned = cod4_skel_skin_surface(
                    surf->vc, in_pos, in_nrm,
                    surf->deformed, surf->blend_counts,
                    surf->verts_blend, surf->verts_blend_bytes,
                    surf->rigid_lists, surf->rigid_count,
                    num_bones, world, bind, out_pos, out_nrm);
            }
        }

        for (v = 0; v < surf->vc; v++) {
            const unsigned char* vert = surf->vert + v * 32u;
            float x, y, z, nrm[3];
            float u = half_f((unsigned short)rd_u16(vert + 22));
            float tv = half_f((unsigned short)rd_u16(vert + 20));
            float hx_x, hx_y, hx_z, hx_nx, hx_ny, hx_nz;
            if (skinned) {
                x = out_pos[v * 3u + 0u];
                y = out_pos[v * 3u + 1u];
                z = out_pos[v * 3u + 2u];
                nrm[0] = out_nrm[v * 3u + 0u];
                nrm[1] = out_nrm[v * 3u + 1u];
                nrm[2] = out_nrm[v * 3u + 2u];
            } else {
                x = rd_f32(vert); y = rd_f32(vert + 4); z = rd_f32(vert + 8);
                unpack_normal(vert + 24, nrm);
            }
            if (!finite_f(x) || !finite_f(y) || !finite_f(z)) x = y = z = 0.f;
            if (!finite_f(u)) u = 0.f;
            if (!finite_f(tv)) tv = 0.f;
            /* Map IW3 viewmodel (+X forward, +Y left, +Z up) to Helix
               authored_viewmodel_transform (+X right, +Y up, +Z forward). */
            if (posed_camera_space) {
                hx_x = -y;
                hx_y =  z;
                hx_z =  x;
            } else {
                hx_x = -y + 6.5f;
                hx_y =  z - 6.0f;
                hx_z =  x + 16.0f;
            }
            hx_nx = -nrm[1];
            hx_ny =  nrm[2];
            hx_nz =  nrm[0];
            n = snprintf(line, sizeof(line), "v %.6g %.6g %.6g\nvt %.6g %.6g\nvn %.6g %.6g %.6g\n",
                         (double)hx_x, (double)hx_y, (double)hx_z, (double)u, (double)tv,
                         (double)hx_nx, (double)hx_ny, (double)hx_nz);
            if (n <= 0 || n >= (int)sizeof(line) || !buf_add(out, line, (unsigned)n)) {
                free(in_pos); free(in_nrm); free(out_pos); free(out_nrm);
                return 0;
            }
        }
        free(in_pos); free(in_nrm); free(out_pos); free(out_nrm);

        for (t = 0; t < surf->tc; t++) {
            unsigned a = rd_u16(surf->tri + t * 6u);
            unsigned bv = rd_u16(surf->tri + t * 6u + 2u);
            unsigned cv = rd_u16(surf->tri + t * 6u + 4u);
            if (a >= surf->vc || bv >= surf->vc || cv >= surf->vc || a == bv || bv == cv || a == cv) continue;
            a += base + 1u;
            bv += base + 1u;
            cv += base + 1u;
            /* Reflection (-y, z, x) flips handedness, so keep (a, b, c) winding. */
            n = snprintf(line, sizeof(line), "f %u/%u/%u %u/%u/%u %u/%u/%u\n",
                         a, a, a, bv, bv, bv, cv, cv, cv);
            if (n <= 0 || n >= (int)sizeof(line) || !buf_add(out, line, (unsigned)n)) return 0;
        }
        *vbase += surf->vc;
    }
    return 1;
}

static int emit_xmodel_obj_surfs(Buf* out, const PropModel* model, unsigned* vbase) {
    return emit_xmodel_obj_surfs_skinned(out, model, vbase, NULL, NULL, 0u, 0, NULL, NULL);
}

static void resolve_script_names(const unsigned char* raw_u16, unsigned n,
                                 const char* const* sstr, unsigned ns,
                                 const char** out_names) {
    unsigned i;
    for (i = 0; i < n && i < COD4_SKEL_MAX_BONES; i++) {
        unsigned idx = raw_u16 ? rd_u16(raw_u16 + i * 2u) : 0xFFFFu;
        out_names[i] = (sstr && idx < ns && sstr[idx]) ? sstr[idx] : "";
    }
}

int cod4_ff_viewmodel_to_obj(const unsigned char* data, unsigned int size,
                             const char* gun_model, const char* hands_model,
                             const char* idle_anim,
                             unsigned char** out_buf, unsigned int* out_size) {
    unsigned char* zone = NULL;
    const char** sstr = NULL;
    unsigned zn = 0, ns = 0, na, i, vbase = 0;
    const unsigned char *strings, *assets;
    Cur c = {0};
    Buf out = {0}, discard = {0};
    int ok = 0, gun_idx = -1, hands_idx = -1, knife_idx = -1;
    if (!data || size < 16 || !gun_model || !*gun_model || !out_buf || !out_size) return 0;
    *out_buf = NULL;
    *out_size = 0;
    if (memcmp(data, "IWffu100", 8) != 0 || rd_u32(data + 8) != 5u) return 0;
    if (!inflate_zlib(data + 12, size - 12u, &zone, &zn) || zn < 60u) goto done;
    c.ui_assets = 2;
    c.d = zone; c.n = zn; c.o = 60u;
    c.world_tracking = c.world_valid = c.virtual_absolute = 1;
    c.want_anim = (idle_anim && *idle_anim) ? idle_anim : NULL;
    ns = rd_u32(zone + 44);
    na = rd_u32(zone + 52);
    if (ns > 100000u || !na || na > 100000u || !is_neg(rd_u32(zone + 56))) goto done;
    if (is_neg(rd_u32(zone + 48))) {
        world_alloc(&c, 4, ns * 4u);
        strings = take(&c, ns * 4u);
        if (!strings) goto done;
        sstr = (const char**)calloc(ns ? ns : 1u, sizeof(const char*));
        if (!sstr) goto done;
        for (i = 0; i < ns; i++) {
            unsigned sp = rd_u32(strings + i * 4u);
            if (is_neg(sp) && c.o < c.n) sstr[i] = (const char*)(c.d + c.o);
            if (!xstr(&c, sp)) goto done;
        }
    }
    if (!world_alloc(&c, 4, na * 8u)) goto done;
    assets = take(&c, na * 8u);
    if (!assets) goto done;
    g_inl_n = 0;
    g_mat_addr_n = 0;
    for (i = 0; i < na; i++) {
        unsigned t = rd_u32(assets + i * 8u), ptr = rd_u32(assets + i * 8u + 4u);
        if (!is_neg(ptr)) continue;
        if (t == 3) {
            const char* nm = (c.o + 220u < c.n && is_neg(rd_u32(c.d + c.o)))
                             ? (const char*)(c.d + c.o + 220u) : NULL;
            unsigned before = c.prop_n;
            if (!xmodel(&c)) goto done;
            if (nm && c.prop_n > before) {
                if (strcmp(nm, gun_model) == 0) gun_idx = (int)(c.prop_n - 1u);
                if (hands_model && *hands_model && strcmp(nm, hands_model) == 0) hands_idx = (int)(c.prop_n - 1u);
            }
        } else if (t == 5) { if (!techset(&c)) goto done; }
        else if (t == 4) { if (!material(&c)) goto done; }
        else if (t == 20) { discard.n = 0; if (!ui_list(&c, &discard)) goto done; }
        else if (t == 22) { if (!ui_named_asset(&c, 8, 4)) goto done; }
        else if (t == 19) { if (!ui_font(&c)) goto done; }
        else if (t == 7) { if (!sound_alias(&c)) goto done; }
        else if (t == 6) { if (!image_ptr(&c, ptr)) goto done; }
        else if (t == 32) { if (!ui_string_table(&c)) goto done; }
        else if (t == 8) { if (!ui_named_asset(&c, 72, 0)) goto done; }
        else if (t == 24) { if (!ui_named_asset(&c, 4, 0)) goto done; }
        else if (t == 1) { if (!ui_named_asset(&c, 44, 28)) goto done; }
        else if (t == 2) { if (!anim_parts(&c)) goto done; }
        else if (t == 17) { if (!light_def(&c)) goto done; }
        else if (t == 25) { if (!fx_effect(&c)) goto done; }
        else if (t == 26) { if (!ui_impact_table(&c)) goto done; }
        else if (t == 23) { if (!weapon_def(&c)) goto done; }
        else if (t == 31) { if (!raw_file(&c)) goto done; }
        else goto done;
    }
    if (gun_idx < 0) goto done;

    {
        const PropModel* gun_m = &c.props[gun_idx];
        const PropModel* hands_m = (hands_idx >= 0) ? &c.props[hands_idx] : NULL;
        Cod4AnimFrame0 f0;
        int have_f0 = 0;
        if (c.anim_cap.found && c.anim_cap.bone_names_raw && sstr) {
            const char* anames[COD4_SKEL_MAX_BONES];
            Cod4SkelAnim sa;
            unsigned an = c.anim_cap.bone_count[9];
            if (an > 0u && an <= COD4_SKEL_MAX_BONES) {
                resolve_script_names(c.anim_cap.bone_names_raw, an, sstr, ns, anames);
                memset(&sa, 0, sizeof(sa));
                sa.num_frames = c.anim_cap.num_frames;
                memcpy(sa.bone_count, c.anim_cap.bone_count, 10);
                sa.bone_names = anames;
                sa.data_byte = c.anim_cap.data_byte;       sa.data_byte_len = c.anim_cap.data_byte_len;
                sa.data_short = c.anim_cap.data_short;     sa.data_short_len = c.anim_cap.data_short_len;
                sa.data_int = c.anim_cap.data_int;         sa.data_int_len = c.anim_cap.data_int_len;
                sa.random_short = c.anim_cap.random_short; sa.random_short_len = c.anim_cap.random_short_len;
                sa.random_byte = c.anim_cap.random_byte;   sa.random_byte_len = c.anim_cap.random_byte_len;
                sa.indices = c.anim_cap.indices;           sa.indices_len = c.anim_cap.indices_len;
                have_f0 = cod4_skel_decode_anim_frame0(&sa, &f0);
            }
        }

        if (have_f0 && hands_m && hands_m->num_bones > 0u && hands_m->num_bones <= COD4_SKEL_MAX_BONES &&
            hands_m->bone_names_raw && gun_m->num_bones > 0u && gun_m->num_bones <= COD4_SKEL_MAX_BONES &&
            gun_m->bone_names_raw && sstr) {
            const char* hnames[COD4_SKEL_MAX_BONES];
            const char* gnames[COD4_SKEL_MAX_BONES];
            Cod4SkelModel hskel, gskel;
            Cod4SkelXform hworld[COD4_SKEL_MAX_BONES], hbind[COD4_SKEL_MAX_BONES];
            Cod4SkelXform gworld[COD4_SKEL_MAX_BONES], gbind[COD4_SKEL_MAX_BONES];
            resolve_script_names(hands_m->bone_names_raw, hands_m->num_bones, sstr, ns, hnames);
            resolve_script_names(gun_m->bone_names_raw, gun_m->num_bones, sstr, ns, gnames);
            hskel.num_bones = hands_m->num_bones;
            hskel.num_root_bones = hands_m->num_root_bones;
            hskel.bone_names = hnames;
            hskel.parent_list = hands_m->parent_list;
            hskel.quats = hands_m->quats;
            hskel.trans = hands_m->trans;
            hskel.base_mat = hands_m->base_mat;

            gskel.num_bones = gun_m->num_bones;
            gskel.num_root_bones = gun_m->num_root_bones;
            gskel.bone_names = gnames;
            gskel.parent_list = gun_m->parent_list;
            gskel.quats = gun_m->quats;
            gskel.trans = gun_m->trans;
            gskel.base_mat = gun_m->base_mat;

            if (cod4_skel_compute_pose(&hskel, &f0, NULL, hworld, hbind)) {
                int tag_w = cod4_skel_find_bone(&hskel, "tag_weapon");
                const Cod4SkelXform* graft = (tag_w >= 0) ? &hworld[tag_w] : NULL;
                if (cod4_skel_compute_pose(&gskel, &f0, graft, gworld, gbind)) {
                    uint8_t hide_bone[COD4_SKEL_MAX_BONES];
                    build_hide_bone_mask(&gskel, gun_model, hide_bone);
                    if (!emit_xmodel_obj_surfs_skinned(&out, hands_m, &vbase, hworld, hbind, hskel.num_bones, 1, NULL, NULL)) goto done;
                    if (!emit_xmodel_obj_surfs_skinned(&out, gun_m, &vbase, gworld, gbind, gskel.num_bones, 1, gun_model, hide_bone)) goto done;
                }
            }
        }
        /* Fallback to unskinned gun if skeletal pose unavailable */
        if (!out.n) {
            if (!emit_xmodel_obj_surfs(&out, gun_m, &vbase)) goto done;
        }
    }

    if (!out.n) goto done;
    *out_buf = (unsigned char*)out.p;
    *out_size = out.n;
    out.p = NULL;
    ok = 1;
done:
    free((void*)sstr);
    ui_widgets_free(&c);
    ui_expr_free(&c);
    for (i = 0; i < c.prop_n; i++) { free(c.props[i].surfs); free(c.props[i].coll); }
    free(c.props);
    free(discard.p);
    free(out.p);
    free(c.world_allocs);
    free(c.colors);
    free(c.mat_names);
    free(zone);
    return ok;
}

static int build_skel_anim(const AnimCap* cap, const char* const* sstr, unsigned ns,
                           const char* anames[COD4_SKEL_MAX_BONES], Cod4SkelAnim* out) {
    unsigned an;
    if (!cap || !cap->found || !cap->bone_names_raw || !sstr) return 0;
    an = cap->bone_count[9];
    if (an == 0u || an > COD4_SKEL_MAX_BONES) return 0;
    resolve_script_names(cap->bone_names_raw, an, sstr, ns, anames);
    memset(out, 0, sizeof(*out));
    out->num_frames = cap->num_frames;
    memcpy(out->bone_count, cap->bone_count, 10);
    out->bone_names = anames;
    out->data_byte = cap->data_byte;       out->data_byte_len = cap->data_byte_len;
    out->data_short = cap->data_short;     out->data_short_len = cap->data_short_len;
    out->data_int = cap->data_int;         out->data_int_len = cap->data_int_len;
    out->random_short = cap->random_short; out->random_short_len = cap->random_short_len;
    out->random_byte = cap->random_byte;   out->random_byte_len = cap->random_byte_len;
    out->indices = cap->indices;           out->indices_len = cap->indices_len;
    return 1;
}

static unsigned count_model_tri_verts(const PropModel* model, unsigned num_bones,
                                      const char* filter_weapon_id, const uint8_t* hide_bone) {
    unsigned srf, total = 0u;
    if (!model || !model->surfs) return 0u;
    for (srf = model->lod_first; srf < model->lod_first + model->lod_count && srf < model->surf_n; srf++) {
        const PropSurf* surf = &model->surfs[srf];
        unsigned t;
        if (!surf->vert || !surf->tri || !surf->vc || !surf->tc) continue;
        if (filter_weapon_id && surf_is_unused_attachment(filter_weapon_id, surf->mat_name, surf->image))
            continue;
        if (hide_bone && !surf->deformed && surf->rigid_count > 0 && surf->rigid_lists) {
            unsigned off = (unsigned)surf->rigid_lists[0] | ((unsigned)surf->rigid_lists[1] << 8);
            unsigned bi = off >> COD4_SKEL_BONE_SHIFT;
            if (bi < num_bones && bi < COD4_SKEL_MAX_BONES && hide_bone[bi])
                continue;
        }
        for (t = 0; t < surf->tc; t++) {
            unsigned a = rd_u16(surf->tri + t * 6u);
            unsigned bv = rd_u16(surf->tri + t * 6u + 2u);
            unsigned cv = rd_u16(surf->tri + t * 6u + 4u);
            if (a >= surf->vc || bv >= surf->vc || cv >= surf->vc || a == bv || bv == cv || a == cv) continue;
            total += 3u;
        }
    }
    return total;
}

static void xform_vec3(const Cod4SkelXform* xf, const float v[3], int with_trans, float out[3]) {
    float qx = xf->quat[0], qy = xf->quat[1], qz = xf->quat[2], qw = xf->quat[3];
    float tx = 2.f * (qy * v[2] - qz * v[1]);
    float ty = 2.f * (qz * v[0] - qx * v[2]);
    float tz = 2.f * (qx * v[1] - qy * v[0]);
    out[0] = v[0] + qw * tx + (qy * tz - qz * ty) + (with_trans ? xf->pos[0] : 0.f);
    out[1] = v[1] + qw * ty + (qz * tx - qx * tz) + (with_trans ? xf->pos[1] : 0.f);
    out[2] = v[2] + qw * tz + (qx * ty - qy * tx) + (with_trans ? xf->pos[2] : 0.f);
}

static int emit_knife_obj_collapsed(Buf* out, const PropModel* model, unsigned* vbase,
                                    const Cod4SkelXform* attach) {
    unsigned srf;
    char line[256], mat[160];
    float hx_x = -attach->pos[1], hx_y = attach->pos[2], hx_z = attach->pos[0];
    if (!model || !model->surfs) return 1;
    for (srf = model->lod_first; srf < model->lod_first + model->lod_count && srf < model->surf_n; srf++) {
        const PropSurf* surf = &model->surfs[srf];
        unsigned v, t, base = *vbase;
        int n;
        if (!surf->vert || !surf->tri || !surf->vc || !surf->tc) continue;
        if (surf->image[0]) {
            if (strncmp(surf->image, "images/", 7) == 0 || strncmp(surf->image, "textures/", 9) == 0)
                snprintf(mat, sizeof(mat), "%s", surf->image);
            else
                snprintf(mat, sizeof(mat), "images/%s", surf->image);
            { char* star = strchr(mat, '*'); if (star) *star = 0; }
        } else {
            snprintf(mat, sizeof(mat), "images/knife_col");
        }
        n = snprintf(line, sizeof(line), "g knife_%u_%u\nusemtl %s\n", base, srf, mat);
        if (n <= 0 || n >= (int)sizeof(line) || !buf_add(out, line, (unsigned)n)) return 0;
        for (v = 0; v < surf->vc; v++) {
            const unsigned char* vert = surf->vert + v * 32u;
            float u = half_f((unsigned short)rd_u16(vert + 22));
            float tv = half_f((unsigned short)rd_u16(vert + 20));
            if (!finite_f(u)) u = 0.f;
            if (!finite_f(tv)) tv = 0.f;
            n = snprintf(line, sizeof(line), "v %.6g %.6g %.6g\nvt %.6g %.6g\nvn 0 1 0\n",
                         (double)hx_x, (double)hx_y, (double)hx_z, (double)u, (double)tv);
            if (n <= 0 || n >= (int)sizeof(line) || !buf_add(out, line, (unsigned)n)) return 0;
        }
        for (t = 0; t < surf->tc; t++) {
            unsigned a = rd_u16(surf->tri + t * 6u);
            unsigned bv = rd_u16(surf->tri + t * 6u + 2u);
            unsigned cv = rd_u16(surf->tri + t * 6u + 4u);
            if (a >= surf->vc || bv >= surf->vc || cv >= surf->vc || a == bv || bv == cv || a == cv) continue;
            a += base + 1u; bv += base + 1u; cv += base + 1u;
            n = snprintf(line, sizeof(line), "f %u/%u/%u %u/%u/%u %u/%u/%u\n", a, a, a, bv, bv, bv, cv, cv, cv);
            if (n <= 0 || n >= (int)sizeof(line) || !buf_add(out, line, (unsigned)n)) return 0;
        }
        *vbase += surf->vc;
    }
    return 1;
}

static int append_knife_motion_verts(Buf* out, const PropModel* model,
                                     const Cod4SkelXform* attach, int visible) {
    unsigned srf;
    if (!model || !model->surfs) return 1;
    for (srf = model->lod_first; srf < model->lod_first + model->lod_count && srf < model->surf_n; srf++) {
        const PropSurf* surf = &model->surfs[srf];
        unsigned t;
        if (!surf->vert || !surf->tri || !surf->vc || !surf->tc) continue;
        for (t = 0; t < surf->tc; t++) {
            unsigned idx[3];
            int k;
            idx[0] = rd_u16(surf->tri + t * 6u);
            idx[1] = rd_u16(surf->tri + t * 6u + 2u);
            idx[2] = rd_u16(surf->tri + t * 6u + 4u);
            if (idx[0] >= surf->vc || idx[1] >= surf->vc || idx[2] >= surf->vc ||
                idx[0] == idx[1] || idx[1] == idx[2] || idx[0] == idx[2]) continue;
            for (k = 0; k < 3; k++) {
                float vn[6], p[3], nrm[3], wp[3], wn[3];
                if (visible) {
                    const unsigned char* vert = surf->vert + idx[k] * 32u;
                    p[0] = rd_f32(vert); p[1] = rd_f32(vert + 4); p[2] = rd_f32(vert + 8);
                    if (!finite_f(p[0]) || !finite_f(p[1]) || !finite_f(p[2])) p[0] = p[1] = p[2] = 0.f;
                    unpack_normal(vert + 24, nrm);
                    xform_vec3(attach, p, 1, wp);
                    xform_vec3(attach, nrm, 0, wn);
                } else {
                    wp[0] = attach->pos[0]; wp[1] = attach->pos[1]; wp[2] = attach->pos[2];
                    wn[0] = 0.f; wn[1] = 0.f; wn[2] = 1.f;
                }
                vn[0] = -wp[1]; vn[1] = wp[2]; vn[2] = wp[0];
                vn[3] = -wn[1]; vn[4] = wn[2]; vn[5] = wn[0];
                if (!buf_add(out, (const char*)vn, sizeof(vn))) return 0;
            }
        }
    }
    return 1;
}

static int append_motion_side_ex(Buf* out, const PropModel* model,
                                 const Cod4SkelXform* world, const Cod4SkelXform* bind,
                                 unsigned num_bones, const char* filter_weapon_id,
                                 const uint8_t* hide_bone,
                                 const PropModel* knife_m, const Cod4SkelXform* knife_attach,
                                 int knife_visible) {
    unsigned total = count_model_tri_verts(model, num_bones, filter_weapon_id, hide_bone) +
                     (knife_m ? count_model_tri_verts(knife_m, 0u, NULL, NULL) : 0u);
    unsigned srf;
    uint32_t u = (uint32_t)total;
    if (!buf_add(out, (const char*)&u, 4u)) return 0;
    if (!model || !model->surfs || total == 0u) return 1;
    for (srf = model->lod_first; srf < model->lod_first + model->lod_count && srf < model->surf_n; srf++) {
        const PropSurf* surf = &model->surfs[srf];
        unsigned v, t;
        float *in_pos = NULL, *in_nrm = NULL, *out_pos = NULL, *out_nrm = NULL;
        int skinned = 0;
        if (!surf->vert || !surf->tri || !surf->vc || !surf->tc) continue;
        if (filter_weapon_id && surf_is_unused_attachment(filter_weapon_id, surf->mat_name, surf->image))
            continue;
        if (hide_bone && !surf->deformed && surf->rigid_count > 0 && surf->rigid_lists) {
            unsigned off = (unsigned)surf->rigid_lists[0] | ((unsigned)surf->rigid_lists[1] << 8);
            unsigned bi = off >> COD4_SKEL_BONE_SHIFT;
            if (bi < num_bones && bi < COD4_SKEL_MAX_BONES && hide_bone[bi])
                continue;
        }
        if (world && bind && num_bones > 0u) {
            in_pos = (float*)malloc((size_t)surf->vc * 3u * sizeof(float));
            in_nrm = (float*)malloc((size_t)surf->vc * 3u * sizeof(float));
            out_pos = (float*)malloc((size_t)surf->vc * 3u * sizeof(float));
            out_nrm = (float*)malloc((size_t)surf->vc * 3u * sizeof(float));
            if (in_pos && in_nrm && out_pos && out_nrm) {
                for (v = 0; v < surf->vc; v++) {
                    const unsigned char* vert = surf->vert + v * 32u;
                    float x = rd_f32(vert), y = rd_f32(vert + 4), z = rd_f32(vert + 8);
                    if (!finite_f(x) || !finite_f(y) || !finite_f(z)) x = y = z = 0.f;
                    in_pos[v * 3u + 0u] = x; in_pos[v * 3u + 1u] = y; in_pos[v * 3u + 2u] = z;
                    unpack_normal(vert + 24, in_nrm + v * 3u);
                }
                skinned = cod4_skel_skin_surface(
                    surf->vc, in_pos, in_nrm, surf->deformed, surf->blend_counts,
                    surf->verts_blend, surf->verts_blend_bytes, surf->rigid_lists, surf->rigid_count,
                    num_bones, world, bind, out_pos, out_nrm);
            }
        }
        for (t = 0; t < surf->tc; t++) {
            unsigned idx[3];
            int k;
            idx[0] = rd_u16(surf->tri + t * 6u);
            idx[1] = rd_u16(surf->tri + t * 6u + 2u);
            idx[2] = rd_u16(surf->tri + t * 6u + 4u);
            if (idx[0] >= surf->vc || idx[1] >= surf->vc || idx[2] >= surf->vc ||
                idx[0] == idx[1] || idx[1] == idx[2] || idx[0] == idx[2]) continue;
            for (k = 0; k < 3; k++) {
                float vn[6], x, y, z, nrm[3];
                unsigned vi = idx[k];
                if (skinned) {
                    x = out_pos[vi * 3u + 0u]; y = out_pos[vi * 3u + 1u]; z = out_pos[vi * 3u + 2u];
                    nrm[0] = out_nrm[vi * 3u + 0u]; nrm[1] = out_nrm[vi * 3u + 1u]; nrm[2] = out_nrm[vi * 3u + 2u];
                } else {
                    const unsigned char* vert = surf->vert + vi * 32u;
                    x = rd_f32(vert); y = rd_f32(vert + 4); z = rd_f32(vert + 8);
                    unpack_normal(vert + 24, nrm);
                }
                if (!finite_f(x) || !finite_f(y) || !finite_f(z)) x = y = z = 0.f;
                vn[0] = -y; vn[1] = z; vn[2] = x;
                vn[3] = -nrm[1]; vn[4] = nrm[2]; vn[5] = nrm[0];
                if (!buf_add(out, (const char*)vn, sizeof(vn))) {
                    free(in_pos); free(in_nrm); free(out_pos); free(out_nrm);
                    return 0;
                }
            }
        }
        free(in_pos); free(in_nrm); free(out_pos); free(out_nrm);
    }
    if (knife_m && knife_attach) {
        if (!append_knife_motion_verts(out, knife_m, knife_attach, knife_visible)) return 0;
    }
    return 1;
}

static int append_motion_side(Buf* out, const PropModel* model,
                              const Cod4SkelXform* world, const Cod4SkelXform* bind,
                              unsigned num_bones, const char* filter_weapon_id,
                              const uint8_t* hide_bone) {
    return append_motion_side_ex(out, model, world, bind, num_bones, filter_weapon_id, hide_bone, NULL, NULL, 0);
}

int cod4_ff_viewhand_file(const unsigned char* data, unsigned int size,
                          const char* weapon_id,
                          const char* gun_model, const char* hands_model,
                          const char* const anim_names[9],
                          float ads_fov, int file_kind,
                          unsigned char** out_buf, unsigned int* out_size) {
    unsigned char* zone = NULL;
    const char** sstr = NULL;
    unsigned zn = 0, ns = 0, na, i, vbase = 0;
    const unsigned char *strings, *assets;
    Cur c = {0};
    Buf out = {0}, discard = {0};
    int ok = 0, gun_idx = -1, hands_idx = -1, knife_idx = -1;
    if (!data || size < 16 || !weapon_id || !gun_model || !hands_model || !anim_names || !out_buf || !out_size) return 0;
    *out_buf = NULL; *out_size = 0;
    if (memcmp(data, "IWffu100", 8) != 0 || rd_u32(data + 8) != 5u) return 0;
    if (!inflate_zlib(data + 12, size - 12u, &zone, &zn) || zn < 60u) goto done;
    c.ui_assets = 2;
    c.d = zone; c.n = zn; c.o = 60u;
    c.world_tracking = c.world_valid = c.virtual_absolute = 1;
    for (i = 0; i < 9u; i++) c.want_anims[i] = anim_names[i];
    ns = rd_u32(zone + 44);
    na = rd_u32(zone + 52);
    if (ns > 100000u || !na || na > 100000u || !is_neg(rd_u32(zone + 56))) goto done;
    if (is_neg(rd_u32(zone + 48))) {
        world_alloc(&c, 4, ns * 4u);
        strings = take(&c, ns * 4u);
        if (!strings) goto done;
        sstr = (const char**)calloc(ns ? ns : 1u, sizeof(const char*));
        if (!sstr) goto done;
        for (i = 0; i < ns; i++) {
            unsigned sp = rd_u32(strings + i * 4u);
            if (is_neg(sp) && c.o < c.n) sstr[i] = (const char*)(c.d + c.o);
            if (!xstr(&c, sp)) goto done;
        }
    }
    if (!world_alloc(&c, 4, na * 8u)) goto done;
    c.asset_slot = (c.world_alloc_n > 0) ? (c.world_allocs[c.world_alloc_n - 1u].offset + 4u) : 0u;
    assets = take(&c, na * 8u);
    if (!assets) goto done;
    g_inl_n = 0; g_mat_addr_n = 0;
    for (i = 0; i < na; i++) {
        unsigned t = rd_u32(assets + i * 8u), ptr = rd_u32(assets + i * 8u + 4u);
        if (!is_neg(ptr)) continue;
        if (t == 3) {
            const char* nm = (c.o + 220u < c.n && is_neg(rd_u32(c.d + c.o)))
                             ? (const char*)(c.d + c.o + 220u) : NULL;
            unsigned before = c.prop_n;
            if (!xmodel(&c)) goto done;
            if (nm && c.prop_n > before) {
                if (strcmp(nm, gun_model) == 0) gun_idx = (int)(c.prop_n - 1u);
                if (strcmp(nm, hands_model) == 0) hands_idx = (int)(c.prop_n - 1u);
                if (strcmp(nm, "viewmodel_knife") == 0) knife_idx = (int)(c.prop_n - 1u);
            }
        } else if (t == 5) { if (!techset(&c)) goto done; }
        else if (t == 4) {
            unsigned before = c.mat_n;
            if (!material(&c)) goto done;
            if (c.mat_n > before && c.asset_slot)
                remember_mat_addr(c.asset_slot + i * 8u, c.mat_names + (c.mat_n - 1u) * 64u);
        }
        else if (t == 20) { discard.n = 0; if (!ui_list(&c, &discard)) goto done; }
        else if (t == 22) { if (!ui_named_asset(&c, 8, 4)) goto done; }
        else if (t == 19) { if (!ui_font(&c)) goto done; }
        else if (t == 7) { if (!sound_alias(&c)) goto done; }
        else if (t == 6) { if (!image_ptr(&c, ptr)) goto done; }
        else if (t == 32) { if (!ui_string_table(&c)) goto done; }
        else if (t == 8) { if (!ui_named_asset(&c, 72, 0)) goto done; }
        else if (t == 24) { if (!ui_named_asset(&c, 4, 0)) goto done; }
        else if (t == 1) { if (!ui_named_asset(&c, 44, 28)) goto done; }
        else if (t == 2) { if (!anim_parts(&c)) goto done; }
        else if (t == 17) { if (!light_def(&c)) goto done; }
        else if (t == 25) { if (!fx_effect(&c)) goto done; }
        else if (t == 26) { if (!ui_impact_table(&c)) goto done; }
        else if (t == 23) { if (!weapon_def(&c)) goto done; }
        else if (t == 31) { if (!raw_file(&c)) goto done; }
        else goto done;
    }
    resolve_cross_model_materials(&c);
    if (gun_idx < 0 || hands_idx < 0 || !sstr) goto done;
    {
        const PropModel* gun_m = &c.props[gun_idx];
        const PropModel* hands_m = &c.props[hands_idx];
        const PropModel* knife_m = (knife_idx >= 0) ? &c.props[knife_idx] : NULL;
        const char *hnames[COD4_SKEL_MAX_BONES], *gnames[COD4_SKEL_MAX_BONES], *anames[COD4_SKEL_MAX_BONES];
        Cod4SkelModel hskel, gskel;
        Cod4SkelAnim idle_sa;
        Cod4AnimFrame0 f_idle;
        Cod4SkelXform hworld[COD4_SKEL_MAX_BONES], hbind[COD4_SKEL_MAX_BONES];
        Cod4SkelXform gworld[COD4_SKEL_MAX_BONES], gbind[COD4_SKEL_MAX_BONES];
        Cod4SkelXform ident_xf = {{0.f, 0.f, 0.f}, {0.f, 0.f, 0.f, 1.f}};
        int tag_w, tag_knife;
        if (!hands_m->num_bones || hands_m->num_bones > COD4_SKEL_MAX_BONES || !hands_m->bone_names_raw) goto done;
        if (!gun_m->num_bones || gun_m->num_bones > COD4_SKEL_MAX_BONES || !gun_m->bone_names_raw) goto done;
        resolve_script_names(hands_m->bone_names_raw, hands_m->num_bones, sstr, ns, hnames);
        resolve_script_names(gun_m->bone_names_raw, gun_m->num_bones, sstr, ns, gnames);
        hskel.num_bones = hands_m->num_bones; hskel.num_root_bones = hands_m->num_root_bones;
        hskel.bone_names = hnames; hskel.parent_list = hands_m->parent_list;
        hskel.quats = hands_m->quats; hskel.trans = hands_m->trans; hskel.base_mat = hands_m->base_mat;
        gskel.num_bones = gun_m->num_bones; gskel.num_root_bones = gun_m->num_root_bones;
        gskel.bone_names = gnames; gskel.parent_list = gun_m->parent_list;
        gskel.quats = gun_m->quats; gskel.trans = gun_m->trans; gskel.base_mat = gun_m->base_mat;

        if (!build_skel_anim(&c.anim_caps[0], sstr, ns, anames, &idle_sa) ||
            !cod4_skel_decode_anim_at(&idle_sa, 0.0f, &f_idle)) goto done;
        if (!cod4_skel_compute_pose(&hskel, &f_idle, NULL, hworld, hbind)) goto done;
        tag_w = cod4_skel_find_bone(&hskel, "tag_weapon");
        if (tag_w < 0) tag_w = 0;
        tag_knife = cod4_skel_find_bone(&hskel, "tag_knife_attach");
        if (tag_knife < 0) tag_knife = tag_w;

        if (file_kind == 0) {
            if (!emit_xmodel_obj_surfs_skinned(&out, hands_m, &vbase, hworld, hbind, hskel.num_bones, 1, NULL, NULL)) goto done;
            if (knife_m && !emit_knife_obj_collapsed(&out, knife_m, &vbase, &hworld[tag_knife])) goto done;
        } else if (file_kind == 1) {
            uint8_t hide_bone[COD4_SKEL_MAX_BONES];
            build_hide_bone_mask(&gskel, weapon_id, hide_bone);
            if (!cod4_skel_compute_pose(&gskel, &f_idle, &ident_xf, gworld, gbind)) goto done;
            if (!emit_xmodel_obj_surfs_skinned(&out, gun_m, &vbase, gworld, gbind, gskel.num_bones, 1, weapon_id, hide_bone)) goto done;
        } else if (file_kind == 2) {
            float t12[12], d12[12];
            char line[384];
            int n;
            cod4_skel_xform_to_hx_mat34(&hworld[tag_w], t12);
            n = snprintf(line, sizeof(line),
                         "hands cod4/viewhands/%s/0/hands.obj\n"
                         "gun cod4/viewhands/%s/0/gun.obj\n"
                         "tag %.6g %.6g %.6g %.6g %.6g %.6g %.6g %.6g %.6g %.6g %.6g %.6g\n"
                         "ads_config 0.22 0.22 %.3g 0.2\n",
                         weapon_id, weapon_id,
                         (double)t12[0], (double)t12[1], (double)t12[2],
                         (double)t12[3], (double)t12[4], (double)t12[5],
                         (double)t12[6], (double)t12[7], (double)t12[8],
                         (double)t12[9], (double)t12[10], (double)t12[11],
                         (double)(ads_fov > 1.f ? ads_fov : 55.f));
            if (n <= 0 || !buf_add(&out, line, (unsigned)n)) goto done;
            /* Sample ads_up (slot 1) and ads_down (slot 2) at 5 fractions.
             * Helix expects both ads_up and ads_down to map frac 0.0 = hipfire (identity)
             * to frac 1.0 = full ADS. CoD4 ads_up/ads_down XAnims are sparse/additive
             * overlays on top of idle, so merge animated bones over f_idle and guard
             * against extreme transforms with a clean center-screen iron-sight fallback. */
            {
                int dir;
                for (dir = 0; dir < 2; dir++) {
                    const char* kw = dir == 0 ? "ads_up" : "ads_down";
                    Cod4SkelAnim ads_sa;
                    int have_ads = build_skel_anim(&c.anim_caps[dir == 0 ? 1 : 2], sstr, ns, anames, &ads_sa);
                    int s;
                    for (s = 0; s <= 4; s++) {
                        float frac = (float)s * 0.25f;
                        float anim_t = (dir == 0) ? frac : (1.0f - frac);
                        Cod4SkelXform target_tag = hworld[tag_w];
                        int used_anim = 0;
                        if (have_ads && frac > 0.0f) {
                            Cod4AnimFrame0 fa;
                            if (cod4_skel_decode_anim_at(&ads_sa, anim_t, &fa)) {
                                /* Merge idle bones not overridden by the sparse ADS clip */
                                Cod4AnimFrame0 merged = f_idle;
                                unsigned bi;
                                for (bi = 0; bi < fa.num_bones; bi++) {
                                    unsigned mi;
                                    int replaced = 0;
                                    if (!fa.bone_names[bi]) continue;
                                    for (mi = 0; mi < merged.num_bones; mi++) {
                                        if (merged.bone_names[mi] && strcmp(merged.bone_names[mi], fa.bone_names[bi]) == 0) {
                                            if (fa.has_rot[bi]) {
                                                memcpy(merged.rot[mi], fa.rot[bi], sizeof(fa.rot[bi]));
                                                merged.has_rot[mi] = 1;
                                            }
                                            if (fa.has_trans[bi]) {
                                                memcpy(merged.trans[mi], fa.trans[bi], sizeof(fa.trans[bi]));
                                                merged.has_trans[mi] = 1;
                                            }
                                            replaced = 1;
                                            break;
                                        }
                                    }
                                    if (!replaced && merged.num_bones < COD4_SKEL_MAX_BONES) {
                                        unsigned dst = merged.num_bones++;
                                        merged.bone_names[dst] = fa.bone_names[bi];
                                        merged.has_rot[dst] = fa.has_rot[bi];
                                        memcpy(merged.rot[dst], fa.rot[bi], sizeof(fa.rot[bi]));
                                        merged.has_trans[dst] = fa.has_trans[bi];
                                        memcpy(merged.trans[dst], fa.trans[bi], sizeof(fa.trans[bi]));
                                    }
                                }
                                Cod4SkelXform aw[COD4_SKEL_MAX_BONES], ab[COD4_SKEL_MAX_BONES];
                                if (cod4_skel_compute_pose(&hskel, &merged, NULL, aw, ab)) {
                                    float dx = aw[tag_w].pos[0] - hworld[tag_w].pos[0];
                                    float dy = aw[tag_w].pos[1] - hworld[tag_w].pos[1];
                                    float dz = aw[tag_w].pos[2] - hworld[tag_w].pos[2];
                                    float d2 = dx*dx + dy*dy + dz*dz;
                                    if (d2 > 0.01f && d2 < 225.0f) {
                                        target_tag = aw[tag_w];
                                        used_anim = 1;
                                    }
                                }
                            }
                        }
                        if (!used_anim) {
                            /* Clean center-screen iron sight shift: frac 0 = hipfire, frac 1 = centered */
                            float k = frac * frac * (3.0f - 2.0f * frac);
                            target_tag.pos[0] = hworld[tag_w].pos[0] - 1.5f * k;
                            target_tag.pos[1] = hworld[tag_w].pos[1] * (1.0f - k);
                            target_tag.pos[2] = hworld[tag_w].pos[2] + 2.2f * k;
                        }
                        cod4_skel_delta_to_hx_mat34(&hworld[tag_w], &target_tag, d12);
                        n = snprintf(line, sizeof(line),
                                     "%s %.4g %.6g %.6g %.6g %.6g %.6g %.6g %.6g %.6g %.6g %.6g %.6g %.6g\n",
                                     kw, (double)frac,
                                     (double)d12[0], (double)d12[1], (double)d12[2],
                                     (double)d12[3], (double)d12[4], (double)d12[5],
                                     (double)d12[6], (double)d12[7], (double)d12[8],
                                     (double)d12[9], (double)d12[10], (double)d12[11]);
                        if (n <= 0 || !buf_add(&out, line, (unsigned)n)) goto done;
                    }
                }
            }
        } else if (file_kind == 3) {
            static const struct { const char* name; int slot; float def_dur; } kClips[6] = {
                { "fire",    3, 0.14f },
                { "adsfire", 4, 0.14f },
                { "reload",  5, 2.00f },
                { "melee",   6, 0.45f },
                { "drop",    7, 0.25f },
                { "raise",   8, 0.35f }
            };
            uint8_t hide_bone[COD4_SKEL_MAX_BONES];
            uint32_t clip_cnt = 0u;
            unsigned cnt_off;
            int ci;
            build_hide_bone_mask(&gskel, weapon_id, hide_bone);
            if (!buf_add(&out, "HXVM2\0\0\0", 8u)) goto done;
            cnt_off = out.n;
            if (!buf_add(&out, (const char*)&clip_cnt, 4u)) goto done;
            for (ci = 0; ci < 6; ci++) {
                const AnimCap* ac = &c.anim_caps[kClips[ci].slot];
                Cod4SkelAnim sa;
                char cname[16];
                float dur;
                uint32_t nframes = 8u, fi;
                if (!ac->found || !build_skel_anim(ac, sstr, ns, anames, &sa)) continue;
                clip_cnt++;
                memset(cname, 0, sizeof(cname));
                snprintf(cname, sizeof(cname), "%s", kClips[ci].name);
                dur = (ac->framerate > 1.f && ac->num_frames > 0u)
                      ? ((float)ac->num_frames / ac->framerate) : kClips[ci].def_dur;
                if (dur < 0.05f) dur = kClips[ci].def_dur;
                if (dur > 10.0f) dur = 10.0f;
                if (!buf_add(&out, cname, 16u) ||
                    !buf_add(&out, (const char*)&dur, 4u) ||
                    !buf_add(&out, (const char*)&nframes, 4u)) goto done;
                for (fi = 0; fi < nframes; fi++) {
                    float t = (float)fi / (float)(nframes - 1u);
                    Cod4AnimFrame0 fa, merged;
                    Cod4SkelXform hw[COD4_SKEL_MAX_BONES], hb[COD4_SKEL_MAX_BONES];
                    Cod4SkelXform gw[COD4_SKEL_MAX_BONES], gb[COD4_SKEL_MAX_BONES];
                    float tag12[12];
                    merged = f_idle;
                    if (cod4_skel_decode_anim_at(&sa, t, &fa)) {
                        unsigned bi;
                        for (bi = 0; bi < fa.num_bones; bi++) {
                            unsigned mi;
                            int replaced = 0;
                            if (!fa.bone_names[bi]) continue;
                            for (mi = 0; mi < merged.num_bones; mi++) {
                                if (merged.bone_names[mi] && strcmp(merged.bone_names[mi], fa.bone_names[bi]) == 0) {
                                    if (fa.has_rot[bi]) { memcpy(merged.rot[mi], fa.rot[bi], sizeof(fa.rot[bi])); merged.has_rot[mi] = 1; }
                                    if (fa.has_trans[bi]) { memcpy(merged.trans[mi], fa.trans[bi], sizeof(fa.trans[bi])); merged.has_trans[mi] = 1; }
                                    replaced = 1;
                                    break;
                                }
                            }
                            if (!replaced && merged.num_bones < COD4_SKEL_MAX_BONES) {
                                unsigned dst = merged.num_bones++;
                                merged.bone_names[dst] = fa.bone_names[bi];
                                merged.has_rot[dst] = fa.has_rot[bi];
                                memcpy(merged.rot[dst], fa.rot[bi], sizeof(fa.rot[bi]));
                                merged.has_trans[dst] = fa.has_trans[bi];
                                memcpy(merged.trans[dst], fa.trans[bi], sizeof(fa.trans[bi]));
                            }
                        }
                    }
                    if (!cod4_skel_compute_pose(&hskel, &merged, NULL, hw, hb)) {
                        memcpy(hw, hworld, sizeof(hw)); memcpy(hb, hbind, sizeof(hb));
                    }
                    if (!cod4_skel_compute_pose(&gskel, &merged, &ident_xf, gw, gb)) {
                        memcpy(gw, gworld, sizeof(gw)); memcpy(gb, gbind, sizeof(gb));
                    }
                    cod4_skel_xform_to_hx_mat34(&hw[tag_w], tag12);
                    if (!buf_add(&out, (const char*)tag12, sizeof(tag12))) goto done;
                    if (!append_motion_side_ex(&out, hands_m, hw, hb, hskel.num_bones, NULL, NULL,
                                               knife_m, &hw[tag_knife], (ci == 3) ? 1 : 0)) goto done;
                    if (!append_motion_side(&out, gun_m, gw, gb, gskel.num_bones, weapon_id, hide_bone)) goto done;
                }
            }
            if (out.p && cnt_off + 4u <= out.n) memcpy(out.p + cnt_off, &clip_cnt, 4u);
        }
    }
    if (!out.n) goto done;
    *out_buf = (unsigned char*)out.p;
    *out_size = out.n;
    out.p = NULL;
    ok = 1;
done:
    free((void*)sstr);
    ui_widgets_free(&c);
    ui_expr_free(&c);
    for (i = 0; i < c.prop_n; i++) { free(c.props[i].surfs); free(c.props[i].coll); }
    free(c.props);
    free(discard.p);
    free(out.p);
    free(c.world_allocs);
    free(c.colors);
    free(c.mat_names);
    free(zone);
    return ok;
}

int cod4_ff_xmodel_to_obj(const unsigned char* data, unsigned int size,
                          const char* model_name, const char* companion_name,
                          unsigned char** out_buf, unsigned int* out_size) {
    unsigned char* zone = NULL;
    unsigned zn = 0, ns, na, i, vbase = 0;
    const unsigned char *strings, *assets;
    Cur c = {0};
    Buf out = {0}, discard = {0};
    int ok = 0, found_main = 0;
    if (!data || size < 16 || !model_name || !*model_name || !out_buf || !out_size) return 0;
    *out_buf = NULL;
    *out_size = 0;
    if (memcmp(data, "IWffu100", 8) != 0 || rd_u32(data + 8) != 5u) return 0;
    if (!inflate_zlib(data + 12, size - 12u, &zone, &zn) || zn < 60u) goto done;
    c.ui_assets = 2;
    c.d = zone; c.n = zn; c.o = 60u;
    c.world_tracking = c.world_valid = c.virtual_absolute = 1;
    ns = rd_u32(zone + 44);
    na = rd_u32(zone + 52);
    if (ns > 100000u || !na || na > 100000u || !is_neg(rd_u32(zone + 56))) goto done;
    if (is_neg(rd_u32(zone + 48))) {
        world_alloc(&c, 4, ns * 4u);
        strings = take(&c, ns * 4u);
        if (!strings) goto done;
        for (i = 0; i < ns; i++) if (!xstr(&c, rd_u32(strings + i * 4u))) goto done;
    }
    if (!world_alloc(&c, 4, na * 8u)) goto done;
    assets = take(&c, na * 8u);
    if (!assets) goto done;
    g_inl_n = 0;
    g_mat_addr_n = 0;
    for (i = 0; i < na; i++) {
        unsigned t = rd_u32(assets + i * 8u), ptr = rd_u32(assets + i * 8u + 4u);
        if (!is_neg(ptr)) continue;
        if (t == 3) {
            const char* nm = (c.o + 220u < c.n && is_neg(rd_u32(c.d + c.o)))
                             ? (const char*)(c.d + c.o + 220u) : NULL;
            unsigned before = c.prop_n;
            if (!xmodel(&c)) goto done;
            if (nm && c.prop_n > before) {
                int is_main = strcmp(nm, model_name) == 0;
                int is_comp = companion_name && *companion_name && strcmp(nm, companion_name) == 0;
                if (is_main || is_comp) {
                    if (!emit_xmodel_obj_surfs(&out, &c.props[c.prop_n - 1u], &vbase)) goto done;
                    if (is_main) found_main = 1;
                }
            }
        } else if (t == 5) { if (!techset(&c)) goto done; }
        else if (t == 4) { if (!material(&c)) goto done; }
        else if (t == 20) { discard.n = 0; if (!ui_list(&c, &discard)) goto done; }
        else if (t == 22) { if (!ui_named_asset(&c, 8, 4)) goto done; }
        else if (t == 19) { if (!ui_font(&c)) goto done; }
        else if (t == 7) { if (!sound_alias(&c)) goto done; }
        else if (t == 6) { if (!image_ptr(&c, ptr)) goto done; }
        else if (t == 32) { if (!ui_string_table(&c)) goto done; }
        else if (t == 8) { if (!ui_named_asset(&c, 72, 0)) goto done; }
        else if (t == 24) { if (!ui_named_asset(&c, 4, 0)) goto done; }
        else if (t == 1) { if (!ui_named_asset(&c, 44, 28)) goto done; }
        else if (t == 2) { if (!anim_parts(&c)) goto done; }
        else if (t == 17) { if (!light_def(&c)) goto done; }
        else if (t == 25) { if (!fx_effect(&c)) goto done; }
        else if (t == 26) { if (!ui_impact_table(&c)) goto done; }
        else if (t == 23) { if (!weapon_def(&c)) goto done; }
        else if (t == 31) { if (!raw_file(&c)) goto done; }
        else goto done;
    }
    if (!found_main || !out.n) goto done;
    *out_buf = (unsigned char*)out.p;
    *out_size = out.n;
    out.p = NULL;
    ok = 1;
done:
    ui_widgets_free(&c);
    ui_expr_free(&c);
    for (i = 0; i < c.prop_n; i++) { free(c.props[i].surfs); free(c.props[i].coll); }
    free(c.props);
    free(discard.p);
    free(out.p);
    free(c.world_allocs);
    free(c.colors);
    free(c.mat_names);
    free(zone);
    return ok;
}

void cod4_ff_free_loaded_wavs(Cod4LoadedWav* wavs, unsigned int count) {
    unsigned int i;
    if (!wavs) return;
    for (i = 0; i < count; ++i) free(wavs[i].data);
    free(wavs);
}

int cod4_ff_to_sound_aliases(const unsigned char* data, unsigned int size,
                             unsigned char** out_buf, unsigned int* out_size,
                             Cod4LoadedWav** out_wavs, unsigned int* out_wav_count) {
    unsigned char* zone = NULL;
    unsigned zn = 0, i, sc, ac;
    const unsigned char* assets;
    Cur c;
    Buf out = {0}, discard = {0};
    int ok = 0;
    if (!out_buf || !out_size) return 0;
    *out_buf = NULL; *out_size = 0;
    if (out_wavs) *out_wavs = NULL;
    if (out_wav_count) *out_wav_count = 0;
    if (!data || size < 16u || memcmp(data, "IWffu100", 8) != 0 || rd_u32(data + 8) != 5u) return 0;
    if (!inflate_zlib(data + 12, size - 12u, &zone, &zn) || zn < 64u) { free(zone); return 0; }
    memset(&c, 0, sizeof(c));
    c.d = zone; c.n = zn; c.o = 60u;
    c.world_tracking = c.world_valid = c.virtual_absolute = 1;
    c.sound_csv = &out;
    sc = rd_u32(zone + 44); ac = rd_u32(zone + 52);
    if (sc > 100000u || !ac || ac > 100000u || !is_neg(rd_u32(zone + 56))) goto done;
    if (sc && is_neg(rd_u32(zone + 48))) {
        const unsigned char* sp;
        world_alloc(&c, 4, sc * 4u);
        sp = take(&c, sc * 4u);
        if (!sp) goto done;
        for (i = 0; i < sc; i++) if (!xstr(&c, rd_u32(sp + i * 4u))) goto done;
    }
    world_alloc(&c, 4, ac * 8u);
    assets = take(&c, ac * 8u);
    if (!assets) goto done;
    for (i = 0; i < ac; i++) {
        unsigned t = rd_u32(assets + i * 8u);
        unsigned ptr = rd_u32(assets + i * 8u + 4u);
        if (!is_neg(ptr)) continue;
        if (t == 7) {
            if (!sound_alias(&c)) break;
        } else if (t == 9) {
            const unsigned char* l = take(&c, 44);
            const char* nm = (l && is_neg(rd_u32(l))) ? (const char*)(c.d + c.o) : NULL;
            if (!l || !xstr(&c, rd_u32(l))) break;
            unsigned dlen = rd_u32(l + 12);
            if (is_neg(rd_u32(l + 40))) {
                const unsigned char* pcm = c.d + c.o;
                if (!skip_mul(&c, dlen, 1)) break;
                if (nm && *nm && dlen > 0u) {
                    unsigned char* wav = NULL;
                    unsigned wn = 0;
                    if (pack_loaded_wav(l, pcm, dlen, &wav, &wn)) {
                        if (c.wav_n == c.wav_cap) {
                            unsigned nc = c.wav_cap ? c.wav_cap * 2u : 64u;
                            Cod4LoadedWav* g = (Cod4LoadedWav*)realloc(c.wavs, nc * sizeof(Cod4LoadedWav));
                            if (g) { c.wavs = g; c.wav_cap = nc; }
                        }
                        if (c.wavs && c.wav_n < c.wav_cap) {
                            Cod4LoadedWav* slot = &c.wavs[c.wav_n++];
                            snprintf(slot->name, sizeof(slot->name), "sound/%s", nm);
                            { char* q; for (q = slot->name; *q; ++q) if (*q == '\\') *q = '/'; }
                            slot->data = wav;
                            slot->size = wn;
                        } else {
                            free(wav);
                        }
                    }
                }
            }
        } else if (t == 3) { if (!xmodel(&c)) break; }
        else if (t == 5) { if (!techset(&c)) break; }
        else if (t == 4) { if (!material(&c)) break; }
        else if (t == 20) { discard.n = 0; if (!ui_list(&c, &discard)) break; }
        else if (t == 22) { if (!ui_named_asset(&c, 8, 4)) break; }
        else if (t == 19) { if (!ui_font(&c)) break; }
        else if (t == 6) { if (!image_ptr(&c, ptr)) break; }
        else if (t == 32) { if (!ui_string_table(&c)) break; }
        else if (t == 8) { if (!ui_named_asset(&c, 72, 0)) break; }
        else if (t == 24) { if (!ui_named_asset(&c, 4, 0)) break; }
        else if (t == 1) { if (!ui_named_asset(&c, 44, 28)) break; }
        else if (t == 2) { if (!anim_parts(&c)) break; }
        else if (t == 17) { if (!light_def(&c)) break; }
        else if (t == 25) { if (!fx_effect(&c)) break; }
        else if (t == 26) { if (!ui_impact_table(&c)) break; }
        else if (t == 23) { if (!weapon_def(&c)) break; }
        else if (t == 31) { if (!raw_file(&c)) break; }
        else break;
    }
    if (out.n > 0) {
        *out_buf = (unsigned char*)out.p;
        *out_size = out.n;
        out.p = NULL;
        if (out_wavs && out_wav_count) {
            *out_wavs = c.wavs;
            *out_wav_count = c.wav_n;
            c.wavs = NULL;
            c.wav_n = 0;
        }
        ok = 1;
    }
done:
    ui_widgets_free(&c);
    ui_expr_free(&c);
    for (i = 0; i < c.prop_n; i++) { free(c.props[i].surfs); free(c.props[i].coll); }
    free(c.props);
    cod4_ff_free_loaded_wavs(c.wavs, c.wav_n);
    free(discard.p);
    free(out.p);
    free(c.world_allocs);
    free(c.colors);
    free(c.mat_names);
    free(zone);
    return ok;
}

static int weapon_def_extract(Cur* c, Cod4WeaponRecord* out) {
    static const unsigned short fields[][3]={
        {0,1,0}, /* szInternalName */
        {4,1,0}, /* szDisplayName */
        {8,1,0}, /* szOverlayName */
        {12,16,1}, /* gunXModel */
        {76,1,1}, /* handXModel */
        {80,33,0}, /* szXAnims */
        {212,1,0}, /* szModeName */
        {332,1,2}, /* viewFlashEffect */
        {336,1,2}, /* worldFlashEffect */
        {340,1,4}, /* pickupSound */
        {344,1,4}, /* pickupSoundPlayer */
        {348,1,4}, /* ammoPickupSound */
        {352,1,4}, /* ammoPickupSoundPlayer */
        {356,1,4}, /* projectileSound */
        {360,1,4}, /* pullbackSound */
        {364,1,4}, /* pullbackSoundPlayer */
        {368,1,4}, /* fireSound */
        {372,1,4}, /* fireSoundPlayer */
        {376,1,4}, /* fireLoopSound */
        {380,1,4}, /* fireLoopSoundPlayer */
        {384,1,4}, /* fireStopSound */
        {388,1,4}, /* fireStopSoundPlayer */
        {392,1,4}, /* fireLastSound */
        {396,1,4}, /* fireLastSoundPlayer */
        {400,1,4}, /* emptyFireSound */
        {404,1,4}, /* emptyFireSoundPlayer */
        {408,1,4}, /* meleeSwipeSound */
        {412,1,4}, /* meleeSwipeSoundPlayer */
        {416,1,4}, /* meleeHitSound */
        {420,1,4}, /* meleeMissSound */
        {424,1,4}, /* rechamberSound */
        {428,1,4}, /* rechamberSoundPlayer */
        {432,1,4}, /* reloadSound */
        {436,1,4}, /* reloadSoundPlayer */
        {440,1,4}, /* reloadEmptySound */
        {444,1,4}, /* reloadEmptySoundPlayer */
        {448,1,4}, /* reloadStartSound */
        {452,1,4}, /* reloadStartSoundPlayer */
        {456,1,4}, /* reloadEndSound */
        {460,1,4}, /* reloadEndSoundPlayer */
        {464,1,4}, /* detonateSound */
        {468,1,4}, /* detonateSoundPlayer */
        {472,1,4}, /* nightVisionWearSound */
        {476,1,4}, /* nightVisionWearSoundPlayer */
        {480,1,4}, /* nightVisionRemoveSound */
        {484,1,4}, /* nightVisionRemoveSoundPlayer */
        {488,1,4}, /* altSwitchSound */
        {492,1,4}, /* altSwitchSoundPlayer */
        {496,1,4}, /* raiseSound */
        {500,1,4}, /* raiseSoundPlayer */
        {504,1,4}, /* firstRaiseSound */
        {508,1,4}, /* firstRaiseSoundPlayer */
        {512,1,4}, /* putawaySound */
        {516,1,4}, /* putawaySoundPlayer */
        {520,1,5}, /* bounceSound */
        {524,1,2}, /* viewShellEjectEffect */
        {528,1,2}, /* worldShellEjectEffect */
        {532,1,2}, /* viewLastShotEjectEffect */
        {536,1,2}, /* worldLastShotEjectEffect */
        {540,1,3}, /* reticleCenter */
        {544,1,3}, /* reticleSide */
        {700,16,1}, /* worldModel */
        {764,1,1}, /* worldClipModel */
        {768,1,1}, /* rocketModel */
        {772,1,1}, /* knifeModel */
        {776,1,1}, /* worldKnifeModel */
        {780,1,3}, /* hudIcon */
        {788,1,3}, /* ammoCounterIcon */
        {804,1,0}, /* szAmmoName */
        {812,1,0}, /* szClipName */
        {832,1,0}, /* szSharedAmmoCapName */
        {1072,1,3}, /* overlayMaterial */
        {1076,1,3}, /* overlayMaterialLowRes */
        {1304,1,3}, /* killIcon */
        {1316,1,3}, /* dpadIcon */
        {1340,1,0}, /* szAltWeaponName */
        {1412,1,1}, /* projectileModel */
        {1420,1,2}, /* projExplosionEffect */
        {1428,1,2}, /* projDudEffect */
        {1432,1,4}, /* projExplosionSound */
        {1436,1,4}, /* projDudSound */
        {1704,1,2}, /* projTrailEffect */
        {1732,1,2}, /* projIgnitionEffect */
        {1736,1,4}, /* projIgnitionSound */
        {1900,1,0}, /* aiVsAiAccuracyGraphName */
        {1908,1,6}, /* aiVsAiAccuracyGraphKnots */
        {1916,1,6}, /* originalAiVsAiAccuracyGraphKnots */
        {1904,1,0}, /* aiVsPlayerAccuracyGraphName */
        {1912,1,6}, /* aiVsPlayerAccuracyGraphKnots */
        {1920,1,6}, /* originalAiVsPlayerAccuracyGraphKnots */
        {2012,1,0}, /* szUseHintString */
        {2016,1,0}, /* dropHintString */
        {2036,1,0}, /* szScript */
        {2152,1,0}, /* fireRumble */
        {2156,1,0}, /* meleeImpactRumble */
    };
    const unsigned char* b = take(c, 2168);
    unsigned i, j;
    if (!b) return 0;
    if (out) {
        memset(out, 0, sizeof(*out));
        out->weap_type       = rd_i32(b + 284);
        out->weap_class      = rd_i32(b + 288);
        out->inventory_type  = rd_i32(b + 300);
        out->fire_type       = rd_i32(b + 304);
        out->start_ammo      = rd_i32(b + 800);
        out->max_ammo        = rd_i32(b + 820);
        out->mag_size        = rd_i32(b + 824);
        out->shot_count      = rd_i32(b + 828);
        out->damage          = rd_i32(b + 844);
        out->melee_damage    = rd_i32(b + 852);
        out->fire_time_ms    = rd_i32(b + 876);
        out->reload_ms       = rd_i32(b + 904);
        out->reload_empty_ms = rd_i32(b + 912);
        out->drop_ms         = rd_i32(b + 932);
        out->raise_ms        = rd_i32(b + 936);
        out->fuse_ms         = rd_i32(b + 1004);
        out->ads_fov         = rd_f32(b + 1060);
        out->spread_deg      = rd_f32(b + 1104);
        out->ads_in_ms       = rd_i32(b + 1156);
        out->ads_out_ms      = rd_i32(b + 1160);
        out->proj_speed      = rd_i32(b + 1400);
        out->expl_rad        = rd_i32(b + 1440);
        out->expl_dmg        = rd_i32(b + 1448);
    }
    for (i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
        for (j = 0; j < fields[i][1]; j++) {
            unsigned off = fields[i][0], kind = fields[i][2], ptr = rd_u32(b + off + j * 4u);
            if (kind == 0) {
                if (out && is_neg(ptr)) {
                    char tmp[64];
                    if (stream_str(c, tmp, (int)sizeof(tmp)) && tmp[0]) {
                        if (off == 0) snprintf(out->name, sizeof(out->name), "%s", tmp);
                        else if (off == 4) snprintf(out->display, sizeof(out->display), "%s", tmp);
                        else if (off == 80) {
                            int slot = -1;
                            if (j == 1) slot = 0;       /* idle */
                            else if (j == 31) slot = 1; /* ads_up */
                            else if (j == 32) slot = 2; /* ads_down */
                            else if (j == 3) slot = 3;  /* fire */
                            else if (j == 28) slot = 4; /* ads_fire */
                            else if (j == 9) slot = 5;  /* reload */
                            else if (j == 7) slot = 6;  /* melee */
                            else if (j == 15) slot = 7; /* drop */
                            else if (j == 13) slot = 8; /* raise */
                            if (slot >= 0) snprintf(out->anims[slot], sizeof(out->anims[slot]), "%s", tmp);
                        }
                    }
                }
                if (!xstr(c, ptr)) return 0;
            } else if (kind == 4) {
                if (out && is_neg(ptr) && c->o + 4u < c->n && is_neg(rd_u32(c->d + c->o))) {
                    const char* sn = (const char*)(c->d + c->o + 4u);
                    if (sn[0]) {
                        if (off == 372 || (off == 368 && !out->fire_sound[0]))
                            snprintf(out->fire_sound, sizeof(out->fire_sound), "%s", sn);
                        else if (off == 436 || (off == 432 && !out->reload_sound[0]))
                            snprintf(out->reload_sound, sizeof(out->reload_sound), "%s", sn);
                        else if (off == 444 || (off == 440 && !out->reload_empty_sound[0]))
                            snprintf(out->reload_empty_sound, sizeof(out->reload_empty_sound), "%s", sn);
                        else if (off == 1432)
                            snprintf(out->explosion_sound, sizeof(out->explosion_sound), "%s", sn);
                        else if (off == 412 || (off == 408 && !out->melee_sound[0]))
                            snprintf(out->melee_sound, sizeof(out->melee_sound), "%s", sn);
                    }
                }
                if (!sound_name(c, ptr)) return 0;
            } else if (is_neg(ptr)) {
                if (kind == 1) {
                    if (out && c->o + 220u < c->n && is_neg(rd_u32(c->d + c->o))) {
                        const char* xm = (const char*)(c->d + c->o + 220u);
                        if (xm[0]) {
                            if (off == 12 && j == 0 && !out->gun_xmodel[0])
                                snprintf(out->gun_xmodel, sizeof(out->gun_xmodel), "%s", xm);
                            else if (off == 76 && !out->hand_xmodel[0])
                                snprintf(out->hand_xmodel, sizeof(out->hand_xmodel), "%s", xm);
                        }
                    }
                    if (!xmodel(c)) return 0;
                } else if (kind == 2) {
                    if (!fx_effect(c)) return 0;
                } else if (kind == 3) {
                    if (out && off == 1072 && c->o + 80u < c->n && is_neg(rd_u32(c->d + c->o))) {
                        const char* mn = (const char*)(c->d + c->o + 80u);
                        if (mn[0]) snprintf(out->scope_material, sizeof(out->scope_material), "%s", mn);
                    }
                    if (!material(c)) return 0;
                } else if (kind == 5) {
                    const unsigned char* a;
                    unsigned k;
                    world_alloc(c, 4, 29u * 4u);
                    a = take(c, 29u * 4u);
                    if (!a) return 0;
                    for (k = 0; k < 29; k++) if (!sound_name(c, rd_u32(a + k * 4u))) return 0;
                } else {
                    unsigned count = rd_u32(b + ((off == 1908u || off == 1916u) ? 1924u : 1928u));
                    world_alloc(c, 4, count * 8u);
                    if (!skip_mul(c, count, 8)) return 0;
                }
            }
        }
    }
    return 1;
}

void cod4_ff_free_weapons(Cod4WeaponRecord* weapons) {
    free(weapons);
}

int cod4_ff_to_weapons(const unsigned char* data, unsigned int size,
                       Cod4WeaponRecord** out_weapons, unsigned int* out_count) {
    unsigned char* zone = NULL;
    unsigned zn = 0, ns, na, i;
    const unsigned char* assets;
    Cur c;
    Buf discard = {0};
    Cod4WeaponRecord* list = NULL;
    unsigned list_n = 0, list_cap = 0;
    int ok = 0;
    if (!data || size < 16u || !out_weapons || !out_count) return 0;
    *out_weapons = NULL; *out_count = 0;
    if (memcmp(data, "IWffu100", 8) != 0 || rd_u32(data + 8) != 5u) return 0;
    if (!inflate_zlib(data + 12, size - 12u, &zone, &zn) || zn < 64u) { free(zone); return 0; }
    memset(&c, 0, sizeof(c));
    c.d = zone; c.n = zn; c.o = 60u;
    c.world_tracking = c.world_valid = c.virtual_absolute = 1;
    ns = rd_u32(zone + 44);
    na = rd_u32(zone + 52);
    if (ns > 200000u || !na || na > 200000u || !is_neg(rd_u32(zone + 56))) goto done;
    if (ns > 0 && is_neg(rd_u32(zone + 48))) {
        const unsigned char* sp_arr;
        if (!world_alloc(&c, 4, ns * 4u)) goto done;
        sp_arr = take(&c, ns * 4u);
        if (!sp_arr) goto done;
        for (i = 0; i < ns; i++) if (!xstr(&c, rd_u32(sp_arr + i * 4u))) goto done;
    }
    if (!world_alloc(&c, 4, na * 8u)) goto done;
    assets = take(&c, na * 8u);
    if (!assets) goto done;
    g_inl_n = 0;
    g_mat_addr_n = 0;
    for (i = 0; i < na; i++) {
        unsigned t = rd_u32(assets + i * 8u), ptr = rd_u32(assets + i * 8u + 4u);
        if (!is_neg(ptr)) continue;
        if (t == 23) {
            Cod4WeaponRecord rec;
            if (!weapon_def_extract(&c, &rec)) break;
            if (rec.name[0]) {
                if (list_n >= list_cap) {
                    unsigned nc = list_cap ? list_cap * 2u : 64u;
                    Cod4WeaponRecord* nl = (Cod4WeaponRecord*)realloc(list, nc * sizeof(Cod4WeaponRecord));
                    if (!nl) goto done;
                    list = nl; list_cap = nc;
                }
                list[list_n++] = rec;
            }
        }
        else if (t == 3) { if (!xmodel(&c)) break; }
        else if (t == 5) { if (!techset(&c)) break; }
        else if (t == 4) { if (!material(&c)) break; }
        else if (t == 20) { discard.n = 0; if (!ui_list(&c, &discard)) break; }
        else if (t == 22) { if (!ui_named_asset(&c, 8, 4)) break; }
        else if (t == 19) { if (!ui_font(&c)) break; }
        else if (t == 7) { if (!sound_alias(&c)) break; }
        else if (t == 6) { if (!image_ptr(&c, ptr)) break; }
        else if (t == 32) { if (!ui_string_table(&c)) break; }
        else if (t == 8) { if (!ui_named_asset(&c, 72, 0)) break; }
        else if (t == 24) { if (!ui_named_asset(&c, 4, 0)) break; }
        else if (t == 1) { if (!ui_named_asset(&c, 44, 28)) break; }
        else if (t == 2) { if (!anim_parts(&c)) break; }
        else if (t == 17) { if (!light_def(&c)) break; }
        else if (t == 25) { if (!fx_effect(&c)) break; }
        else if (t == 26) { if (!ui_impact_table(&c)) break; }
        else if (t == 31) { if (!raw_file(&c)) break; }
        else break;
    }
    if (list_n > 0) {
        *out_weapons = list;
        *out_count = list_n;
        list = NULL;
        ok = 1;
    }
done:
    free(list);
    ui_widgets_free(&c);
    ui_expr_free(&c);
    for (i = 0; i < c.prop_n; i++) { free(c.props[i].surfs); free(c.props[i].coll); }
    free(c.props);
    free(discard.p);
    free(c.world_allocs);
    free(c.colors);
    free(c.mat_names);
    free(zone);
    return ok;
}
