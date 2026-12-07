/* Exercise real button/hotkey -> request -> Game schedule -> cancellation paths. */
#include "../plugin.c"
#include <assert.h>
static unsigned runtime_calls,logs;
static int click;
static CabbirdStatusV1 CABBIRD_CALL runtime_(void *u,CabbirdIl2CppCallbackV1 fn,void *data){(void)u;(void)fn;(void)data;++runtime_calls;return status(2,"test runtime unavailable");}
static CabbirdStatusV1 CABBIRD_CALL player_(void *u,CabbirdUnityPlayerSnapshotV1 *p){(void)u;p->flags=CABBIRD_UNITY_PLAYER_V1_VALID;p->position[0]=1;p->position[1]=2;p->position[2]=3;return status(0,NULL);}
static void CABBIRD_CALL log_(void *u,uint32_t level,CabbirdStringViewV1 msg){(void)u;(void)level;assert(msg.size);++logs;}
static int CABBIRD_CALL button_(void *u,CabbirdStringViewV1 s,float x,float y){(void)u;(void)s;(void)x;(void)y;return click==2;}
static int CABBIRD_CALL enabled_(void *u,CabbirdStringViewV1 s,float x,float y,int yes){(void)u;(void)s;(void)x;(void)y;return yes&&click==1;}
static void CABBIRD_CALL text_(void *u,CabbirdStringViewV1 s){(void)u;assert(s.data);}
static void CABBIRD_CALL same_(void *u,float x,float y){(void)u;(void)x;(void)y;}
static void CABBIRD_CALL empty_(void *u){(void)u;}
int main(void){
    Context *c=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*c));assert(c);InitializeSRWLock(&c->lock);
    CabbirdIl2CppServiceV1 rt={0};rt.with_runtime=runtime_;c->runtime=&rt;
    CabbirdUnityPlayerServiceV1 player={0};player.snapshot=player_;c->player=&player;
    CabbirdCoreServiceV1 core={0};core.log=log_;c->bridge.core=&core;
    CabbirdUiServiceV1 ui={0};ui.button=button_;ui.button_enabled=enabled_;ui.text_wrapped=text_;ui.same_line=same_;ui.separator=empty_;
    c->started=1;
    update_check(c,1000);assert(runtime_calls==0);
    CheckResult result={0};click=1;draw_check(c,&ui,&result);assert(c->check_requested==1);
    check_hotkey(c,(Handle){0},NULL);assert(c->check_requested==1);
    update_check(c,1000);assert(runtime_calls==1&&c->check.state==CHECK_FAILED&&c->check_requested==0);
    assert(c->check_origin[0]==1&&c->check_origin[1]==2&&c->check_origin[2]==3);
    update_check(c,2000);assert(runtime_calls==1);
    puts("PASS button/hotkey: one queued manual request, valid player passed, failure stops without retry");
    c->check.state=CHECK_WATCHING;c->check_until=61000;c->next_check=2000;
    check_hotkey(c,(Handle){0},NULL);assert(c->check_requested==0);
    update_check(c,1999);assert(runtime_calls==1);
    update_check(c,2000);assert(runtime_calls==2&&c->check.state==CHECK_FAILED);
    c->check.state=CHECK_WATCHING;c->check_until=61000;c->next_check=62000;
    update_check(c,61000);assert(runtime_calls==3&&c->check.state==CHECK_EXPIRED);
    update_check(c,62000);assert(runtime_calls==3);
    puts("PASS watch budget: repeated hotkey ignored, 1000ms cadence, 60s deadline stops further polls");
    c->check.state=CHECK_WATCHING;c->check_until=100000;c->next_check=100000;result.state=CHECK_WATCHING;
    click=2;draw_check(c,&ui,&result);assert(c->check_requested==2);
    update_check(c,70000);assert(runtime_calls==4&&c->check.state==CHECK_FAILED&&c->check_requested==0);
    c->started=0;check_hotkey(c,(Handle){0},NULL);assert(c->check_requested==0);
    assert(logs>=4);HeapFree(GetProcessHeap(),0,c);
    puts("PASS cancel and stopped callback: cancel wins over polling, no hotkey request after stop");
    return 0;
}
