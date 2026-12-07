/* Exercise production JSON boundaries and observable check failures. */
#ifndef PLUGIN_SOURCE
#define PLUGIN_SOURCE "../plugin.c"
#endif
#include PLUGIN_SOURCE
#include <assert.h>

static double guid_value=4294967295.0;
static int cancel_reply;
enum { LIST=1, ROW, DOC, ID, EGG, NAME, EVIDENCE, QUALITY, COLOR, QUALITY_NAME, AFFIX, SCHEMA, MAP, STATE, JSON_WORLD, JSON_GUID, BEFORE, AFTER };
static CabbirdStatusV1 CABBIRD_CALL parse_(void *u,CabbirdStringViewV1 s,Handle *h){(void)u;(void)s;h->id=DOC;return status(0,NULL);}
static CabbirdStatusV1 CABBIRD_CALL release_(void *u,Handle h){(void)u;(void)h;return status(0,NULL);}
static CabbirdStatusV1 CABBIRD_CALL find_(void *u,Handle h,CabbirdStringViewV1 key,Handle *out){
    (void)u;(void)h;
    static const char *names[]={"","bag","","","id","eggId","name","evidence","quality","qualityColor","qualityName","affix","schema","map","state","world","guid","before","after"};
    for(size_t i=0;i<sizeof(names)/sizeof(*names);i++)if(strlen(names[i])==key.size&&!memcmp(names[i],key.data,key.size)){out->id=i?i:LIST;return status(0,NULL);}
    return status(CABBIRD_STATUS_V1_NOT_FOUND,NULL);
}
static CabbirdStatusV1 CABBIRD_CALL size_(void *u,Handle h,size_t *n){(void)u;assert(h.id==LIST);*n=1;return status(0,NULL);}
static CabbirdStatusV1 CABBIRD_CALL item_(void *u,Handle h,size_t n,Handle *out){(void)u;assert(h.id==LIST&&n==0);out->id=ROW;return status(0,NULL);}
static CabbirdStatusV1 CABBIRD_CALL number_(void *u,Handle h,double *out){
    (void)u;
    switch(h.id){
    case ID:case JSON_GUID:*out=guid_value;break;
    case EGG:*out=11;break;case QUALITY:*out=3;break;case COLOR:*out=0xa264ff;break;
    case SCHEMA:*out=1;break;case MAP:*out=cancel_reply?0:100;break;case JSON_WORLD:*out=cancel_reply?0:201;break;
    case BEFORE:case AFTER:*out=cancel_reply?0:3;break;
    default:return status(1,NULL);
    }
    return status(0,NULL);
}
static CabbirdStatusV1 CABBIRD_CALL string_(void *u,Handle h,char *out,size_t *cap){
    (void)u;const char *s=NULL;
    switch(h.id){case NAME:s="egg";break;case EVIDENCE:s="guaranteed";break;case QUALITY_NAME:s="Purple";break;case AFFIX:s="flash";break;case STATE:s=cancel_reply?"cancelled":"after";break;default:return status(1,NULL);}
    size_t n=strlen(s);if(*cap<=n)return status(4,NULL);memcpy(out,s,n+1);*cap=n;return status(0,NULL);
}
static void CABBIRD_CALL log_(void *u,uint32_t level,CabbirdStringViewV1 msg){(void)u;(void)level;assert(msg.size);}
static CabbirdStatusV1 CABBIRD_CALL player_(void *u,CabbirdUnityPlayerSnapshotV1 *p){(void)u;p->flags=CABBIRD_UNITY_PLAYER_V1_VALID;p->position[0]=NAN;return status(0,NULL);}
static void setup(Context *c,CabbirdJsonServiceV1 *json,CabbirdCoreServiceV1 *core){
    InitializeSRWLock(&c->lock);json->parse=parse_;json->release=release_;json->object_find=find_;json->number_value=number_;json->string_value=string_;json->array_size=size_;json->array_item=item_;c->json=json;core->log=log_;c->bridge.core=core;
}
int main(int argc,char **argv){
    Context *c=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*c));assert(c);
    CabbirdJsonServiceV1 json={0};CabbirdCoreServiceV1 core={0};setup(c,&json,&core);
    assert(argc>=2);
    if(!strcmp(argv[1],"guid")){
        assert(parse_rows(c,(Handle){0},"bag",1)&&c->staging.bag[0].id==UINT32_MAX);
        const double valid[]={1,2147483647,2147483648.0,4000000001.0};
        for(size_t i=0;i<sizeof(valid)/sizeof(*valid);i++){guid_value=valid[i];assert(parse_rows(c,(Handle){0},"bag",1));}
        const double invalid[]={0,-1,4294967296.0,1.5,NAN,INFINITY};
        for(size_t i=0;i<sizeof(invalid)/sizeof(*invalid);i++){guid_value=invalid[i];assert(!parse_rows(c,(Handle){0},"bag",1));}
        puts("PASS reference native: full UInt32 inventory identity and invalid boundaries");
    }else if(!strcmp(argv[1],"player")){
        CabbirdUnityPlayerServiceV1 player={0};player.snapshot=player_;c->player=&player;c->check.state=CHECK_AFTER;
        run_check(c,1,1000);assert(c->check.state==CHECK_FAILED);
        puts("PASS reference native: invalid player position replaces the old success result");
    }else if(!strcmp(argv[1],"cancel")){
        CheckResult result;cancel_reply=1;guid_value=0;strcpy(c->reply,"cancelled");
        assert(parse_check(c,&result)&&result.state==CHECK_STOPPED);
        cancel_reply=0;assert(!parse_check(c,&result));
        puts("PASS reference native: world-free cancellation parses without accepting invalid success");
    }else if(!strcmp(argv[1],"dll")){
        assert(argc==3);HMODULE dll=LoadLibraryA(argv[2]);assert(dll);
        CabbirdStatusV1 (CABBIRD_CALL *entry)(CabbirdPluginDescriptorV1 *)=(void*)GetProcAddress(dll,"CabbirdPluginEntryV1");assert(entry);
        CabbirdPluginDescriptorV1 d={0};assert(!OK(entry(&d)));d.struct_size=sizeof(d);d.api_major=1;assert(OK(entry(&d)));
        assert(d.id.size==strlen("local.shiny-egg-finder")&&!memcmp(d.id.data,"local.shiny-egg-finder",d.id.size));
        assert(d.version.size==strlen("0.2.3+local.clean-labels.1")&&!memcmp(d.version.data,"0.2.3+local.clean-labels.1",d.version.size));
        assert(d.on_load&&d.on_start&&d.on_update&&d.on_draw&&d.on_stop&&d.on_unload);
        void *state=(void*)1;assert(!OK(d.on_load(NULL,&state)));FreeLibrary(dll);
        puts("PASS installed DLL: public descriptor, version, callbacks and invalid-host boundary");
    }else assert(0);
    HeapFree(GetProcessHeap(),0,c);return 0;
}
