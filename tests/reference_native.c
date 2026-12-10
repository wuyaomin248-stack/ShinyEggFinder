/* Exercise production lifecycle, scheduling, optional services, parsing and drawing. */
#include "../plugin.c"
#include <assert.h>
static Context *ctx;
static CabbirdTaskCallbackV1 pending;
static void *pending_user;
static unsigned writes,cancels,releases,runtime_calls,draws,lines,ui_rows;
static int successful_runtime,last_mode,transient_runtime_error;
static int edit_during_write,window_open=1,overlay_failure,with_optional,bad_player;
static char last_doc[256];
static CabbirdStatusV1 CABBIRD_CALL release_(void *u,Handle h){(void)u;assert(h.id);++releases;return status(0,NULL);}
static void CABBIRD_CALL log_(void *u,uint32_t level,CabbirdStringViewV1 s){(void)u;(void)level;assert(s.size);}
static CabbirdStatusV1 CABBIRD_CALL runtime_(void *u,CabbirdIl2CppCallbackV1 fn,void *p){(void)u;(void)fn;++runtime_calls;Context *c=p;last_mode=c->reply[0];if(successful_runtime){strcpy(c->reply,"response");return status(0,NULL);}if(transient_runtime_error)snprintf(c->bridge.error,sizeof(c->bridge.error),"LuaManager signature unavailable");return status(2,"not ready");}
static CabbirdStatusV1 CABBIRD_CALL player_(void *u,CabbirdUnityPlayerSnapshotV1 *p){(void)u;p->flags=CABBIRD_UNITY_PLAYER_V1_VALID;p->position[0]=bad_player?NAN:0;return status(0,NULL);}
static CabbirdStatusV1 CABBIRD_CALL write_(void *u,CabbirdStringViewV1 id,uint32_t v,CabbirdByteSpanV1 doc){
    (void)u;assert(id.size==strlen(SETTINGS)&&v==1&&doc.size<sizeof(last_doc));
    memcpy(last_doc,doc.data,doc.size);last_doc[doc.size]=0;++writes;
    if(edit_during_write){edit_during_write=0;Settings s=ctx->settings;s.markers=0;change(ctx,s);}
    return status(0,NULL);
}
static CabbirdStatusV1 CABBIRD_CALL schedule_(void *u,uint32_t ms,CabbirdTaskCallbackV1 fn,void *p,Handle *h){(void)u;assert(ms==0&&!pending);pending=fn;pending_user=p;h->id=99;return status(0,NULL);}
static CabbirdStatusV1 CABBIRD_CALL cancel_(void *u,Handle h){(void)u;(void)h;pending=NULL;++cancels;return status(0,NULL);}
static void drain(void){assert(pending);CabbirdTaskCallbackV1 fn=pending;void *u=pending_user;pending=NULL;fn(u,(Handle){0});}
static CabbirdStatusV1 CABBIRD_CALL register_(void *u,const CabbirdWindowSpecV1 *s,Handle *h){(void)u;assert(s->id.size);h->id=1;return status(0,NULL);}
static CabbirdStatusV1 CABBIRD_CALL subscribe_(void *u,CabbirdUnityOverlayDrawCallbackV1 fn,void *p,Handle *h){(void)u;(void)fn;(void)p;if(overlay_failure)return status(2,NULL);h->id=2;return status(0,NULL);}
static CabbirdStatusV1 CABBIRD_CALL begin_(void *u,Handle h,uint32_t f,int32_t *show){(void)u;(void)h;(void)f;*show=window_open;return status(0,NULL);}
static CabbirdStatusV1 CABBIRD_CALL end_(void *u,Handle h){(void)u;(void)h;return status(0,NULL);}
static int CABBIRD_CALL button_(void *u,CabbirdStringViewV1 s,float x,float y,int enabled){(void)u;(void)x;(void)y;(void)enabled;assert(!strstr(s.data,"F10")&&!strstr(s.data,"Check"));return 0;}
static int CABBIRD_CALL checkbox_(void *u,CabbirdStringViewV1 s,int *v){(void)u;(void)v;assert(!strstr(s.data,"Candidate")&&!strstr(s.data,"Unknown"));return 0;}
static void CABBIRD_CALL same_(void *u,float x,float y){(void)u;(void)x;(void)y;}
static void CABBIRD_CALL empty_(void *u){(void)u;}
static void CABBIRD_CALL ui_text_(void *u,CabbirdStringViewV1 s){
    (void)u;assert(!strstr(s.data,"affix")&&!strstr(s.data,"Before pickup")&&!strstr(s.data,"Bag"));
    if(s.size>4&&!memcmp(s.data,"egg-",4))++ui_rows;
}
static CabbirdStatusV1 CABBIRD_CALL translate_(void *u,CabbirdStringViewV1 key,CabbirdStringViewV1 fallback,const CabbirdStringViewV1 *args,size_t n,char *out,size_t *cap){
    (void)u;(void)key;(void)args;(void)n;assert(fallback.size<*cap);memcpy(out,fallback.data,fallback.size);out[fallback.size]=0;*cap=fallback.size;return status(0,NULL);
}
static CabbirdStatusV1 CABBIRD_CALL schema_(void *u,CabbirdStringViewV1 id,uint32_t v,CabbirdByteSpanV1 s,Handle *h){(void)u;(void)id;assert(v==1&&s.size);h->id=3;return status(0,NULL);}
static int stored_config;
static CabbirdStatusV1 CABBIRD_CALL read_(void *u,CabbirdStringViewV1 id,uint32_t *v,CabbirdMutableByteSpanV1 b,size_t *n){
    (void)u;(void)id;if(!stored_config)return status(CABBIRD_STATUS_V1_NOT_FOUND,NULL);
    const char *s="{\"markers\":false,\"refresh\":true,\"potential\":false,\"unknown\":true}";assert(strlen(s)<b.size);memcpy(b.data,s,strlen(s));*n=strlen(s);*v=1;return status(0,NULL);
}
static CabbirdCoreServiceV1 core;
static CabbirdConfigServiceV1 config;
static CabbirdSchedulerServiceV1 scheduler;
static CabbirdWindowServiceV1 windows;
static CabbirdUnityOverlayServiceV1 overlays;
static CabbirdUnityPlayerServiceV1 player;
static CabbirdLocalizationServiceV1 locale;
static CabbirdIl2CppServiceV1 runtime;
static CabbirdUiServiceV1 ui;
static CabbirdJsonServiceV1 json;
static CabbirdStatusV1 CABBIRD_CALL query_(void *u,CabbirdStringViewV1 id,uint32_t v,const void **out){
    (void)u;assert(v==1);*out=NULL;
#define SERVICE(name,field) if(!strcmp(id.data,name)){*out=&field;return status(0,NULL);}
    SERVICE(CABBIRD_CORE_SERVICE_V1_ID,core) SERVICE(CABBIRD_CONFIG_SERVICE_V1_ID,config)
    SERVICE(CABBIRD_SCHEDULER_SERVICE_V1_ID,scheduler) SERVICE(CABBIRD_WINDOW_SERVICE_V1_ID,windows)
    SERVICE(CABBIRD_LOCALIZATION_SERVICE_V1_ID,locale) SERVICE(CABBIRD_IL2CPP_SERVICE_V1_ID,runtime)
    SERVICE(CABBIRD_UI_SERVICE_V1_ID,ui) SERVICE(CABBIRD_JSON_SERVICE_V1_ID,json)
    if(with_optional){SERVICE(CABBIRD_UNITY_OVERLAY_SERVICE_V1_ID,overlays) SERVICE(CABBIRD_UNITY_PLAYER_SERVICE_V1_ID,player)}
#undef SERVICE
    return status(2,NULL);
}
/* Independent JSON service tokens exercise the production validation boundary. */
enum { DOC=1,ROWS,ITEM,SCHEMA,MAP,SCANNING,DONE,TOTAL,EXCLUDED,CONSIDERED,ID,NAME,COLOR,X,Y,Z,MARKER_SETTING,REFRESH_SETTING };
static int json_scanning;
static double json_id=201,json_color=0x459bff,json_x=1,json_map=100;
static size_t row_count=1;
static CabbirdStatusV1 CABBIRD_CALL parse_(void *u,CabbirdStringViewV1 s,Handle *h){(void)u;(void)s;h->id=DOC;return status(0,NULL);}
static CabbirdStatusV1 CABBIRD_CALL find_(void *u,Handle h,CabbirdStringViewV1 s,Handle *out){
    (void)u;(void)h;static const char *names[]={"","","rows","","schema","map","scanning","done","total","excluded","considered","id","name","color","x","y","z","markers","refresh"};
    for(size_t i=2;i<sizeof(names)/sizeof(*names);i++)if(strlen(names[i])==s.size&&!memcmp(names[i],s.data,s.size)){out->id=i;return status(0,NULL);}
    return status(CABBIRD_STATUS_V1_NOT_FOUND,NULL);
}
static CabbirdStatusV1 CABBIRD_CALL size_(void *u,Handle h,size_t *n){(void)u;assert(h.id==ROWS);*n=row_count;return status(0,NULL);}
static CabbirdStatusV1 CABBIRD_CALL item_(void *u,Handle h,size_t i,Handle *out){(void)u;(void)i;assert(h.id==ROWS);out->id=ITEM;return status(0,NULL);}
static CabbirdStatusV1 CABBIRD_CALL boolean_(void *u,Handle h,int32_t *out){(void)u;if(h.id==SCANNING)*out=json_scanning;else if(h.id==MARKER_SETTING)*out=0;else if(h.id==REFRESH_SETTING)*out=1;else return status(1,NULL);return status(0,NULL);}
static CabbirdStatusV1 CABBIRD_CALL number_(void *u,Handle h,double *out){
    (void)u;switch(h.id){case SCHEMA:*out=2;break;case MAP:*out=json_map;break;case DONE:*out=128;break;case TOTAL:*out=1000;break;case EXCLUDED:*out=1;break;case CONSIDERED:*out=2;break;case ID:*out=json_id;break;case COLOR:*out=json_color;break;case X:*out=json_x;break;case Y:case Z:*out=0;break;default:return status(1,NULL);}return status(0,NULL);
}
static CabbirdStatusV1 CABBIRD_CALL string_(void *u,Handle h,char *out,size_t *n){(void)u;if(h.id!=NAME)return status(1,NULL);assert(*n>3);memcpy(out,"egg",4);*n=3;return status(0,NULL);}
static int CABBIRD_CALL project_(void *u,const double p[3],float s[2],double *depth){(void)u;(void)p;s[0]=100;s[1]=100;*depth=1;return 1;}
static int CABBIRD_CALL measure_(void *u,CabbirdStringViewV1 s,float scale,float *w,float *h){(void)u;(void)s;(void)scale;*w=200;*h=20;return 1;}
static int CABBIRD_CALL text_(void *u,CabbirdStringViewV1 s,float x,float y,uint32_t color,float scale){
    (void)u;(void)scale;assert(!strstr(s.data,"affix")&&x>=8&&y>=8);if(color!=CABBIRD_RGBA_V1(0,0,0,230))assert(color==CABBIRD_RGBA_V1(0x45,0x9b,0xff,255));++draws;return 1;
}
static int CABBIRD_CALL line_(void *u,float x,float y,float xx,float yy,uint32_t color,float width){(void)u;(void)x;(void)y;(void)xx;(void)yy;(void)color;(void)width;++lines;return 1;}
static void setup(void){
#define INIT(s) s.struct_size=sizeof(s);s.service_version=1
    INIT(core);INIT(config);INIT(scheduler);INIT(windows);INIT(overlays);INIT(player);INIT(locale);INIT(runtime);INIT(ui);INIT(json);
#undef INIT
    core.log=log_;config.write_atomic=write_;config.unregister_schema=release_;config.register_schema=schema_;config.read=read_;
    scheduler.schedule=schedule_;scheduler.cancel=cancel_;windows.register_window=register_;windows.release_window=release_;windows.begin=begin_;windows.end=end_;
    overlays.subscribe=subscribe_;overlays.unsubscribe=release_;player.snapshot=player_;locale.translate=translate_;runtime.with_runtime=runtime_;
    ui.button_enabled=button_;ui.checkbox=checkbox_;ui.same_line=same_;ui.text=ui_text_;ui.text_wrapped=ui_text_;ui.separator=empty_;
    json.parse=parse_;json.object_find=find_;json.boolean_value=boolean_;json.number_value=number_;json.string_value=string_;json.array_size=size_;json.array_item=item_;json.release=release_;
}
static void test_parser(Context *c){
    int scanning=0,done=0,total=0;assert(parse(c,"response",0,&scanning,&done,&total)&&c->staging.count==1);
    const double invalid[]={0,-1,2147483648.0,1.5,NAN,INFINITY};
    for(size_t i=0;i<sizeof(invalid)/sizeof(*invalid);i++){json_id=invalid[i];assert(!parse(c,"response",0,&scanning,&done,&total));}json_id=201;
    json_x=NAN;assert(!parse(c,"response",0,&scanning,&done,&total));json_x=10000001;assert(!parse(c,"response",0,&scanning,&done,&total));json_x=1;
    json_color=16777216;assert(!parse(c,"response",0,&scanning,&done,&total));json_color=0x459bff;
    row_count=2;assert(!parse(c,"response",0,&scanning,&done,&total));row_count=257;assert(!parse(c,"response",0,&scanning,&done,&total));row_count=1;
    json_scanning=1;assert(parse(c,"response",0,&scanning,&done,&total)&&scanning&&done==128&&total==1000);json_scanning=0;
    puts("PASS production parser: identities, coordinates, color, duplicates, capacity and progress");
}
int main(int argc,char **argv){
    setup();CabbirdHostApiV1 host={0};host.struct_size=sizeof(host);host.api_major=1;host.query_service=query_;
    if(argc==2){
        HMODULE dll=LoadLibraryA(argv[1]);assert(dll);
        CabbirdStatusV1 (CABBIRD_CALL *entry)(CabbirdPluginDescriptorV1 *)=(void*)GetProcAddress(dll,"CabbirdPluginEntryV1");assert(entry);
        CabbirdPluginDescriptorV1 d={0};assert(!OK(entry(&d)));d.struct_size=sizeof(d);d.api_major=1;assert(OK(entry(&d))&&!strcmp(d.version.data,VERSION));
        assert(d.on_load&&d.on_start&&d.on_update&&d.on_draw&&d.on_stop&&d.on_unload);
        void *state=NULL;assert(OK(d.on_load(&host,&state))&&state);assert(OK(d.on_start(state)));d.on_draw(state,&ui);assert(OK(d.on_stop(state,100)));d.on_unload(state);
        FreeLibrary(dll);puts("PASS built/installed DLL: ABI entry, version and full lifecycle without optional services");return 0;
    }
    void *state=NULL;assert(OK(load(&host,&state)));ctx=state;assert(ctx->settings.markers&&!ctx->settings.refresh&&!ctx->overlay&&!ctx->player);
    assert(OK(start(ctx))&&!ctx->requested);draw(ctx,&ui);assert(OK(stop(ctx,100)));unload(ctx);
    with_optional=1;overlay_failure=1;stored_config=1;assert(OK(load(&host,&state)));ctx=state;
    assert(!ctx->settings.markers&&ctx->settings.refresh);assert(OK(start(ctx))&&!ctx->subscription.id);draw(ctx,&ui);
    puts("PASS production compatibility: optional overlay/player, failed subscription, legacy settings and manual defaults");
    ctx->settings=(Settings){1,0};change(ctx,ctx->settings);edit_during_write=1;drain();assert(pending&&ctx->revision!=ctx->saved);drain();assert(writes==2&&ctx->revision==ctx->saved&&!pending);
    assert(!strcmp(last_doc,"{\"markers\":false,\"refresh\":false}"));
    puts("PASS production persistence: concurrent edit flushed through Worker without removed filters");
    ctx->settings=(Settings){1,1};ctx->next_scan=GetTickCount64()+10000;update(ctx,0);assert(runtime_calls==0);
    InterlockedExchange(&ctx->requested,1);update(ctx,0);assert(runtime_calls==1&&ctx->paused&&!ctx->model.count);
    for(int i=0;i<100;i++){ctx->next_scan=0;update(ctx,0);}assert(runtime_calls==1);
    InterlockedExchange(&ctx->requested,1);update(ctx,0);assert(runtime_calls==1);ctx->next_request=0;update(ctx,0);assert(runtime_calls==2);
    puts("PASS production scheduling: manual debounce, failed scan pauses auto retry and explicit retry works");
    test_parser(ctx);
     transient_runtime_error=1;ctx->settings.refresh=0;ctx->paused=0;ctx->retry_pending=0;ctx->retry_attempts=0;ctx->next_request=0;ctx->next_scan=GetTickCount64()+10000;InterlockedExchange(&ctx->requested,1);unsigned retry_calls=runtime_calls;update(ctx,0);
     assert(runtime_calls==retry_calls+1&&ctx->retry_pending&&!ctx->paused&&ctx->retry_attempts==1);
     assert(ctx->next_scan>=GetTickCount64()+900);
     InterlockedExchange(&ctx->requested,0);ctx->next_scan=0;update(ctx,0);
     assert(runtime_calls==retry_calls+2&&ctx->retry_pending&&ctx->retry_attempts==2&&ctx->next_scan>=GetTickCount64()+1900);
     retry_calls=runtime_calls;update(ctx,0);assert(runtime_calls==retry_calls);
     transient_runtime_error=1;ctx->retry_pending=0;ctx->retry_attempts=0;
     for(int attempt=0;attempt<21;attempt++){ctx->next_scan=0;ctx->next_request=0;InterlockedExchange(&ctx->requested,1);update(ctx,0);}
     assert(!ctx->retry_pending&&ctx->paused&&ctx->retry_attempts==0);
     transient_runtime_error=0;successful_runtime=1;ctx->next_scan=0;ctx->next_request=0;InterlockedExchange(&ctx->requested,1);update(ctx,0);
     assert(!ctx->retry_pending&&!ctx->paused&&!ctx->retry_attempts&&ctx->model.count==1);
     puts("PASS production scheduling: transient JP Lua readiness retries with backoff, caps retries and supports manual recovery");
    successful_runtime=1;json_scanning=1;ctx->next_request=0;InterlockedExchange(&ctx->requested,1);update(ctx,0);
    assert(ctx->scanning&&ctx->processed==128&&last_mode=='S'&&!ctx->requested&&!ctx->paused);
    unsigned calls=runtime_calls;ctx->next_step=GetTickCount64()+5000;update(ctx,0);assert(runtime_calls==calls);
    json_scanning=0;ctx->next_step=0;update(ctx,0);assert(!ctx->scanning&&ctx->model.count==1&&last_mode=='N'&&ctx->next_scan>=GetTickCount64()+4900);
    calls=runtime_calls;ctx->next_map=GetTickCount64()+5000;update(ctx,0);assert(runtime_calls==calls);
    json_map=101;ctx->next_map=0;update(ctx,0);assert(last_mode=='M'&&!ctx->model.count);json_map=100;
    puts("PASS production successful scan: progress yields, continuation completes, auto interval retained and map change clears rows");
    ctx->settings=(Settings){1,0};ctx->model.map=100;ctx->model.sampled=GetTickCount64();ctx->model.count=LIMIT;ctx->has_origin=1;
    for(size_t i=0;i<LIMIT;i++){Row *r=&ctx->model.rows[i];r->id=(uint32_t)i+1;r->color=0x459bff;r->pos[0]=(double)(LIMIT-i);snprintf(r->name,sizeof(r->name),"egg-%03u",(unsigned)i);}
    ui_rows=0;draw(ctx,&ui);assert(ui_rows==PAGE);window_open=0;ctx->render.map=-777;draw(ctx,&ui);assert(ctx->render.map==-777);window_open=1;
    CabbirdUnityOverlayFrameV1 f={0};f.struct_size=sizeof(f);f.viewport_width=1920;f.viewport_height=1080;f.project=project_;f.measure_text=measure_;f.draw_text=text_;f.draw_line=line_;
    overlay(ctx,&f);assert(draws==64&&lines==128);ctx->settings.markers=0;overlay(ctx,&f);assert(draws==64);
    ctx->settings.markers=1;ctx->model.sampled=GetTickCount64()-SNAPSHOT_LIFETIME-1;overlay(ctx,&f);assert(draws==64);
    bad_player=1;ctx->next_player=0;ctx->next_map=GetTickCount64()+5000;update(ctx,0);assert(!ctx->has_origin);
    puts("PASS production UI/overlay: eight rows, collapsed copy skipped, 32 marker limit, quality RGB and stale/invalid player handling");
    change(ctx,ctx->settings);assert(pending);unsigned previous=releases;assert(OK(stop(ctx,100))&&!pending&&cancels==1&&releases==previous+2);assert(OK(stop(ctx,100)));
    unsigned before=runtime_calls;update(ctx,0);assert(runtime_calls==before);unload(ctx);
    puts("PASS production stop: idempotent release, scheduled save cancelled/flushed and callbacks stopped");
    return 0;
}
