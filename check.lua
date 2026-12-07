-- Included in scan.lua after the shared definitions; Game-domain reads only.
if operation=="check" or operation=="poll" or operation=="cancel" then
    local key="__cabbird_shiny_egg_check"
    local function reply(state)
        return {schema=1,map=mapid,state=state,world=0,guid=0,before=0,after=0,name="",affix="",details=""}
    end
    local session=rawget(_G,key)
    if operation=="cancel" then rawset(_G,key,nil);return json(reply("cancelled"))end
    if operation=="poll" and (not session or session.epoch~=epoch)then return json(reply("changed"))end
    if operation=="poll" and session.map~=mapid then rawset(_G,key,nil);return json(reply("changed"))end
    definitions.checkFields=definitions.checkFields or {}
    local function member(o,name,kind,want)
        if not o then return nil end
        local cls=o:GetType();local cachekey=cls.FullName..":"..kind..":"..name
        local m=definitions.checkFields[cachekey]
        if m==nil then
            local t=cls
            for _=1,6 do
                if not t then break end
                if kind=="field" then m=t:GetField(name,flags)else m=t:GetProperty(name,flags)end
                if m then break end;t=t.BaseType
            end
            definitions.checkFields[cachekey]=m or false
        end
        if not m then return nil end
        local typename=kind=="field" and m.FieldType.FullName or m.PropertyType.FullName
        assert(not want or typename==want,"check member type changed: "..name)
        if kind=="field" then return m:GetValue(o),typename end
        return m:GetValue(o,nil),typename
    end
    local function generation(o)
        local index=member(o,"objIndex","property","System.UInt32")
        local version=member(o,"version","property","System.Int32")
        if index~=nil and version~=nil then return tostring(index)..":"..tostring(version)end
    end
    local function guidset()
        local store=property(W.petMgr,"m_PetStore","Lens.Gameplay.UI.PetStore")
        local eggs=assert(store:GetAllEgg(),"egg inventory unavailable")
        assert(eggs.Count<=4096,"egg inventory capacity exceeded")
        local set={};local e=eggs:GetEnumerator()
        while e:MoveNext()do
            local v=e.Current.Value;local id=num(v.guid)
            assert(id>0 and id<=4294967295 and id%1==0 and not set[id],"invalid inventory identity")
            set[id]={config=num(v.configId)}
        end
        e:Dispose();return set,eggs
    end
    local function unit_for(id)
        local mgr=assert(W.WorldMapMgr,"world unit manager unavailable")
        local unit=mgr:GetWorldMapUnit(id)
        if not unit then return nil end
        assert(num(member(unit,"WorldMapId","property","System.Int32"))==id,"world identity changed")
        if unit.ObjectType~=CS.Lens.Gameplay.Modules.Azur.EWorldObjectType.KiboEgg then return nil end
        local instance=member(unit,"WorldInstance","property","Azur.Gameplay.Units.World.IWorldInstance")
        if not instance then return nil end
        return unit,instance
    end
    if operation=="check" then
        rawset(_G,key,nil)
        assert(expected_map==mapid,"map changed before check")
        local selected,instance,best
        for _,id in ipairs(candidate_ids)do
            local server=map:GetServerData(id)
            if server and server.active and not server.complete then
                local u,v=unit_for(id)
                if u then
                    local p=u:GetCurrentPos()
                    local d=(num(p.x)-num(check_x))^2+(num(p.y)-num(check_y))^2+(num(p.z)-num(check_z))^2
                    if d<=80^2 and (not best or d<best)then selected,instance,best=u,v,d end
                end
            end
        end
        if not selected then return json(reply("no_loaded"))end
        local id=num(selected.WorldMapId);local sid=num(selected.SpawnerId)
        local sp=T.TDWorldSpawnerTable.GetData(sid)
        assert(num(sp.id)==sid and sp.ObjectType==CS.Lens.Gameplay.Modules.Azur.EWorldObjectType.KiboEgg,"egg spawner changed")
        local baseline=guidset()
        session={epoch=epoch,map=mapid,world=id,unit=tostring(selected.id),generation=generation(instance),spawner=sid,
            resource=num(sp.resourceId),name=text(sp.name),baseline=baseline,before=0,details="",polls=0}
        rawset(_G,key,session)
    end
    local out=reply("watch");out.world=session.world;out.name=session.name;out.before=session.before
    local server=map:GetServerData(session.world)
    local unit,instance=unit_for(session.world)
    local complete=server~=nil and server.complete
    if unit and (tostring(unit.id)~=session.unit or num(unit.SpawnerId)~=session.spawner or
        session.generation and generation(instance)~=session.generation)then
        rawset(_G,key,nil);out.state="changed";out.before=0;return json(out)
    end
    if not complete and (not unit or not server or not server.active)then
        rawset(_G,key,nil);out.state="changed";out.before=0;return json(out)
    end
    local detail={};local found,signature,conflict
    local function decode(list,typename)
        local count=typename=="System.UInt32[]" and list.Length or list.Count
        assert(count and count<=32,"check affix capacity exceeded")
        local ids,names={},{};local mode=1
        for i=0,count-1 do
            local id=num(list[i]);local a=assert(affixes[id],"unknown instance affix")
            ids[#ids+1]=id;names[#names+1]=a.name
            if a.kind==3 then mode=math.max(mode,a.mode==2 and 3 or 2)end
        end
        table.sort(ids);return mode,table.concat(names,", "),table.concat(ids,",")
    end
    local function sample(o,path)
        if not o then return end
        local cls=o:GetType()
        detail[#detail+1]=path..":"..cls.FullName
        for _,name in ipairs({"eggAffixs","eggAffix","affixList"})do
          for _,kind in ipairs({"field","property"})do
            local list,typ=member(o,name,kind)
            if list and (typ=="System.UInt32[]" or typ=="System.Collections.Generic.List`1[System.UInt32]")then
                local mode,names,ids=decode(list,typ)
                if signature and signature~=ids then conflict=true end
                signature=ids;found=mode;out.affix=names
                detail[#detail+1]=path.."."..name.."=["..ids.."]"
            end
          end
        end
        if operation=="check" then
            local fields=cls:GetFields(flags)
            for i=0,math.min(fields.Length,32)-1 do
                local f=fields[i];local typ=f.FieldType.FullName
                if typ=="System.Int32" or typ=="System.UInt32" or typ=="System.Boolean" or typ=="System.Int64" or typ=="System.UInt64" then
                    detail[#detail+1]=path.."."..f.Name.."="..tostring(f:GetValue(o))
                end
            end
        end
    end
    if not complete then
        sample(unit,"unit");sample(instance,"instance")
        local sync=member(server,"_syncData","field","Azur.Gameplay.World.Service.Map.SyncData")
        sample(sync,"sync")
        local data=member(instance,"data","field")
        sample(data,"instance.data")
        local controller=member(instance,"m_WorldItemController","field")
        sample(controller,"controller")
        -- Only this already-loaded object's root components, never a scene walk.
        if operation=="check" then
            local go=member(instance,"gameObject","property","UnityEngine.GameObject")
            if go then
                local components=go:GetComponents(typeof(CS.UnityEngine.MonoBehaviour))
                assert(components.Length<=64,"component capacity exceeded")
                for i=0,math.min(components.Length,16)-1 do sample(components[i],"component"..i)end
            end
        end
        out.before=conflict and 0 or found or 0
        session.before=out.before
        out.details=table.concat(detail,"; "):sub(1,4000)
        session.details=out.details
    else
        out.details=session.details
    end
    if operation=="poll" then
        session.polls=session.polls+1
        local current,eggs=guidset();local fresh={};local removed=false
        for id,old in pairs(session.baseline)do
            if not current[id] or current[id].config~=old.config then removed=true end
        end
        for id in pairs(current)do if not session.baseline[id]then fresh[#fresh+1]=id end end
        if #fresh>1 or removed then out.state="ambiguous"
        elseif #fresh==1 then
            -- Actual bag evidence is valid; temporal proximity alone never proves source.
            local id=fresh[1];local e=eggs[id];local c=assert(byId[num(e.configId)],"new egg configuration unavailable")
            local match=false
            for _,cfg in ipairs(byWorld[session.resource]or{})do if cfg.id==c.id then match=true end end
            -- Inventory and world completion can arrive in either order.
            if complete or not match then
                out.guid=id;out.name=c.name
                out.after,out.affix=decode(assert(e.affixList),"System.Collections.Generic.List`1[System.UInt32]")
                out.state=complete and match and "after" or "unrelated"
            end
        end
        if out.state=="watch" and session.polls>=60 then out.state="timeout"end
    end
    if out.state~="watch" then rawset(_G,key,nil)end
    return json(out)
end
