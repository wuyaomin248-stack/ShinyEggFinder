-- SPDX-License-Identifier: AGPL-3.0-only
-- World objects expose spawner/state, while bag instances expose actual affixes.
-- No network requests, movement, collection, incubation or game-state writes.
-- Cancellation must also work while the world or Lua game bindings are unavailable.
if operation=="cancel" then
    rawset(_G,"__cabbird_shiny_egg_check",nil)
    return '{"schema":1,"map":0,"state":"cancelled","world":0,"guid":0,"before":0,"after":0,"name":"","affix":"","details":""}'
end
local ok,result=pcall(function()
    local T=CS.Azur.Gameplay.Table
    local W=CS.Lens.Gameplay.Modules.Azur.AzurWorld
    local flags=CS.System.Enum.Parse(typeof(CS.System.Reflection.BindingFlags),"Instance, Public, NonPublic")
    local function field(o,name,want,optional)
        assert(o,"missing owner: "..name)
        local f=o:GetType():GetField(name,flags)
        if not f and optional then return nil end
        assert(f,"missing field: "..name)
        assert(f.FieldType.FullName==want,"field type changed: "..name)
        return f:GetValue(o)
    end
    local function property(o,name,want)
        local p=assert(o:GetType():GetProperty(name,flags),"missing property: "..name)
        assert(p.PropertyType.FullName==want,"property type changed: "..name)
        return p:GetValue(o,nil)
    end
    local function text(s)
        local v=s and s.value
        assert(type(v)=="string","localized game text unavailable")
        return (v:gsub("<[^>]*>",""))
    end
    local function each(tableApi,limit,fn)
        local e=assert(tableApi.GetInstance()):GetEnumerator()
        local n=0
        while e:MoveNext() do
            n=n+1;assert(n<=limit,"table capacity exceeded")
            fn(e.Current.Value)
        end
        e:Dispose()
    end
    local function num(n)
        n=tonumber(n);assert(n and n==n and math.abs(n)<1e12,"invalid number")
        return n
    end
    local function quote(s)
        assert(type(s)=="string" and #s<=4096,"text capacity exceeded")
        return '"'..s:gsub('[%z\1-\31\\"]',function(c)
            if c=='"' then return '\\"' end
            if c=='\\' then return '\\\\' end
            return string.format('\\u%04x',string.byte(c))
        end)..'"'
    end
    local function json(v)
        local k=type(v)
        if k=="string"then return quote(v)end
        if k=="number"then return string.format("%.17g",num(v))end
        if k=="boolean"then return v and "true"or"false"end
        if k=="table"then
            local a={}
            if v.array then
                for i=1,#v do a[#a+1]=json(v[i])end
                return "["..table.concat(a,",").."]"
            end
            for key,value in pairs(v)do a[#a+1]=quote(key)..":"..json(value)end
            table.sort(a);return "{"..table.concat(a,",").."}"
        end
        error("unsupported JSON value")
    end
    local map=assert(W.service and W.service.map,"world map unavailable")
    assert(map.IsScenePrepared,"world map not prepared")
    local mapid=num(field(field(map,"m_Local","Azur.Gameplay.World.Service.Map.LocalMap"),"m_CacheMapId","System.Int32"))
    assert(mapid>0,"not in a world map")
    if operation=="map"then return json({schema=1,map=mapid})end
    -- One bounded cache per loaded generation, containing plain data only.
    -- World state, object lists and inventory affixes are always read afresh.
    local epoch=cache_epoch or 0
    local definitions=rawget(_G,"__cabbird_shiny_egg_definitions")
    if type(definitions)~="table" or definitions.epoch~=epoch then
        local affixes={};local flashCount=0
        each(T.TDEggAffixTable,128,function(r)
            local a={id=num(r.id),kind=num(r.affixtype),mode=num(r.type),name=text(r.name),description=text(r.affixtxt)}
            -- These literals are game data used for compatibility, not UI text.
            if a.kind==3 then
                assert(a.name:find("\233\151\170\229\133\137",1,true) and a.description:find("\233\151\170\229\133\137",1,true),"flash affix contract changed")
                assert(a.mode==1 or a.mode==2,"unsupported flash affix mode")
                flashCount=flashCount+1
            end
            affixes[a.id]=a
        end)
        assert(flashCount>=2,"flash affix definitions unavailable")
        local byWorld,byId,qualities={},{},{}
        local qualityProblem=""
        local function quality(row)
            local good,value=pcall(function()
                local id=num(row.rare)
                assert(id>0 and id<=16 and id%1==0,"invalid egg quality")
                if qualities[id]then return qualities[id]end
                local r=T.TDRarityTable.GetData(id)
                assert(num(r.id)==id,"quality definition unavailable")
                local name=text(r.rarityName)
                if name==""then name=text(r.name)end
                local hex=tostring(r.colorCircle):gsub("^#","")
                assert(#name>0 and #name<64 and (#hex==6 or #hex==8) and not hex:find("[^%x]"),"quality label/color unavailable: id="..id.." name="..name.." color="..hex.." circle="..tostring(r.colorCircle))
                local q={id=id,name=name,color=tonumber(hex:sub(1,6),16)}
                qualities[id]=q;return q
            end)
            if not good and qualityProblem==""then qualityProblem=tostring(value):sub(1,200)end
            return good and value or {id=0,name="",color=12500670}
        end
        each(T.TDPetEggTable,256,function(r)
            local id,wid=num(r.id),num(r.worldItemId)
            local c={id=id,name=text(r.name),potential=false,quality=quality(r)}
            local weights=r.affixweight;assert(weights and weights.Count<=128,"affix pool unavailable")
            for i=0,weights.Count-1 do
                local p=weights[i];assert(p.Count==2,"affix pool shape changed")
                local weight=num(p[1]);assert(weight>=0 and weight%1==0,"invalid affix weight")
                if weight>0 then
                    local a=assert(affixes[num(p[0])],"unknown weighted egg affix")
                    if a.kind==3 then c.potential=true end
                end
            end
            local amount=r.affixquantityweight;assert(amount and amount.Count<=32,"affix quantity unavailable")
            local canRoll=false
            for i=0,amount.Count-1 do
                local p=amount[i];assert(p.Count==2,"affix quantity shape changed")
                local count,weight=num(p[0]),num(p[1])
                assert(count>=0 and count%1==0 and weight>=0 and weight%1==0,"invalid affix quantity weight")
                if count>0 and weight>0 then canRoll=true end
            end
            c.potential=c.potential and canRoll
            byId[id]=c
            byWorld[wid]=byWorld[wid]or{};table.insert(byWorld[wid],c)
        end)
        definitions={epoch=epoch,affixes=affixes,byWorld=byWorld,byId=byId,qualityProblem=qualityProblem}
        rawset(_G,"__cabbird_shiny_egg_definitions",definitions)
    end
    local affixes,byWorld,byId=definitions.affixes,definitions.byWorld,definitions.byId
    -- @include check.lua
    local rows={array=true};local seen={};local excluded,unknown,considered=0,0,0
    local function add(id,dynamic)
        if seen[id]then return end;seen[id]=true
        local cfg=dynamic and map:GetDynamicData(id)or T.TDWorldmapTable.GetData(id,mapid)
        local valid=dynamic and num(cfg.worldMapId)==id and num(cfg.mapId)==mapid or not dynamic and num(cfg.id)==id and num(cfg.cityId)==mapid
        assert(valid,"world object configuration unavailable")
        local sid=num(cfg.spawnerId);local sp=T.TDWorldSpawnerTable.GetData(sid)
        assert(num(sp.id)==sid,"spawner configuration unavailable")
        if sp.ObjectType~=CS.Lens.Gameplay.Modules.Azur.EWorldObjectType.KiboEgg then return end
        considered=considered+1
        local server=map:GetServerData(id)
        if server and (server.complete or not server.active)then excluded=excluded+1;return end
        local p=dynamic and cfg.pos or cfg.Position
        if server and field(server,"hasBornPositionSet","System.Boolean",true) then
            p=field(server,"bornPosition","UnityEngine.Vector3")
        end
        assert(p,"egg position unavailable")
        local confirmed=server~=nil and server.active and not server.complete
        local candidates=byWorld[num(sp.resourceId)]or{}
        local q=candidates[1] and candidates[1].quality
        for _,c in ipairs(candidates)do if q and q.id~=c.quality.id then q=nil;break end end
        q=q or {id=0,name="",color=12500670}
        local evidence="unknown";local possible=0
        for _,c in ipairs(candidates)do if c.potential then possible=possible+1 end end
        -- A shared visual resource is insufficient when its configurations disagree.
        if #candidates>0 and possible==#candidates then evidence="pool"
        elseif #candidates>0 and possible==0 then evidence="no_affix_pool" end
        if not confirmed then evidence="unknown"end
        if evidence=="unknown"then unknown=unknown+1 end
        assert(#rows<256,"world egg capacity exceeded")
        rows[#rows+1]={id=id,map=mapid,spawner=sid,x=num(p.x),y=num(p.y),z=num(p.z),
            name=text(sp.name),evidence=evidence,available=confirmed,configs=#candidates,
            quality=q.id,qualityName=q.name,qualityColor=q.color,
            eggId=#candidates==1 and candidates[1].id or 0}
    end
    local dynamic=map:GetDynamicObjects();assert(dynamic and dynamic.Count<=8192,"dynamic world object capacity exceeded")
    for i=0,dynamic.Count-1 do add(num(dynamic[i]),true)end
    local static=map:GetObjectsIdByType(mapid,CS.Lens.Gameplay.Modules.Azur.EWorldObjectType.KiboEgg)
    assert(static and static.Count<=4096,"static world object capacity exceeded")
    for i=0,static.Count-1 do add(num(static[i]),false)end
    local bag={array=true};local inventory=0
    local store=property(W.petMgr,"m_PetStore","Lens.Gameplay.UI.PetStore")
    local eggs=assert(store:GetAllEgg(),"egg inventory unavailable")
    local it=eggs:GetEnumerator()
    while it:MoveNext()do
        inventory=inventory+1;assert(inventory<=4096,"egg inventory capacity exceeded")
        local e=it.Current.Value;local list=assert(e.affixList,"egg affixes unavailable")
        assert(list.Count<=32,"egg affix capacity exceeded")
        local mode=0;local names={}
        for i=0,list.Count-1 do
            local a=affixes[num(list[i])];assert(a,"unknown egg affix")
            if a.kind==3 then mode=math.max(mode,a.mode);names[#names+1]=a.name end
        end
        if mode>0 then
            local c=byId[num(e.configId)];assert(c,"inventory egg configuration unavailable")
            assert(#bag<256,"special inventory capacity exceeded")
            bag[#bag+1]={id=num(e.guid),eggId=c.id,name=c.name,evidence=mode==2 and "guaranteed"or"boost",affix=table.concat(names,", "),
                quality=c.quality.id,qualityName=c.quality.name,qualityColor=c.quality.color}
        end
    end
    it:Dispose()
    return json({schema=1,map=mapid,rows=rows,bag=bag,inventory=inventory,excluded=excluded,unknown=unknown,considered=considered,qualityProblem=definitions.qualityProblem})
end)
if ok then return result end
if operation=="check" or operation=="poll" then rawset(_G,"__cabbird_shiny_egg_check",nil)end
local s=tostring(result):gsub('[%z\1-\31\\"]',' ')
return '{"error":"'..s..'"}'
