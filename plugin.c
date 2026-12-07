/* SPDX-License-Identifier: AGPL-3.0-only */
#include "lua_bridge.h"
#include <math.h>
#include <stdlib.h>
#include <stddef.h>
#include "scan_script.h"
#define LIMIT 256
#define PAGE 8
#define SETTINGS "finder-settings"
#define OK(x) ((x).code==CABBIRD_STATUS_V1_OK)
typedef CabbirdGenerationHandleV1 Handle;
typedef struct Row { uint32_t id,egg,spawner,color; double pos[3]; int evidence,available,configs,quality; char name[192],affix[160],quality_name[64]; } Row;
enum { UNKNOWN, POOL, NO_POOL, BOOST, GUARANTEED };
typedef struct Model {
    int map,inventory,excluded,unknown,considered;size_t count,bag_count;
    ULONGLONG sampled; Row rows[LIMIT],bag[LIMIT]; char error[256];
} Model;
enum { CHECK_IDLE,CHECK_WATCHING,CHECK_AFTER,CHECK_MULTIPLE,CHECK_MOVED,CHECK_EXPIRED,CHECK_STOPPED,CHECK_NOT_LOADED,CHECK_UNRELATED,CHECK_FAILED };
typedef struct CheckResult { int state,before,after;uint32_t world,guid;char name[192],affix[160]; } CheckResult;
typedef struct Settings { int markers,potential,unknown,refresh; } Settings;
enum { TITLE,SCAN,REFRESH,MARKERS,POTENTIAL,SHOW_UNKNOWN,WORLD,BAG,PREVIOUS,NEXT,EMPTY,FAILED,
       POOL_WORD,UNKNOWN_WORD,NO_POOL_WORD,BOOST_WORD,GUARANTEE_WORD,UNAVAILABLE_WORD,NAME_WORD,REASON_WORD,DIST_WORD,CHECK_START,CHECK_CANCEL,CHECK_WATCH,CHECK_AFTER_WORD,CHECK_AMBIGUOUS,CHECK_CHANGED,CHECK_TIMEOUT,CHECK_CANCELLED,CHECK_NOLOADED,CHECK_UNRELATED_WORD,CHECK_ERROR,CHECK_NOAFFIX,CHECK_TARGET,CHECK_BEFORE,CHECK_BAG,CHECK_SOURCE,QUALITY_UNKNOWN,WORDS };
