/* SPDX-License-Identifier: AGPL-3.0-only */
#include "lua_bridge.h"
#include <math.h>
#include <stdlib.h>
#include <stddef.h>
#include "scan_script.h"
#define VERSION "0.3.2+local.jp-adapt.1"
#define LIMIT 256
#define PAGE 8
#define SCAN_INTERVAL 5000
#define SNAPSHOT_LIFETIME 10000
#define MAX_TRANSIENT_RETRIES 20
#define SETTINGS "finder-settings"
#define OK(x) ((x).code==CABBIRD_STATUS_V1_OK)
typedef CabbirdGenerationHandleV1 Handle;
typedef struct Row { uint32_t id,color;double pos[3];char name[192]; } Row;
typedef struct Model {
    int map,excluded,considered;size_t count;ULONGLONG sampled;
    Row rows[LIMIT];char error[256];
} Model;
typedef struct Settings { int markers,refresh; } Settings;
enum { TITLE,SCAN,REFRESH,MARKERS,PREVIOUS,NEXT,EMPTY,FAILED,PROGRESS,OVERLAY_MISSING,PLAYER_MISSING,WORDS };
static const char *keys[WORDS]={"window.title","action.scan","setting.refresh","setting.markers","action.previous","action.next","result.empty","error.scan","result.progress","error.overlay","error.player"};
static const char *fallbacks[WORDS]={"Egg Markers","Scan once","Auto refresh (5 seconds)","World markers","Previous","Next","No uncollected eggs found","Scan paused; enter the world and click Scan once to retry","Scanning {0}/{1}","World markers unavailable; use the position list","Player position unavailable; distances are hidden"};
typedef struct Context {
    LuaBridge bridge;
    const CabbirdIl2CppServiceV1 *runtime;
    const CabbirdUiServiceV1 *ui;
    const CabbirdWindowServiceV1 *windows;
    const CabbirdUnityOverlayServiceV1 *overlay;
    const CabbirdUnityPlayerServiceV1 *player;
    const CabbirdLocalizationServiceV1 *locale;
    const CabbirdConfigServiceV1 *config;
    const CabbirdJsonServiceV1 *json;
    const CabbirdSchedulerServiceV1 *scheduler;
    Handle window,subscription,schema,task;
    SRWLOCK lock;volatile LONG started,requested;
    Settings settings;uint64_t revision,saved;int queued;
    Model model,staging,render;double origin[3];int has_origin;
    ULONGLONG next_scan,next_map,next_step,next_request,next_player,cache_epoch;
    int page,scanning,processed,total,paused,retry_pending,retry_attempts,script_ready;
    char words[WORDS][256],reply[131072];
} Context;
static void log_message(Context *c,unsigned level,const char *s) {c->bridge.core->log(c->bridge.core->user,level,sv(s));}
static int number(Context *c,Handle doc,const char *key,double *value) {
    Handle h={0};if(!OK(c->json->object_find(c->json->user,doc,sv(key),&h)))return 0;
    int good=OK(c->json->number_value(c->json->user,h,value))&&isfinite(*value);
    c->json->release(c->json->user,h);return good;
}
static int integer(Context *c,Handle doc,const char *key,int low,int high,int *out) {
    double d=0;if(!number(c,doc,key,&d)||d<low||d>high||floor(d)!=d)return 0;*out=(int)d;return 1;
}
static int string(Context *c,Handle doc,const char *key,char *out,size_t cap) {
    Handle h={0};if(!OK(c->json->object_find(c->json->user,doc,sv(key),&h)))return 0;
    size_t n=cap;int good=OK(c->json->string_value(c->json->user,h,out,&n))&&n<cap;
    c->json->release(c->json->user,h);if(good)out[n]=0;return good;
}
static int toggle(Context *c,Handle doc,const char *key,int *out) {
    Handle h={0};if(!OK(c->json->object_find(c->json->user,doc,sv(key),&h)))return 0;
    int32_t v=0;int good=OK(c->json->boolean_value(c->json->user,h,&v))&&(v==0||v==1);
    c->json->release(c->json->user,h);if(good)*out=v;return good;
}
static int parse_rows(Context *c,Handle doc) {
    Model *m=&c->staging;Handle list={0};size_t n=0;
    if(!OK(c->json->object_find(c->json->user,doc,sv("rows"),&list)))return 0;
    int good=OK(c->json->array_size(c->json->user,list,&n))&&n<=LIMIT;
    for(size_t i=0;good&&i<n;i++) {
        Handle h={0};good=OK(c->json->array_item(c->json->user,list,i,&h));if(!good)break;
        Row *r=&m->rows[i];int id=0,map=0,color=0;
        good=integer(c,h,"id",1,INT32_MAX,&id)&&integer(c,h,"map",1,INT32_MAX,&map)&&map==m->map&&
            string(c,h,"name",r->name,sizeof(r->name))&&r->name[0]&&integer(c,h,"color",0,16777215,&color)&&
            number(c,h,"x",&r->pos[0])&&number(c,h,"y",&r->pos[1])&&number(c,h,"z",&r->pos[2]);
        r->id=(uint32_t)id;r->color=(uint32_t)color;
        for(int j=0;j<3;j++)if(fabs(r->pos[j])>1e7)good=0;
        for(size_t j=0;good&&j<i;j++)if(m->rows[j].id==r->id)good=0;
        c->json->release(c->json->user,h);
    }
    c->json->release(c->json->user,list);if(good)m->count=n;return good;
}
static int parse(Context *c,const char *s,int only_map,int *scanning,int *done,int *total) {
    Model *m=&c->staging;memset(m,0,offsetof(Model,rows));m->error[0]=0;
    Handle doc={0};if(!OK(c->json->parse(c->json->user,sv(s),&doc)))return 0;
    int schema=0;
    int good=integer(c,doc,"schema",2,2,&schema)&&integer(c,doc,"map",1,INT32_MAX,&m->map);
    if(good&&!only_map) {
        good=toggle(c,doc,"scanning",scanning);
        if(good&&*scanning)good=integer(c,doc,"done",0,16384,done)&&integer(c,doc,"total",1,16384,total)&&*done<*total;
        else if(good)good=integer(c,doc,"excluded",0,16384,&m->excluded)&&integer(c,doc,"considered",0,16384,&m->considered)&&
            parse_rows(c,doc)&&m->excluded<=m->considered&&m->count==(size_t)(m->considered-m->excluded);
    }
    if(!good)string(c,doc,"error",m->error,sizeof(m->error));
    c->json->release(c->json->user,doc);return good;
}
static CabbirdStatusV1 CABBIRD_CALL inspect(void *raw,const CabbirdIl2CppApiV1 *a) {
    Context *c=raw;char mode=c->reply[0];const char *operation=mode=='M'?"map":mode=='N'?"step":"scan";
    char request[256];
    if(c->script_ready) {
        snprintf(request,sizeof(request),"local c=rawget(_G,'__cabbird_egg_markers');if type(c)=='table' and c.epoch==%llu and type(c.scan)=='function' then return c.scan('%s') end return 'cache-miss'",(unsigned long long)c->cache_epoch,operation);
        if(!bridge_eval(&c->bridge,a,request,c->reply,sizeof(c->reply)))return status(2,c->bridge.error);
        if(strcmp(c->reply,"cache-miss"))return status(0,NULL);
        c->script_ready=0;
    }
    int prefix=snprintf(request,sizeof(request),"local cache_epoch=%llu\nlocal operation='%s'\n",(unsigned long long)c->cache_epoch,operation);
    size_t body=sizeof(egg_scan_script)-1;
    char *input=HeapAlloc(GetProcessHeap(),0,(size_t)prefix+body+1);
    if(!input)return status(5,"script buffer allocation failed");
    memcpy(input,request,(size_t)prefix);memcpy(input+prefix,egg_scan_script,body+1);
    int good=bridge_eval(&c->bridge,a,input,c->reply,sizeof(c->reply));HeapFree(GetProcessHeap(),0,input);
    if(good)c->script_ready=1;
    return status(good?0:2,good?NULL:c->bridge.error);
}
static double distance_squared(const double p[3],const Row *r) {double d=0;for(int i=0;i<3;i++){double x=p[i]-r->pos[i];d+=x*x;}return d;}
static double distance(const double p[3],const Row *r) {return sqrt(distance_squared(p,r));}
typedef struct RankedRow { size_t index;double distance; } RankedRow;
static int compare_rows(const void *left,const void *right) {
    const RankedRow *a=left,*b=right;
    if(a->distance<b->distance)return -1;
    if(a->distance>b->distance)return 1;
    return (a->index>b->index)-(a->index<b->index);
}
static void clear_model(Context *c,const char *error) {
    AcquireSRWLockExclusive(&c->lock);c->model.map=0;c->model.count=0;c->model.considered=0;c->model.excluded=0;c->model.error[0]=0;
    if(error)snprintf(c->model.error,sizeof(c->model.error),"%s",error);
    ReleaseSRWLockExclusive(&c->lock);
}
static int transient_bridge_error(const char *error) {
    return !strcmp(error,"LuaManager signature unavailable")||!strcmp(error,"game Lua runtime not ready");
}
static void CABBIRD_CALL update(void *raw,double dt) {
    (void)dt;Context *c=raw;if(!c->started)return;ULONGLONG now=GetTickCount64();
    Settings s;AcquireSRWLockShared(&c->lock);s=c->settings;ReleaseSRWLockShared(&c->lock);
    int requested=InterlockedCompareExchange(&c->requested,0,0)!=0;
    int full=!c->scanning&&((requested&&now>=c->next_request)||(c->retry_pending&&!c->paused&&now>=c->next_scan)||(s.refresh&&!c->paused&&now>=c->next_scan));
    int step=c->scanning&&now>=c->next_step;
    int map_only=!full&&!c->scanning&&c->model.map&&now>=c->next_map;
    if(full||step||map_only) {
        if(full){InterlockedExchange(&c->requested,0);c->next_request=now+1000;}
        c->reply[0]=full?'S':step?'N':'M';c->reply[1]=0;c->bridge.error[0]=0;c->staging.error[0]=0;
        int scanning=0,done=0,total=0;
        CabbirdStatusV1 st=c->runtime->with_runtime(c->runtime->user,inspect,c);
        if(!OK(st)||!parse(c,c->reply,map_only,&scanning,&done,&total)) {
            const char *error=c->staging.error[0]?c->staging.error:c->bridge.error[0]?c->bridge.error:"scanner unavailable or incompatible response";
            int retryable=transient_bridge_error(error);
            int can_retry=retryable&&c->retry_attempts<MAX_TRANSIENT_RETRIES;
            if(retryable&&!can_retry)error="LuaManager readiness retry limit reached; click Scan once to retry";
            if(!can_retry||!c->retry_pending)log_message(c,2,error);
            clear_model(c,error);
            if(can_retry) {
                unsigned shift=(unsigned)(c->retry_attempts<5?c->retry_attempts:5);
                ++c->retry_attempts;c->retry_pending=1;c->next_scan=now+(1000ULL<<shift);
            } else {
                c->retry_attempts=0;c->retry_pending=0;
            }
            AcquireSRWLockExclusive(&c->lock);c->scanning=0;c->paused=!can_retry;ReleaseSRWLockExclusive(&c->lock);
        }else if(!map_only) {
            c->retry_attempts=0;c->retry_pending=0;
            AcquireSRWLockExclusive(&c->lock);c->scanning=scanning;c->processed=done;c->total=total;c->paused=0;c->model.error[0]=0;
            if(c->model.map!=c->staging.map){c->model.map=0;c->model.count=0;}
            if(!scanning){c->staging.sampled=now;c->model=c->staging;}
            ReleaseSRWLockExclusive(&c->lock);
            if(!scanning) {
                c->next_scan=GetTickCount64()+SCAN_INTERVAL;
                char msg[192];snprintf(msg,sizeof(msg),"ShinyEggFinder scan: map=%d eggs=%llu excluded=%d",c->staging.map,(unsigned long long)c->staging.count,c->staging.excluded);log_message(c,1,msg);
            }
        }else if(c->model.map!=c->staging.map)clear_model(c,NULL);
        c->next_map=GetTickCount64()+1000;c->next_step=GetTickCount64()+50;
    }
    if(c->model.count&&now>=c->next_player) {
        CabbirdUnityPlayerSnapshotV1 p={0};p.struct_size=sizeof(p);
        int has=c->player&&OK(c->player->snapshot(c->player->user,&p))&&(p.flags&CABBIRD_UNITY_PLAYER_V1_VALID);
        for(int i=0;i<3;i++)if(!isfinite(p.position[i])||fabs(p.position[i])>1e7)has=0;
        AcquireSRWLockExclusive(&c->lock);c->has_origin=has;if(has)memcpy(c->origin,p.position,sizeof(c->origin));ReleaseSRWLockExclusive(&c->lock);
        c->next_player=now+100;
    }
}
static int save(Context *c) {
    Settings s;uint64_t revision;AcquireSRWLockShared(&c->lock);s=c->settings;revision=c->revision;ReleaseSRWLockShared(&c->lock);
    char doc[128];snprintf(doc,sizeof(doc),"{\"markers\":%s,\"refresh\":%s}",s.markers?"true":"false",s.refresh?"true":"false");
    CabbirdStatusV1 r=c->config->write_atomic(c->config->user,sv(SETTINGS),1,(CabbirdByteSpanV1){(const uint8_t*)doc,strlen(doc)});
    AcquireSRWLockExclusive(&c->lock);if(OK(r))c->saved=revision;ReleaseSRWLockExclusive(&c->lock);
    if(!OK(r))log_message(c,2,"ShinyEggFinder settings save failed");
    return OK(r);
}
static void queue_save(Context *c);
static void CABBIRD_CALL save_task(void *raw,Handle task) {
    (void)task;Context *c=raw;int good=save(c);
    AcquireSRWLockExclusive(&c->lock);c->queued=0;int more=good&&c->started&&c->revision!=c->saved;ReleaseSRWLockExclusive(&c->lock);
    if(more)queue_save(c);
}
static void queue_save(Context *c) {
    AcquireSRWLockExclusive(&c->lock);int queue=!c->queued;c->queued=1;ReleaseSRWLockExclusive(&c->lock);
    if(queue&&!OK(c->scheduler->schedule(c->scheduler->user,0,save_task,c,&c->task))) {
        AcquireSRWLockExclusive(&c->lock);c->queued=0;ReleaseSRWLockExclusive(&c->lock);log_message(c,2,"ShinyEggFinder save scheduling failed");
    }
}
static void change(Context *c,Settings s) {
    AcquireSRWLockExclusive(&c->lock);int resume=!c->settings.refresh&&s.refresh;c->settings=s;++c->revision;ReleaseSRWLockExclusive(&c->lock);
    if(resume)InterlockedExchange(&c->requested,1);
    queue_save(c);
}
static void format(Context *c,const char *key,const char *fallback,const CabbirdStringViewV1 *args,size_t count,char *out,size_t cap) {
    size_t n=cap;CabbirdStatusV1 r=c->locale->translate(c->locale->user,sv(key),sv(fallback),args,count,out,&n);
    if(!OK(r))snprintf(out,cap,"%s",fallback);
}
static void CABBIRD_CALL draw(void *raw,const CabbirdUiServiceV1 *ui) {
    Context *c=raw;if(!c->started)return;
    int32_t show=0;if(!OK(c->windows->begin(c->windows->user,c->window,0,&show)))return;
    if(show) {
        Settings s;double origin[3];int has,scanning,done,total;
        if(!TryAcquireSRWLockShared(&c->lock)){c->windows->end(c->windows->user,c->window);return;}
        memcpy(&c->render,&c->model,offsetof(Model,rows));memcpy(c->render.rows,c->model.rows,c->model.count*sizeof(Row));
        memcpy(c->render.error,c->model.error,sizeof(c->render.error));s=c->settings;has=c->has_origin;
        scanning=c->scanning;done=c->processed;total=c->total;memcpy(origin,c->origin,sizeof(origin));ReleaseSRWLockShared(&c->lock);
        if(ui->button_enabled(ui->user,sv(c->words[SCAN]),0,0,!scanning))InterlockedExchange(&c->requested,1);
        ui->same_line(ui->user,0,10);int changed=ui->checkbox(ui->user,sv(c->words[REFRESH]),&s.refresh);
        if(c->subscription.id)changed|=ui->checkbox(ui->user,sv(c->words[MARKERS]),&s.markers);
        else ui->text_wrapped(ui->user,sv(c->words[OVERLAY_MISSING]));
        if(changed)change(c,s);
        Model *m=&c->render;
        if(m->error[0])ui->text_wrapped(ui->user,sv(c->words[FAILED]));
        char a[24],b[24],d[24],summary[256];
        if(scanning){snprintf(a,sizeof(a),"%d",done);snprintf(b,sizeof(b),"%d",total);CabbirdStringViewV1 args[]={sv(a),sv(b)};format(c,keys[PROGRESS],fallbacks[PROGRESS],args,2,summary,sizeof(summary));ui->text_wrapped(ui->user,sv(summary));}
        RankedRow selected[LIMIT];size_t n=m->count;
        for(size_t i=0;i<n;i++)selected[i]=(RankedRow){i,has?distance_squared(origin,&m->rows[i]):0};
        if(has)qsort(selected,n,sizeof(*selected),compare_rows);
        snprintf(a,sizeof(a),"%d",m->map);snprintf(b,sizeof(b),"%llu",(unsigned long long)n);snprintf(d,sizeof(d),"%d",m->excluded);
        CabbirdStringViewV1 args[]={sv(a),sv(b),sv(d)};
        format(c,"result.summary","Map {0} | Eggs {1} | Collected/inactive {2}",args,3,summary,sizeof(summary));ui->text_wrapped(ui->user,sv(summary));
        if(n&&!has)ui->text_wrapped(ui->user,sv(c->words[PLAYER_MISSING]));
        int pages=(int)((n+PAGE-1)/PAGE);if(c->page>=pages)c->page=pages?pages-1:0;
        if(!n&&!scanning&&!m->error[0])ui->text(ui->user,sv(c->words[EMPTY]));
        for(size_t i=(size_t)c->page*PAGE;i<n&&i<(size_t)(c->page+1)*PAGE;i++) {
            Row *r=&m->rows[selected[i].index];char line[384],meters[32];
            if(has)snprintf(meters,sizeof(meters),"%.0f m",distance(origin,r));else snprintf(meters,sizeof(meters),"-- m");
            snprintf(line,sizeof(line),"%s | %s\nXYZ %.2f, %.2f, %.2f",r->name,meters,r->pos[0],r->pos[1],r->pos[2]);
            ui->separator(ui->user);ui->text_wrapped(ui->user,sv(line));
        }
        if(pages>1){if(ui->button_enabled(ui->user,sv(c->words[PREVIOUS]),0,0,c->page>0))--c->page;ui->same_line(ui->user,0,12);if(ui->button_enabled(ui->user,sv(c->words[NEXT]),0,0,c->page+1<pages))++c->page;}
    }
    c->windows->end(c->windows->user,c->window);
}
static void CABBIRD_CALL overlay(void *raw,const CabbirdUnityOverlayFrameV1 *f) {
    Context *c=raw;if(!c->started||!f||f->struct_size<sizeof(*f)||!f->project||!f->draw_text||!f->draw_line||!f->measure_text)return;
    if(!TryAcquireSRWLockShared(&c->lock))return;
    Row rows[32];size_t n=0;double origin[3];int has=c->has_origin;memcpy(origin,c->origin,sizeof(origin));
    if(c->settings.markers&&GetTickCount64()-c->model.sampled<SNAPSHOT_LIFETIME) {
        n=c->model.count<32?c->model.count:32;
        memcpy(rows,c->model.rows,n*sizeof(Row));
    }
    ReleaseSRWLockShared(&c->lock);
    float width=(float)f->viewport_width,height=(float)f->viewport_height;if(width<200||height<120)return;
    for(size_t i=0;i<n;i++) {
        Row *r=&rows[i];float p[2];double depth;
        if(!f->project(f->user,r->pos,p,&depth)||!isfinite(p[0])||!isfinite(p[1])||!isfinite(depth))continue;
        float x=p[0],y=p[1];uint32_t rgb=r->color,color=CABBIRD_RGBA_V1((rgb>>16)&255,(rgb>>8)&255,rgb&255,255);
        double dx=x-width/2,dy=y-height/2;
        if(x<24||x>width-24||y<24||y>height-24){double factor=fmin(1,fmin((width/2-24)/fmax(1,fabs(dx)),(height/2-24)/fmax(1,fabs(dy))));x=(float)(width/2+dx*factor);y=(float)(height/2+dy*factor);}
        f->draw_line(f->user,x-5,y,x,y-5,color,2);f->draw_line(f->user,x,y-5,x+5,y,color,2);f->draw_line(f->user,x+5,y,x,y+5,color,2);f->draw_line(f->user,x,y+5,x-5,y,color,2);
        char line[256];if(has)snprintf(line,sizeof(line),"%s %.0fm",r->name,distance(origin,r));else snprintf(line,sizeof(line),"%s",r->name);
        float tw=0,th=0;if(!f->measure_text(f->user,sv(line),1,&tw,&th)||!isfinite(tw)||!isfinite(th))continue;
        x=fmaxf(8,fminf(x+9,width-tw-8));y=fmaxf(8,fminf(y+9,height-th-8));
        f->draw_text(f->user,sv(line),x+1,y+1,CABBIRD_RGBA_V1(0,0,0,230),1);f->draw_text(f->user,sv(line),x,y,color,1);
    }
}
static CabbirdStatusV1 CABBIRD_CALL load(const CabbirdHostApiV1 *h,void **out) {
    if(!h||h->struct_size<sizeof(*h)||h->api_major!=1||!h->query_service||!out)return status(1,"invalid host");
    *out=NULL;Context *c=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*c));if(!c)return status(5,"allocation failed");InitializeSRWLock(&c->lock);
