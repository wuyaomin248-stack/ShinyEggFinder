/* Single-egg check orchestration; all game reads stay on the Game callback. */
static void request_check(Context *c) {
    AcquireSRWLockShared(&c->lock);int watching=c->check.state==CHECK_WATCHING;ReleaseSRWLockShared(&c->lock);
    if(c->started&&!watching)InterlockedCompareExchange(&c->check_requested,1,0);
}
static void CABBIRD_CALL check_hotkey(void *raw,Handle hotkey,const CabbirdInputSnapshotV1 *snapshot) {
    (void)hotkey;(void)snapshot;request_check(raw);
}
static int parse_check(Context *c,CheckResult *out) {
    static const char *states[]={"watch","after","ambiguous","changed","timeout","cancelled","no_loaded","unrelated"};
    Handle doc={0};if(!OK(c->json->parse(c->json->user,sv(c->reply),&doc)))return 0;
    memset(out,0,sizeof(*out));int schema=0,map=0;char state[32];
    int good=integer(c,doc,"schema",1,1,&schema)&&integer(c,doc,"map",0,INT32_MAX,&map)&&
        string(c,doc,"state",state,sizeof(state))&&unsigned_number(c,doc,"world",&out->world)&&
        unsigned_number(c,doc,"guid",&out->guid)&&integer(c,doc,"before",0,3,&out->before)&&
        integer(c,doc,"after",0,3,&out->after)&&string(c,doc,"name",out->name,sizeof(out->name))&&
        string(c,doc,"affix",out->affix,sizeof(out->affix));
    if(good){for(size_t i=0;i<sizeof(states)/sizeof(*states);i++)if(!strcmp(state,states[i]))out->state=(int)i+1;good=out->state!=0;}
    if(good&&map==0)good=out->state==CHECK_STOPPED||out->state==CHECK_MOVED;
    if(good&&(out->state==CHECK_AFTER||out->state==CHECK_UNRELATED))good=out->guid!=0&&out->after!=0;
    if(good&&out->state==CHECK_WATCHING)good=out->world!=0;
    if(!good)string(c,doc,"error",c->bridge.error,sizeof(c->bridge.error));
    c->json->release(c->json->user,doc);return good;
}
static void run_check(Context *c,int command,ULONGLONG now) {
    if(command==1){
        CabbirdUnityPlayerSnapshotV1 p={0};p.struct_size=sizeof(p);
        int valid=OK(c->player->snapshot(c->player->user,&p))&&(p.flags&CABBIRD_UNITY_PLAYER_V1_VALID);
        for(int i=0;i<3;i++)if(!isfinite(p.position[i])||fabs(p.position[i])>1e7)valid=0;
        if(!valid){
            AcquireSRWLockExclusive(&c->lock);memset(&c->check,0,sizeof(c->check));c->check.state=CHECK_FAILED;ReleaseSRWLockExclusive(&c->lock);return;
        }
        memcpy(c->check_origin,p.position,sizeof(c->check_origin));
    }
    c->bridge.error[0]=0;
    c->reply[0]=command==1?'B':command==2?'C':'P';c->reply[1]=0;
    CabbirdStatusV1 st=c->runtime->with_runtime(c->runtime->user,inspect,c);CheckResult result={0};
    if(!OK(st)||!parse_check(c,&result)){
        result.state=CHECK_FAILED;
        log_message(c,2,c->bridge.error[0]?c->bridge.error:"invalid single-egg check response");
    }
    AcquireSRWLockExclusive(&c->lock);int changed=c->check.state!=result.state||c->check.before!=result.before||c->check.after!=result.after||c->check.guid!=result.guid;
    c->check=result;ReleaseSRWLockExclusive(&c->lock);
    if(command==1&&result.state==CHECK_WATCHING)c->check_until=now+60000;
    c->next_check=now+1000;
    if(OK(st)&&result.state!=CHECK_FAILED&&(command==1||changed)){
        log_message(c,1,"ShinyEggFinder single-egg evidence:");log_message(c,1,c->reply);
    }
}
static void update_check(Context *c,ULONGLONG now) {
    int command=InterlockedExchange(&c->check_requested,0);
    AcquireSRWLockShared(&c->lock);int watching=c->check.state==CHECK_WATCHING;ReleaseSRWLockShared(&c->lock);
    if(command==2){run_check(c,2,now);return;}
    if(command==1&&!watching){run_check(c,1,now);return;}
    if(watching&&now>=c->check_until){
        run_check(c,2,now);AcquireSRWLockExclusive(&c->lock);c->check.state=CHECK_EXPIRED;ReleaseSRWLockExclusive(&c->lock);return;
    }
    if(watching&&now>=c->next_check)run_check(c,0,now);
}
static void draw_check(Context *c,const CabbirdUiServiceV1 *ui,const CheckResult *r) {
    int watching=r->state==CHECK_WATCHING;
    if(ui->button_enabled(ui->user,sv(c->words[CHECK_START]),0,0,!watching))request_check(c);
    if(watching){ui->same_line(ui->user,0,10);if(ui->button(ui->user,sv(c->words[CHECK_CANCEL]),0,0))InterlockedExchange(&c->check_requested,2);}
    if(!r->state)return;
    static const int labels[]={CHECK_WATCH,CHECK_AFTER_WORD,CHECK_AMBIGUOUS,CHECK_CHANGED,CHECK_TIMEOUT,CHECK_CANCELLED,CHECK_NOLOADED,CHECK_UNRELATED_WORD,CHECK_ERROR};
    ui->text_wrapped(ui->user,sv(c->words[labels[r->state-1]]));
    char id[24],line[640];snprintf(id,sizeof(id),"%u",r->world);
    CabbirdStringViewV1 args[]={sv(r->name),sv(id)};
    if(r->world){format(c,keys[CHECK_TARGET],fallbacks[CHECK_TARGET],args,2,line,sizeof(line));ui->text_wrapped(ui->user,sv(line));}
    if(r->guid){
        snprintf(id,sizeof(id),"%u",r->guid);CabbirdStringViewV1 a[]={sv(id),sv(r->name)};
        format(c,keys[CHECK_BAG],fallbacks[CHECK_BAG],a,2,line,sizeof(line));ui->text_wrapped(ui->user,sv(line));
    }
    ui->separator(ui->user);
}