static const char *keys[WORDS]={"window.title","action.scan","setting.refresh","setting.markers","setting.potential","setting.unknown","tab.world","tab.bag","action.previous","action.next","result.empty","error.scan","evidence.pool","evidence.unknown","evidence.no_pool","evidence.boost","evidence.guaranteed","evidence.unavailable","column.name","column.evidence","column.distance","action.check","action.cancel_check","check.watch","check.after","check.ambiguous","check.changed","check.timeout","check.cancelled","check.no_loaded","check.unrelated","check.error","check.no_affix","check.target","check.before","check.bag","check.source","quality.unknown"};
static const char *fallbacks[WORDS]={"Egg Markers","Scan once","Refresh every 2 seconds","World markers","Candidate eggs","Unknown eggs","World","Matching bag eggs","Previous","Next","No matches for this filter","Scan failed: check the game state and retry","Flash-affix pool candidate","Affixes unknown","No flash-affix roll","Flash rate increased","Guaranteed flash","Spawn state unknown","Egg","Evidence","Distance","Check nearest egg (F10)","Stop check","Observing one egg for up to 60 seconds; pick it up normally","New bag egg read; pickup source remains unverified","Multiple inventory changes; no source assigned","Map or egg instance changed; check stopped","Check expired; no unique pickup result","Check stopped","No loaded active egg within 80 m; move closer and retry","New bag egg differs from the observed pickup","Check failed; enter the world and retry","No flash bonus affix read","Observed egg: {0} | World ID {1}","Before pickup: {0}","Bag ID {0} | {1}","Bag affixes are confirmed; association with the observed world egg is unverified","Quality unknown"};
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
    const CabbirdInputServiceV1 *input;
    Handle window,subscription,schema,task,hotkey;
    SRWLOCK lock; volatile LONG started,requested,check_requested;int quality_reported;
    Settings settings; uint64_t revision,saved;int queued;
    Model model,staging,render; double origin[3];int has_origin;
    ULONGLONG next_scan,next_map,cache_epoch;int page;
    CheckResult check;ULONGLONG check_until,next_check;double check_origin[3];
    char words[WORDS][256],reply[262144];
} Context;
static void log_message(Context *c,unsigned level,const char *s) {c->bridge.core->log(c->bridge.core->user,level,sv(s));}
static int number(Context *c,Handle doc,const char *key,double *value) {
    Handle h={0};if(!OK(c->json->object_find(c->json->user,doc,sv(key),&h)))return 0;
    int good=OK(c->json->number_value(c->json->user,h,value))&&isfinite(*value);
    c->json->release(c->json->user,h);return good;
}
static int unsigned_number(Context *c,Handle doc,const char *key,uint32_t *out) {
    double d=0;if(!number(c,doc,key,&d)||d<0||d>UINT32_MAX||floor(d)!=d)return 0;
    *out=(uint32_t)d;return 1;
}
static int integer(Context *c,Handle doc,const char *key,int low,int high,int *out) {
    double d=0;if(!number(c,doc,key,&d)||d<low||d>high||floor(d)!=d)return 0;*out=(int)d;return 1;
}
static int string(Context *c,Handle doc,const char *key,char *out,size_t cap) {
    Handle h={0};if(!OK(c->json->object_find(c->json->user,doc,sv(key),&h)))return 0;
    size_t n=cap;int good=OK(c->json->string_value(c->json->user,h,out,&n))&&n<=cap;
    c->json->release(c->json->user,h);return good;
}
static int toggle(Context *c,Handle doc,const char *key,int *out) {
    Handle h={0};if(!OK(c->json->object_find(c->json->user,doc,sv(key),&h)))return 0;
    int32_t v=0;int good=OK(c->json->boolean_value(c->json->user,h,&v))&&(v==0||v==1);
    c->json->release(c->json->user,h);if(good)*out=v;return good;
}
static int parse_rows(Context *c,Handle doc,const char *key,int bag) {
    Model *m=&c->staging;Handle list={0};size_t n=0;
    if(!OK(c->json->object_find(c->json->user,doc,sv(key),&list)))return 0;
    int good=OK(c->json->array_size(c->json->user,list,&n))&&n<=LIMIT;
    for(size_t i=0;good&&i<n;i++) {
        Handle h={0};good=OK(c->json->array_item(c->json->user,list,i,&h));if(!good)break;
        Row *r=bag?&m->bag[i]:&m->rows[i];char evidence[32];uint32_t id=0;int egg=0,color=0;
        good=unsigned_number(c,h,"id",&id)&&id!=0&&(bag||id<=INT32_MAX)&&integer(c,h,"eggId",0,INT32_MAX,&egg)&&
            string(c,h,"name",r->name,sizeof(r->name))&&string(c,h,"evidence",evidence,sizeof(evidence))&&
            integer(c,h,"quality",0,16,&r->quality)&&integer(c,h,"qualityColor",0,16777215,&color)&&
            string(c,h,"qualityName",r->quality_name,sizeof(r->quality_name));
        r->id=(uint32_t)id;r->egg=(uint32_t)egg;r->color=(uint32_t)color;
        if(good&&bag) {
            r->evidence=!strcmp(evidence,"boost")?BOOST:!strcmp(evidence,"guaranteed")?GUARANTEED:UNKNOWN;
            good=r->evidence!=UNKNOWN&&string(c,h,"affix",r->affix,sizeof(r->affix));
        }else if(good) {
            int map=0,spawner=0;
            good=integer(c,h,"map",1,INT32_MAX,&map)&&map==m->map&&integer(c,h,"spawner",1,INT32_MAX,&spawner)&&
                integer(c,h,"configs",0,256,&r->configs)&&toggle(c,h,"available",&r->available)&&
                number(c,h,"x",&r->pos[0])&&number(c,h,"y",&r->pos[1])&&number(c,h,"z",&r->pos[2]);
            r->spawner=(uint32_t)spawner;
            r->evidence=!strcmp(evidence,"pool")?POOL:!strcmp(evidence,"no_affix_pool")?NO_POOL:UNKNOWN;
            if(strcmp(evidence,"pool")&&strcmp(evidence,"no_affix_pool")&&strcmp(evidence,"unknown"))good=0;
            for(int j=0;j<3;j++)if(fabs(r->pos[j])>1e7)good=0;
            if(!r->available&&r->evidence!=UNKNOWN)good=0;
        }
        for(size_t j=0;good&&j<i;j++)if((bag?m->bag[j].id:m->rows[j].id)==r->id)good=0;
        c->json->release(c->json->user,h);
    }
    c->json->release(c->json->user,list);
    if(good){if(bag)m->bag_count=n;else m->count=n;}return good;
}
static int parse(Context *c,const char *s,int only_map) {
    Handle doc={0};if(!OK(c->json->parse(c->json->user,sv(s),&doc)))return 0;
    Model *m=&c->staging;memset(m,0,sizeof(*m));int schema=0;
    int good=integer(c,doc,"schema",1,1,&schema)&&integer(c,doc,"map",1,INT32_MAX,&m->map);
    if(!good)string(c,doc,"error",m->error,sizeof(m->error));
    if(good&&!only_map)good=integer(c,doc,"inventory",0,4096,&m->inventory)&&
        integer(c,doc,"excluded",0,12288,&m->excluded)&&integer(c,doc,"unknown",0,LIMIT,&m->unknown)&&
        integer(c,doc,"considered",0,12288,&m->considered)&&parse_rows(c,doc,"rows",0)&&parse_rows(c,doc,"bag",1);
    if(good&&!only_map&&!c->quality_reported){char diagnostic[256];if(string(c,doc,"qualityProblem",diagnostic,sizeof(diagnostic))&&diagnostic[0])log_message(c,1,diagnostic);c->quality_reported=1;}
    c->json->release(c->json->user,doc);return good;
}
static CabbirdStatusV1 CABBIRD_CALL inspect(void *raw,const CabbirdIl2CppApiV1 *a) {
    Context *c=raw;
    char mode=c->reply[0],script[4096];
    const char *operation=mode=='M'?"map":mode=='B'?"check":mode=='P'?"poll":mode=='C'?"cancel":"scan";
    int used=snprintf(script,sizeof(script),"local operation='%s'\nlocal cache_epoch=%llu\n",operation,(unsigned long long)c->cache_epoch);
    if(mode=='B'){
        used+=snprintf(script+used,sizeof(script)-(size_t)used,"local expected_map=%d\nlocal check_x=%.17g\nlocal check_y=%.17g\nlocal check_z=%.17g\nlocal candidate_ids={",c->model.map,c->check_origin[0],c->check_origin[1],c->check_origin[2]);
        for(size_t i=0;i<c->model.count;i++)used+=snprintf(script+used,sizeof(script)-(size_t)used,"%u,",c->model.rows[i].id);
        used+=snprintf(script+used,sizeof(script)-(size_t)used,"}\n");
    }
    if(used<0||(size_t)used>=sizeof(script))return status(5,"check request capacity exceeded");
    size_t prefix=(size_t)used,body=strlen(egg_scan_script);
    char *input=HeapAlloc(GetProcessHeap(),0,prefix+body+1);
    if(!input)return status(5,"script buffer allocation failed");
    memcpy(input,script,prefix);memcpy(input+prefix,egg_scan_script,body+1);
    int ok=bridge_eval(&c->bridge,a,input,c->reply,sizeof(c->reply));HeapFree(GetProcessHeap(),0,input);
    return status(ok?0:2,ok?NULL:c->bridge.error);
}
static int visible(const Settings *s,const Row *r) {return (r->evidence==POOL&&s->potential)||(r->evidence==UNKNOWN&&s->unknown);}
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
    AcquireSRWLockExclusive(&c->lock);memset(&c->model,0,sizeof(c->model));
    if(error)snprintf(c->model.error,sizeof(c->model.error),"%s",error);
    ReleaseSRWLockExclusive(&c->lock);
}
static void format(Context *c,const char *key,const char *fallback,const CabbirdStringViewV1 *args,size_t count,char *out,size_t cap);
#include "check.h"
static void CABBIRD_CALL update(void *raw,double dt) {
    (void)dt;Context *c=raw;if(!c->started)return;ULONGLONG now=GetTickCount64();
    Settings s;AcquireSRWLockShared(&c->lock);s=c->settings;ReleaseSRWLockShared(&c->lock);
    int requested=InterlockedExchange(&c->requested,0);
    int full=requested||InterlockedCompareExchange(&c->check_requested,0,0)==1||(s.refresh&&now>=c->next_scan);
    if(full||(c->model.map&&now>=c->next_map)) {
        c->reply[0]=full?'S':'M';c->reply[1]=0;c->staging.error[0]=0;c->bridge.error[0]=0;
        CabbirdStatusV1 st=c->runtime->with_runtime(c->runtime->user,inspect,c);
        if(!OK(st)||!parse(c,c->reply,!full)) {
            const char *error=c->staging.error[0]?c->staging.error:c->bridge.error[0]?c->bridge.error:"invalid scanner response";
            char previous[256];AcquireSRWLockShared(&c->lock);snprintf(previous,sizeof(previous),"%s",c->model.error);ReleaseSRWLockShared(&c->lock);
            if(strcmp(previous,error))log_message(c,2,error);
            clear_model(c,error);
        }else if(full) {
            c->staging.sampled=now;
            AcquireSRWLockExclusive(&c->lock);c->model=c->staging;ReleaseSRWLockExclusive(&c->lock);
            if(requested) {
                unsigned potential=0;for(size_t i=0;i<c->staging.count;i++)potential+=c->staging.rows[i].evidence==POOL;
                char msg[256];snprintf(msg,sizeof(msg),"ShinyEggFinder scan: map=%d considered=%d candidates=%u unknown=%d excluded=%d bag=%llu inventory=%d",c->staging.map,c->staging.considered,potential,c->staging.unknown,c->staging.excluded,(unsigned long long)c->staging.bag_count,c->staging.inventory);log_message(c,1,msg);
                uint32_t seen=0;for(size_t i=0;i<c->staging.count;i++){const Row *r=&c->staging.rows[i];uint32_t bit=1u<<r->quality;if(!(seen&bit)){seen|=bit;snprintf(msg,sizeof(msg),"ShinyEggFinder quality: id=%d name=%s rgb=#%06x",r->quality,r->quality_name,r->color);log_message(c,1,msg);}}
            }
        }else {
            AcquireSRWLockShared(&c->lock);int changed=c->model.map!=c->staging.map;ReleaseSRWLockShared(&c->lock);
            if(changed){clear_model(c,NULL);if(s.refresh)InterlockedExchange(&c->requested,1);}
        }
        c->next_map=now+500;if(full)c->next_scan=now+2000;
    }
    CabbirdUnityPlayerSnapshotV1 p={0};p.struct_size=sizeof(p);
    int has=OK(c->player->snapshot(c->player->user,&p))&&(p.flags&CABBIRD_UNITY_PLAYER_V1_VALID);
    AcquireSRWLockExclusive(&c->lock);c->has_origin=has;if(has)memcpy(c->origin,p.position,sizeof(c->origin));ReleaseSRWLockExclusive(&c->lock);
    update_check(c,now);
}
static int save(Context *c) {
    Settings s;uint64_t revision;AcquireSRWLockShared(&c->lock);s=c->settings;revision=c->revision;ReleaseSRWLockShared(&c->lock);
    char doc[256];snprintf(doc,sizeof(doc),"{\"markers\":%s,\"potential\":%s,\"unknown\":%s,\"refresh\":%s}",s.markers?"true":"false",s.potential?"true":"false",s.unknown?"true":"false",s.refresh?"true":"false");
    CabbirdStatusV1 r=c->config->write_atomic(c->config->user,sv(SETTINGS),1,(CabbirdByteSpanV1){(const uint8_t*)doc,strlen(doc)});
    AcquireSRWLockExclusive(&c->lock);if(OK(r))c->saved=revision;ReleaseSRWLockExclusive(&c->lock);
    if(!OK(r))log_message(c,2,"ShinyEggFinder settings save failed");
    return OK(r);
}
static void queue_save(Context *c);
static void CABBIRD_CALL save_task(void *raw,Handle task) {
    (void)task;Context *c=raw;int good=save(c);
    AcquireSRWLockExclusive(&c->lock);c->queued=0;
    int more=good&&c->started&&c->revision!=c->saved;ReleaseSRWLockExclusive(&c->lock);
    if(more)queue_save(c);
}
static void queue_save(Context *c) {
    AcquireSRWLockExclusive(&c->lock);int queue=!c->queued;c->queued=1;ReleaseSRWLockExclusive(&c->lock);
    if(queue&&!OK(c->scheduler->schedule(c->scheduler->user,0,save_task,c,&c->task))) {
        AcquireSRWLockExclusive(&c->lock);c->queued=0;ReleaseSRWLockExclusive(&c->lock);log_message(c,2,"ShinyEggFinder save scheduling failed");
    }
}
static void change(Context *c,Settings s) {
    AcquireSRWLockExclusive(&c->lock);c->settings=s;++c->revision;ReleaseSRWLockExclusive(&c->lock);queue_save(c);
}
static uint32_t quality_color(const Row *r) {
    uint32_t rgb=r->quality?r->color:0xbebebe;
    return CABBIRD_RGBA_V1((rgb>>16)&255,(rgb>>8)&255,rgb&255,255);
}
static void format(Context *c,const char *key,const char *fallback,const CabbirdStringViewV1 *args,size_t count,char *out,size_t cap) {
    size_t n=cap;CabbirdStatusV1 r=c->locale->translate(c->locale->user,sv(key),sv(fallback),args,count,out,&n);
    if(!OK(r))snprintf(out,cap,"%s",fallback);
}
static void CABBIRD_CALL draw(void *raw,const CabbirdUiServiceV1 *ui) {
    Context *c=raw;if(!c->started)return;
    int32_t show=0;if(!OK(c->windows->begin(c->windows->user,c->window,0,&show)))return;
    if(show) {
        Settings s;double origin[3];int has;CheckResult check;
        if(!TryAcquireSRWLockShared(&c->lock)){c->windows->end(c->windows->user,c->window);return;}
        /* Copy live rows only; collapsed windows do not copy the 204 KiB model. */
        memcpy(&c->render,&c->model,offsetof(Model,rows));
        memcpy(c->render.rows,c->model.rows,c->model.count*sizeof(Row));
        memcpy(c->render.bag,c->model.bag,c->model.bag_count*sizeof(Row));
        memcpy(c->render.error,c->model.error,sizeof(c->render.error));
        s=c->settings;has=c->has_origin;check=c->check;memcpy(origin,c->origin,sizeof(origin));ReleaseSRWLockShared(&c->lock);
        if(ui->button(ui->user,sv(c->words[SCAN]),0,0))InterlockedExchange(&c->requested,1);
        ui->same_line(ui->user,0,10);int changed=ui->checkbox(ui->user,sv(c->words[REFRESH]),&s.refresh);
        changed|=ui->checkbox(ui->user,sv(c->words[MARKERS]),&s.markers);
        ui->same_line(ui->user,0,12);changed|=ui->checkbox(ui->user,sv(c->words[POTENTIAL]),&s.potential);
        ui->same_line(ui->user,0,12);changed|=ui->checkbox(ui->user,sv(c->words[SHOW_UNKNOWN]),&s.unknown);
        if(changed)change(c,s);
        draw_check(c,ui,&check);
        Model *m=&c->render;
        if(m->error[0])ui->text_wrapped(ui->user,sv(c->words[FAILED]));
        char map[24],count[24],skipped[24],summary[256];RankedRow selected[LIMIT];size_t n=0;
        for(size_t i=0;i<m->count;i++)if(visible(&s,&m->rows[i]))selected[n++]=(RankedRow){i,has?distance_squared(origin,&m->rows[i]):0};
        if(has)qsort(selected,n,sizeof(*selected),compare_rows);
        snprintf(map,sizeof(map),"%d",m->map);snprintf(count,sizeof(count),"%llu",(unsigned long long)n);
        snprintf(skipped,sizeof(skipped),"%d",m->excluded);
        CabbirdStringViewV1 args[]={sv(map),sv(count),sv(skipped)};
        format(c,"result.summary","Map {0} | Shown {1} | Collected/inactive {2}",args,3,summary,sizeof(summary));ui->text_wrapped(ui->user,sv(summary));
        int tabs=ui->begin_tab_bar(ui->user,sv("egg-tabs"),0);
        if(tabs) {
            if(ui->begin_tab_item(ui->user,sv(c->words[WORLD]),NULL,0,1)) {
                int pages=(int)((n+PAGE-1)/PAGE);if(c->page>=pages)c->page=pages?pages-1:0;
                if(!n)ui->text(ui->user,sv(c->words[EMPTY]));
                for(size_t i=(size_t)c->page*PAGE;i<n&&i<(size_t)(c->page+1)*PAGE;i++) {
                    Row *r=&m->rows[selected[i].index];char line[1024],meters[32];
                    if(has)snprintf(meters,sizeof(meters),"%.0f m",distance(origin,r));else snprintf(meters,sizeof(meters),"-- m");
                    snprintf(line,sizeof(line),"%s | %s\nXYZ %.2f, %.2f, %.2f",r->name,meters,r->pos[0],r->pos[1],r->pos[2]);
                    ui->separator(ui->user);ui->text_wrapped(ui->user,sv(line));
                }
                if(pages>1){if(ui->button_enabled(ui->user,sv(c->words[PREVIOUS]),0,0,c->page>0))--c->page;ui->same_line(ui->user,0,12);if(ui->button_enabled(ui->user,sv(c->words[NEXT]),0,0,c->page+1<pages))++c->page;}
                ui->end_tab_item(ui->user);
            }
            if(ui->begin_tab_item(ui->user,sv(c->words[BAG]),NULL,0,1)) {
                if(!m->bag_count)ui->text(ui->user,sv(c->words[EMPTY]));
                for(size_t i=0;i<m->bag_count;i++){Row *r=&m->bag[i];char line[1024];snprintf(line,sizeof(line),"%s | ID %u",r->name,r->id);ui->text_wrapped(ui->user,sv(line));ui->separator(ui->user);}
                ui->end_tab_item(ui->user);
            }
            ui->end_tab_bar(ui->user);
        }
    }
    c->windows->end(c->windows->user,c->window);
}
static void CABBIRD_CALL overlay(void *raw,const CabbirdUnityOverlayFrameV1 *f) {
    Context *c=raw;if(!c->started||!f||f->struct_size<sizeof(*f)||!f->project||!f->draw_text||!f->draw_line||!f->measure_text)return;
    if(!TryAcquireSRWLockShared(&c->lock))return;
    /* Render owns this fixed stack copy; no Unity references cross domains. */
    Settings s=c->settings;ULONGLONG age=GetTickCount64()-c->model.sampled;
    Row rows[32];size_t n=0;double origin[3];int has=c->has_origin;memcpy(origin,c->origin,sizeof(origin));
    if(s.markers&&age<5000)for(size_t i=0;i<c->model.count&&n<32;i++)if(visible(&s,&c->model.rows[i]))rows[n++]=c->model.rows[i];
    ReleaseSRWLockShared(&c->lock);
    float width=(float)f->viewport_width,height=(float)f->viewport_height;if(width<200||height<120)return;
    for(size_t i=0;i<n;i++) {
        Row *r=&rows[i];float p[2];double depth;
        if(!f->project(f->user,r->pos,p,&depth)||!isfinite(p[0])||!isfinite(p[1])||!isfinite(depth))continue;
        float x=p[0],y=p[1];uint32_t color=quality_color(r);
        double dx=x-width/2,dy=y-height/2;
        if(x<24||x>width-24||y<24||y>height-24){double factor=fmin(1,fmin((width/2-24)/fmax(1,fabs(dx)),(height/2-24)/fmax(1,fabs(dy))));x=(float)(width/2+dx*factor);y=(float)(height/2+dy*factor);}
        f->draw_line(f->user,x-5,y,x,y-5,color,2);f->draw_line(f->user,x,y-5,x+5,y,color,2);f->draw_line(f->user,x+5,y,x,y+5,color,2);f->draw_line(f->user,x,y+5,x-5,y,color,2);
        char line[1024];if(has)snprintf(line,sizeof(line),"%s %.0fm",r->name,distance(origin,r));else snprintf(line,sizeof(line),"%s",r->name);
        float tw=0,th=0;f->measure_text(f->user,sv(line),1,&tw,&th);x=fmaxf(8,fminf(x+9,width-tw-8));y=fmaxf(8,fminf(y+9,height-th-8));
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
    GET(config,CABBIRD_CONFIG_SERVICE_V1_ID);GET(json,CABBIRD_JSON_SERVICE_V1_ID);GET(scheduler,CABBIRD_SCHEDULER_SERVICE_V1_ID);GET(input,CABBIRD_INPUT_SERVICE_V1_ID);
#undef GET
    if(!c->bridge.core||!c->runtime||!c->ui||!c->windows||!c->overlay||!c->player||!c->locale||!c->config||!c->json||!c->scheduler||!c->input){HeapFree(GetProcessHeap(),0,c);return status(2,"required public services unavailable");}
    for(int i=0;i<WORDS;i++)format(c,keys[i],fallbacks[i],NULL,0,c->words[i],sizeof(c->words[i]));
    static const char schema[]="{\"type\":\"object\",\"additionalProperties\":false,\"required\":[\"markers\",\"potential\",\"unknown\",\"refresh\"],\"properties\":{\"markers\":{\"type\":\"boolean\"},\"potential\":{\"type\":\"boolean\"},\"unknown\":{\"type\":\"boolean\"},\"refresh\":{\"type\":\"boolean\"}}}";
    CabbirdStatusV1 r=c->config->register_schema(c->config->user,sv(SETTINGS),1,(CabbirdByteSpanV1){(const uint8_t*)schema,sizeof(schema)-1},&c->schema);
    if(!OK(r)){HeapFree(GetProcessHeap(),0,c);return r;}
    c->settings=(Settings){1,1,0,1};char doc[512];size_t n=sizeof(doc);uint32_t version=0;
    r=c->config->read(c->config->user,sv(SETTINGS),&version,(CabbirdMutableByteSpanV1){(uint8_t*)doc,sizeof(doc)},&n);
    if(OK(r)&&n<sizeof(doc)&&version==1) {
        doc[n]=0;Handle root={0};Settings s={0};
        if(OK(c->json->parse(c->json->user,(CabbirdStringViewV1){doc,n},&root))) {
            int good=toggle(c,root,"markers",&s.markers)&&toggle(c,root,"potential",&s.potential)&&toggle(c,root,"unknown",&s.unknown)&&toggle(c,root,"refresh",&s.refresh);
            c->json->release(c->json->user,root);if(good)c->settings=s;else log_message(c,2,"invalid saved finder settings; existing document preserved");
        }
    }else if(r.code!=CABBIRD_STATUS_V1_NOT_FOUND)log_message(c,2,"finder settings unavailable; existing document preserved");
    *out=c;return status(0,NULL);
}
static CabbirdStatusV1 CABBIRD_CALL start(void *raw) {
    Context *c=raw;CabbirdWindowSpecV1 spec={0};spec.struct_size=sizeof(spec);spec.id=sv("shiny-egg-finder");spec.title=sv(c->words[TITLE]);
    spec.initial_width=590;spec.initial_height=470;spec.minimum_width=430;spec.minimum_height=240;spec.maximum_width=8192;spec.maximum_height=8192;spec.default_open=1;
    CabbirdStatusV1 r=c->windows->register_window(c->windows->user,&spec,&c->window);if(!OK(r))return r;
    r=c->overlay->subscribe(c->overlay->user,overlay,c,&c->subscription);if(!OK(r)){c->windows->release_window(c->windows->user,c->window);c->window.id=0;return r;}
    CabbirdHotkeySpecV1 hotkey={0};hotkey.struct_size=sizeof(hotkey);hotkey.virtual_key=VK_F10;hotkey.id=sv("check-nearest-egg");hotkey.flags=CABBIRD_HOTKEY_V1_ALLOW_WHILE_UI_CAPTURED;
    r=c->input->register_hotkey(c->input->user,&hotkey,check_hotkey,c,&c->hotkey);
    if(!OK(r)){c->overlay->unsubscribe(c->overlay->user,c->subscription);c->subscription.id=0;c->windows->release_window(c->windows->user,c->window);c->window.id=0;return r;}
    c->cache_epoch=GetTickCount64();c->started=1;InterlockedExchange(&c->requested,1);log_message(c,1,"ShinyEggFinder 0.2.3+local.clean-labels.1 started: compact egg labels; quality colors preserved");return status(0,NULL);
}
static CabbirdStatusV1 CABBIRD_CALL stop(void *raw,uint32_t ms) {
    (void)ms;Context *c=raw;c->started=0;InterlockedExchange(&c->requested,0);CabbirdStatusV1 result=status(0,NULL);
    InterlockedExchange(&c->check_requested,0);
    if(c->hotkey.id){c->input->release_hotkey(c->input->user,c->hotkey);c->hotkey.id=0;}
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
    d->api_minor=0;d->id=sv("local.shiny-egg-finder");d->name=sv("Shiny Egg Finder");d->author=sv("Local");d->version=sv("0.2.3+local.clean-labels.1");
    d->on_load=load;d->on_start=start;d->on_update=update;d->on_draw=draw;d->on_stop=stop;d->on_unload=unload;return status(0,NULL);
}
