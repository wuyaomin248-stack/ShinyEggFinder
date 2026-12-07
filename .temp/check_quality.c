/* Verify compact production labels while preserving quality-derived geometry colors. */
#ifndef PLUGIN_SOURCE
#define PLUGIN_SOURCE "../plugin.c"
#endif
#include PLUGIN_SOURCE
#include <assert.h>
static uint32_t expected_color;
static const char *forbidden_label,*expected_text;
static unsigned colored_text,lines,ui_lines;
static int CABBIRD_CALL project_(void *u,const double p[3],float s[2],double *d){(void)u;(void)p;s[0]=100;s[1]=100;*d=1;return 1;}
static int CABBIRD_CALL measure_(void *u,CabbirdStringViewV1 s,float scale,float *w,float *h){(void)u;(void)s;(void)scale;*w=300;*h=20;return 1;}
static int CABBIRD_CALL text_(void *u,CabbirdStringViewV1 s,float x,float y,uint32_t color,float scale){
 (void)u;(void)x;(void)y;(void)scale;
 assert(!strcmp(s.data,expected_text));assert(!strstr(s.data,forbidden_label));assert(!strstr(s.data,"candidate"));assert(!strchr(s.data,'['));
 if(color!=CABBIRD_RGBA_V1(0,0,0,230)){assert(color==expected_color);++colored_text;}return 1;
}
static int CABBIRD_CALL line_(void *u,float x,float y,float xx,float yy,uint32_t color,float width){(void)u;(void)x;(void)y;(void)xx;(void)yy;(void)width;assert(color==expected_color);++lines;return 1;}
static CabbirdStatusV1 CABBIRD_CALL begin_(void *u,Handle h,uint32_t f,int32_t *show){(void)u;(void)h;(void)f;*show=1;return status(0,NULL);}
static CabbirdStatusV1 CABBIRD_CALL end_(void *u,Handle h){(void)u;(void)h;return status(0,NULL);}
static int CABBIRD_CALL button_(void *u,CabbirdStringViewV1 s,float x,float y){(void)u;(void)s;(void)x;(void)y;return 0;}
static int CABBIRD_CALL enabled_(void *u,CabbirdStringViewV1 s,float x,float y,int yes){(void)yes;return button_(u,s,x,y);}
static int CABBIRD_CALL checkbox_(void *u,CabbirdStringViewV1 s,int *v){(void)u;(void)s;(void)v;return 0;}
static void CABBIRD_CALL same_(void *u,float x,float y){(void)u;(void)x;(void)y;}
static void CABBIRD_CALL empty_(void *u){(void)u;}
static void CABBIRD_CALL ui_text_(void *u,CabbirdStringViewV1 s){
 (void)u;assert(s.data);assert(!strstr(s.data,"HIDDEN_"));assert(!strstr(s.data,"Before pickup:"));assert(!strstr(s.data,"Bag affixes"));assert(!strstr(s.data,"Bag flash affixes"));++ui_lines;
}
static int CABBIRD_CALL tabs_(void *u,CabbirdStringViewV1 s,uint32_t f){(void)u;(void)s;(void)f;return 1;}
static int CABBIRD_CALL tab_(void *u,CabbirdStringViewV1 s,int *o,uint32_t f,int e){(void)u;(void)s;(void)o;(void)f;(void)e;return 1;}
static CabbirdStatusV1 CABBIRD_CALL translate_(void *u,CabbirdStringViewV1 key,CabbirdStringViewV1 fallback,const CabbirdStringViewV1 *args,size_t count,char *out,size_t *cap){
 (void)u;if(!strcmp(key.data,"result.summary"))assert(count==3);if(!strcmp(key.data,"check.bag"))assert(count==2);
 int n=snprintf(out,*cap,"%.*s",(int)fallback.size,fallback.data);assert(n>=0&&(size_t)n<*cap);
 for(size_t i=0;i<count;i++){int added=snprintf(out+n,*cap-(size_t)n," %.*s",(int)args[i].size,args[i].data);assert(added>=0&&(size_t)added<*cap-(size_t)n);n+=added;}
 *cap=(size_t)n;return status(0,NULL);
}
int main(void){
 Context *c=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*c));assert(c);InitializeSRWLock(&c->lock);
 c->started=1;c->settings.markers=1;c->settings.potential=1;c->model.sampled=GetTickCount64();c->model.count=1;
 strcpy(c->words[QUALITY_UNKNOWN],"Quality unknown");strcpy(c->words[POOL_WORD],"candidate");
 Row *r=&c->model.rows[0];r->available=1;r->evidence=POOL;strcpy(r->name,"egg");
 CabbirdUnityOverlayFrameV1 f={0};f.struct_size=sizeof(f);f.viewport_width=1920;f.viewport_height=1080;f.project=project_;f.measure_text=measure_;f.draw_text=text_;f.draw_line=line_;
 const uint32_t rgb[]={0xd9e1e8,0x459bff,0xb784ff};const char *labels[]={"Common","Rare","Epic"};expected_text="egg";
 for(unsigned i=0;i<3;i++){r->quality=(int)i+2;r->color=rgb[i];strcpy(r->quality_name,labels[i]);forbidden_label=labels[i];expected_color=CABBIRD_RGBA_V1((rgb[i]>>16)&255,(rgb[i]>>8)&255,rgb[i]&255,255);overlay(c,&f);}
 r->quality=0;r->color=0xffffff;r->quality_name[0]=0;forbidden_label="Quality unknown";expected_color=CABBIRD_RGBA_V1(190,190,190,255);overlay(c,&f);
 c->has_origin=1;r->pos[0]=3;r->pos[1]=4;expected_text="egg 5m";overlay(c,&f);assert(colored_text==5&&lines==20);
 puts("PASS compact overlay: name/distance only, all original quality RGB values and unknown gray preserved");
 strcpy(r->quality_name,"HIDDEN_QUALITY");strcpy(r->affix,"HIDDEN_AFFIX");strcpy(c->words[POOL_WORD],"HIDDEN_POOL");strcpy(c->words[BOOST_WORD],"HIDDEN_BOOST");
 c->model.bag_count=1;c->model.bag[0]=*r;c->model.bag[0].evidence=BOOST;
 c->check=(CheckResult){.state=CHECK_AFTER,.world=201,.guid=301,.before=3,.after=3};strcpy(c->check.name,"bag-egg");strcpy(c->check.affix,"HIDDEN_CHECK_AFFIX");
 CabbirdWindowServiceV1 windows={0};windows.begin=begin_;windows.end=end_;c->windows=&windows;
 CabbirdLocalizationServiceV1 locale={0};locale.translate=translate_;c->locale=&locale;
 CabbirdUiServiceV1 ui={0};ui.button=button_;ui.button_enabled=enabled_;ui.checkbox=checkbox_;ui.same_line=same_;ui.text=ui_text_;ui.text_wrapped=ui_text_;ui.separator=empty_;ui.begin_tab_bar=tabs_;ui.begin_tab_item=tab_;ui.end_tab_bar=empty_;ui.end_tab_item=empty_;
 draw(c,&ui);assert(ui_lines>=6);HeapFree(GetProcessHeap(),0,c);
 puts("PASS compact UI: world, bag, summary and single-egg result omit quality/affix evidence");return 0;
}
