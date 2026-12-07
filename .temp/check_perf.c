/* Same production draw path and immutable inputs before and after optimization. */
#include "../lua_bridge.h"
#include <math.h>
#include <assert.h>
#include <stdlib.h>
static unsigned long long roots;
static double counted_sqrt(double x){++roots;return sqrt(x);}
#define sqrt counted_sqrt
#include "../plugin.c"
#undef sqrt
static int window_open=1;
static unsigned shown;
static int verify_order;
static CabbirdStatusV1 CABBIRD_CALL begin_(void *u,Handle h,uint32_t flags,int32_t *show){(void)u;(void)h;(void)flags;*show=window_open;return status(0,NULL);}
static CabbirdStatusV1 CABBIRD_CALL end_(void *u,Handle h){(void)u;(void)h;return status(0,NULL);}
static int CABBIRD_CALL button_(void *u,CabbirdStringViewV1 s,float x,float y){(void)u;(void)s;(void)x;(void)y;return 0;}
static int CABBIRD_CALL enabled_(void *u,CabbirdStringViewV1 s,float x,float y,int yes){(void)yes;return button_(u,s,x,y);}
static int CABBIRD_CALL checkbox_(void *u,CabbirdStringViewV1 s,int *v){(void)u;(void)s;(void)v;return 0;}
static void CABBIRD_CALL same_(void *u,float x,float y){(void)u;(void)x;(void)y;}
static void CABBIRD_CALL empty_(void *u){(void)u;}
static void CABBIRD_CALL text_(void *u,CabbirdStringViewV1 s){
    (void)u;
    if(s.size>=4&&!memcmp(s.data,"egg-",4)){
        if(verify_order){char want[24];snprintf(want,sizeof(want),"egg-%03u",255-shown);assert(!strncmp(s.data,want,strlen(want)));}
        ++shown;
    }
}
static int CABBIRD_CALL tabs_(void *u,CabbirdStringViewV1 s,uint32_t f){(void)u;(void)s;(void)f;return 1;}
static int CABBIRD_CALL tab_(void *u,CabbirdStringViewV1 s,int *o,uint32_t f,int e){(void)u;(void)o;(void)f;(void)e;return s.size==5&&!memcmp(s.data,"world",5);}
static CabbirdStatusV1 CABBIRD_CALL translate_(void *u,CabbirdStringViewV1 key,CabbirdStringViewV1 fallback,const CabbirdStringViewV1 *args,size_t count,char *out,size_t *n){(void)u;(void)key;(void)fallback;(void)args;(void)count;(void)out;(void)n;return status(2,NULL);}
static double elapsed(LARGE_INTEGER start,LARGE_INTEGER end,LARGE_INTEGER frequency){return (double)(end.QuadPart-start.QuadPart)*1000.0/frequency.QuadPart;}
int main(int argc,char **argv){
    (void)argv;Context *c=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*c));assert(c);InitializeSRWLock(&c->lock);
    CabbirdWindowServiceV1 windows={0};windows.begin=begin_;windows.end=end_;c->windows=&windows;
    CabbirdLocalizationServiceV1 locale={0};locale.translate=translate_;c->locale=&locale;
    CabbirdUiServiceV1 ui={0};ui.button=button_;ui.button_enabled=enabled_;ui.checkbox=checkbox_;ui.same_line=same_;ui.text=text_;ui.text_wrapped=text_;ui.separator=empty_;ui.begin_tab_bar=tabs_;ui.begin_tab_item=tab_;ui.end_tab_bar=empty_;ui.end_tab_item=empty_;
    c->started=1;c->settings=(Settings){1,1,0,1};c->has_origin=1;strcpy(c->words[WORLD],"world");
    clear_model(c,NULL);c->model.map=100;c->model.sampled=GetTickCount64();c->model.count=LIMIT;
    for(size_t i=0;i<LIMIT;i++){Row *r=&c->model.rows[i];r->id=(uint32_t)i+1;r->available=1;r->evidence=POOL;r->pos[0]=(double)(LIMIT-i);snprintf(r->name,sizeof(r->name),"egg-%03u",(unsigned)i);}
    verify_order=1;draw(c,&ui);assert(shown==PAGE);verify_order=0;
    LARGE_INTEGER frequency,begin,end;assert(QueryPerformanceFrequency(&frequency));
    double samples[7];unsigned long long root_counts[7];
    for(int batch=-2;batch<7;batch++){
        roots=0;QueryPerformanceCounter(&begin);
        for(int i=0;i<60;i++){shown=0;draw(c,&ui);assert(shown==PAGE);}
        QueryPerformanceCounter(&end);
        if(batch>=0){samples[batch]=elapsed(begin,end,frequency);root_counts[batch]=roots;}
    }
    window_open=0;c->render.map=-777;shown=0;draw(c,&ui);
    int hidden_copy=c->render.map!=-777;
    if(argc>1)assert(!hidden_copy&&shown==0);
    printf("{\"frames_per_sample\":60,\"rows\":256,\"model_bytes\":%llu,\"batch_ms\":[",(unsigned long long)sizeof(Model));
    for(int i=0;i<7;i++)printf("%s%.6f",i?",":"",samples[i]);
    printf("],\"sqrt_calls\":[");for(int i=0;i<7;i++)printf("%s%llu",i?",":"",root_counts[i]);
    printf("],\"hidden_window_copied_model\":%s,\"nearest_page_correct\":true}\n",hidden_copy?"true":"false");
    HeapFree(GetProcessHeap(),0,c);return 0;
}
