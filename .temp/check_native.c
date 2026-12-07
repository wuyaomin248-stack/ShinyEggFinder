/* Execute production lifecycle, overlay filtering and concurrent settings writes. */
#include "../plugin.c"
#include <assert.h>
static Context *ctx;
static CabbirdTaskCallbackV1 pending;
static void *pending_user;
static unsigned writes,draws,cancels,releases,runtime_calls;
static CabbirdStatusV1 CABBIRD_CALL unavailable_runtime(void *u,CabbirdIl2CppCallbackV1 fn,void *data){(void)u;(void)fn;(void)data;++runtime_calls;return status(2,"not ready");}
static CabbirdStatusV1 CABBIRD_CALL no_player(void *u,CabbirdUnityPlayerSnapshotV1 *p){(void)u;p->flags=0;return status(0,NULL);}
static int edit_during_write;
static char last_doc[256];
static CabbirdStatusV1 CABBIRD_CALL write_config(void *u,CabbirdStringViewV1 id,uint32_t v,CabbirdByteSpanV1 doc) {
    (void)u;assert(id.size==strlen(SETTINGS)&&v==1&&doc.size<sizeof(last_doc));
    memcpy(last_doc,doc.data,doc.size);last_doc[doc.size]=0;++writes;
    if(edit_during_write){edit_during_write=0;Settings s=ctx->settings;s.markers=0;change(ctx,s);}
    return status(0,NULL);
}
static CabbirdStatusV1 CABBIRD_CALL schedule_(void *u,uint32_t ms,CabbirdTaskCallbackV1 fn,void *p,Handle *h) {
    (void)u;assert(ms==0&&!pending);pending=fn;pending_user=p;h->id=99;return status(0,NULL);
}
static CabbirdStatusV1 CABBIRD_CALL cancel_(void *u,Handle h){(void)u;(void)h;pending=NULL;++cancels;return status(0,NULL);}
static CabbirdStatusV1 CABBIRD_CALL release_(void *u,Handle h){(void)u;assert(h.id);++releases;return status(0,NULL);}
static void CABBIRD_CALL log_(void *u,uint32_t level,CabbirdStringViewV1 msg){(void)u;(void)level;(void)msg;}
static int CABBIRD_CALL project_(void *u,const double p[3],float s[2],double *depth){(void)u;s[0]=(float)p[0];s[1]=(float)p[1];*depth=1;return 1;}
static int CABBIRD_CALL measure_(void *u,CabbirdStringViewV1 s,float scale,float *w,float *h){(void)u;(void)s;(void)scale;*w=300;*h=20;return 1;}
static int CABBIRD_CALL text_(void *u,CabbirdStringViewV1 s,float x,float y,uint32_t col,float scale){(void)u;(void)s;(void)col;(void)scale;assert(x>=8&&x<1920&&y>=8&&y<1080);++draws;return 1;}
static int CABBIRD_CALL line_(void *u,float x,float y,float xx,float yy,uint32_t col,float width){(void)u;(void)x;(void)y;(void)xx;(void)yy;(void)col;(void)width;return 1;}
static void drain(void){assert(pending);CabbirdTaskCallbackV1 fn=pending;void *u=pending_user;pending=NULL;fn(u,(Handle){0});}
int main(void) {
    ctx=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*ctx));assert(ctx);InitializeSRWLock(&ctx->lock);
    CabbirdCoreServiceV1 core={0};core.log=log_;ctx->bridge.core=&core;
    CabbirdConfigServiceV1 config={0};config.write_atomic=write_config;config.unregister_schema=release_;ctx->config=&config;
    CabbirdSchedulerServiceV1 scheduler={0};scheduler.schedule=schedule_;scheduler.cancel=cancel_;ctx->scheduler=&scheduler;
    CabbirdWindowServiceV1 windows={0};windows.release_window=release_;ctx->windows=&windows;
    CabbirdUnityOverlayServiceV1 overlays={0};overlays.unsubscribe=release_;ctx->overlay=&overlays;
    ctx->started=1;ctx->settings=(Settings){1,1,0,0};
    Settings initial=ctx->settings;change(ctx,initial);assert(pending&&ctx->queued);
    edit_during_write=1;drain();assert(writes==1&&pending&&ctx->revision!=ctx->saved);
    drain();assert(writes==2&&!pending&&ctx->revision==ctx->saved&&strstr(last_doc,"\"markers\":false"));
    puts("PASS production settings: edits during a worker write are saved in the next worker task");
    CabbirdIl2CppServiceV1 runtime={0};runtime.with_runtime=unavailable_runtime;ctx->runtime=&runtime;
    CabbirdUnityPlayerServiceV1 player={0};player.snapshot=no_player;ctx->player=&player;
    ctx->next_scan=GetTickCount64()+10000;update(ctx,0);assert(runtime_calls==0);
    InterlockedExchange(&ctx->requested,1);update(ctx,0);assert(runtime_calls==1&&ctx->model.count==0);
    update(ctx,0);assert(runtime_calls==1);
    ctx->model.map=100;ctx->model.count=1;ctx->next_map=0;update(ctx,0);
    assert(runtime_calls==2&&ctx->model.map==0&&ctx->model.count==0);
    puts("PASS production idle/map failure: no idle Lua polling without a snapshot, manual scan runs, failed map clears stale rows");
    ctx->settings=(Settings){1,1,0,0};ctx->model.sampled=GetTickCount64();ctx->model.count=2;
    ctx->model.rows[0].available=1;ctx->model.rows[0].evidence=POOL;ctx->model.rows[0].pos[0]=5000;ctx->model.rows[0].pos[1]=200;
    ctx->model.rows[1].available=1;ctx->model.rows[1].evidence=UNKNOWN;ctx->model.rows[1].pos[0]=100;ctx->model.rows[1].pos[1]=100;
    strcpy(ctx->words[POOL_WORD],"candidate");strcpy(ctx->words[UNKNOWN_WORD],"unknown");
    CabbirdUnityOverlayFrameV1 frame={0};frame.struct_size=sizeof(frame);frame.viewport_width=1920;frame.viewport_height=1080;
    frame.project=project_;frame.draw_text=text_;frame.measure_text=measure_;frame.draw_line=line_;
    overlay(ctx,&frame);assert(draws==2);ctx->settings.unknown=1;overlay(ctx,&frame);assert(draws==6);
    ctx->settings.markers=0;overlay(ctx,&frame);assert(draws==6);ctx->settings.markers=1;
    ctx->model.sampled=GetTickCount64()-6000;overlay(ctx,&frame);assert(draws==6);
    puts("PASS production overlay: candidate/unknown filters, screen bounds, hide and stale-snapshot suppression");
    ctx->window.id=1;ctx->subscription.id=2;ctx->schema.id=3;
    change(ctx,ctx->settings);assert(pending);
    assert(stop(ctx,100).code==0&&ctx->started==0&&pending==NULL&&cancels==1&&releases==3&&ctx->saved==ctx->revision);
    overlay(ctx,&frame);assert(draws==6);update(ctx,0);assert(ctx->requested==0);
    CabbirdPluginDescriptorV1 d={0};assert(CabbirdPluginEntryV1(&d).code!=0);
    d.struct_size=sizeof(d);d.api_major=1;assert(CabbirdPluginEntryV1(&d).code==0&&d.on_update&&d.on_stop);
    HeapFree(GetProcessHeap(),0,ctx);puts("PASS production stop/entry: callbacks stop, owned resources release, pending settings flush, ABI validation");
    return 0;
}