#define GET(field,id) c->field=service(h,id,sizeof(*c->field))
    c->bridge.core=service(h,CABBIRD_CORE_SERVICE_V1_ID,sizeof(*c->bridge.core));
    GET(runtime,CABBIRD_IL2CPP_SERVICE_V1_ID);GET(ui,CABBIRD_UI_SERVICE_V1_ID);GET(windows,CABBIRD_WINDOW_SERVICE_V1_ID);
    GET(overlay,CABBIRD_UNITY_OVERLAY_SERVICE_V1_ID);GET(player,CABBIRD_UNITY_PLAYER_SERVICE_V1_ID);GET(locale,CABBIRD_LOCALIZATION_SERVICE_V1_ID);
    GET(config,CABBIRD_CONFIG_SERVICE_V1_ID);GET(json,CABBIRD_JSON_SERVICE_V1_ID);GET(scheduler,CABBIRD_SCHEDULER_SERVICE_V1_ID);
#undef GET
    if(!c->bridge.core||!c->runtime||!c->ui||!c->windows||!c->locale||!c->config||!c->json||!c->scheduler){HeapFree(GetProcessHeap(),0,c);return status(2,"required public services unavailable");}
    for(int i=0;i<WORDS;i++)format(c,keys[i],fallbacks[i],NULL,0,c->words[i],sizeof(c->words[i]));
    /* Read legacy filters but do not retain or use their removed research semantics. */
    static const char schema[]="{\"type\":\"object\",\"additionalProperties\":false,\"required\":[\"markers\",\"refresh\"],\"properties\":{\"markers\":{\"type\":\"boolean\"},\"refresh\":{\"type\":\"boolean\"},\"potential\":{\"type\":\"boolean\"},\"unknown\":{\"type\":\"boolean\"}}}";
    CabbirdStatusV1 r=c->config->register_schema(c->config->user,sv(SETTINGS),1,(CabbirdByteSpanV1){(const uint8_t*)schema,sizeof(schema)-1},&c->schema);
    if(!OK(r)){HeapFree(GetProcessHeap(),0,c);return r;}
    c->settings=(Settings){1,0};char doc[512];size_t n=sizeof(doc);uint32_t version=0;
    r=c->config->read(c->config->user,sv(SETTINGS),&version,(CabbirdMutableByteSpanV1){(uint8_t*)doc,sizeof(doc)},&n);
    if(OK(r)&&n<sizeof(doc)&&version==1) {
        doc[n]=0;Handle root={0};Settings s={0};
        if(OK(c->json->parse(c->json->user,(CabbirdStringViewV1){doc,n},&root))) {
            int good=toggle(c,root,"markers",&s.markers)&&toggle(c,root,"refresh",&s.refresh);
            c->json->release(c->json->user,root);if(good)c->settings=s;else log_message(c,2,"invalid saved finder settings; existing document preserved");
        }
    }else if(r.code!=CABBIRD_STATUS_V1_NOT_FOUND)log_message(c,2,"finder settings unavailable; existing document preserved");
    *out=c;return status(0,NULL);
}
static CabbirdStatusV1 CABBIRD_CALL start(void *raw) {
    Context *c=raw;CabbirdWindowSpecV1 spec={0};spec.struct_size=sizeof(spec);spec.id=sv("shiny-egg-finder");spec.title=sv(c->words[TITLE]);
    spec.initial_width=540;spec.initial_height=420;spec.minimum_width=360;spec.minimum_height=220;spec.maximum_width=8192;spec.maximum_height=8192;spec.default_open=1;
    CabbirdStatusV1 r=c->windows->register_window(c->windows->user,&spec,&c->window);if(!OK(r))return r;
    if(c->overlay&&!OK(c->overlay->subscribe(c->overlay->user,overlay,c,&c->subscription))){c->subscription.id=0;log_message(c,2,"world markers unavailable; position list remains available");}
    c->cache_epoch=GetTickCount64();c->next_scan=c->cache_epoch+SCAN_INTERVAL;c->started=1;
    log_message(c,1,"ShinyEggFinder " VERSION " started: egg locations only; cached Lua; bounded scans");return status(0,NULL);
}
static CabbirdStatusV1 CABBIRD_CALL stop(void *raw,uint32_t ms) {
    (void)ms;Context *c=raw;c->started=0;InterlockedExchange(&c->requested,0);CabbirdStatusV1 result=status(0,NULL);
    if(c->subscription.id){CabbirdStatusV1 r=c->overlay->unsubscribe(c->overlay->user,c->subscription);if(!OK(r)&&r.code!=CABBIRD_STATUS_V1_NOT_FOUND)result=r;c->subscription.id=0;}
    if(c->queued){c->scheduler->cancel(c->scheduler->user,c->task);c->queued=0;}
    if(c->revision!=c->saved&&!save(c))result=status(5,"finder settings not saved");
    if(c->window.id){CabbirdStatusV1 r=c->windows->release_window(c->windows->user,c->window);if(!OK(r)&&r.code!=CABBIRD_STATUS_V1_NOT_FOUND)result=r;c->window.id=0;}
    if(c->schema.id){CabbirdStatusV1 r=c->config->unregister_schema(c->config->user,c->schema);if(!OK(r)&&r.code!=CABBIRD_STATUS_V1_NOT_FOUND)result=r;c->schema.id=0;}
    return result;
}
static void CABBIRD_CALL unload(void *raw){HeapFree(GetProcessHeap(),0,raw);}
CABBIRD_SDK_EXPORT CabbirdStatusV1 CABBIRD_CALL CabbirdPluginEntryV1(CabbirdPluginDescriptorV1 *d) {
    if(!d||d->struct_size<sizeof(*d)||d->api_major!=1)return status(1,"invalid descriptor");
    d->api_minor=0;d->id=sv("local.shiny-egg-finder");d->name=sv("Shiny Egg Finder");d->author=sv("Local");d->version=sv(VERSION);
    d->on_load=load;d->on_start=start;d->on_update=update;d->on_draw=draw;d->on_stop=stop;d->on_unload=unload;return status(0,NULL);
}
