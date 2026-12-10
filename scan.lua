-- SPDX-License-Identifier: AGPL-3.0-only
-- Read-only egg locations. The cached closure owns plain Lua data, never game objects.
local key="__cabbird_egg_markers"
local cache=rawget(_G,key)
if type(cache)~="table" or cache.epoch~=cache_epoch then
    cache={epoch=cache_epoch}
    rawset(_G,key,cache)
    -- Retire the previous research caches when updating an existing session.
    rawset(_G,"__cabbird_shiny_egg_definitions",nil)
    rawset(_G,"__cabbird_shiny_egg_check",nil)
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
        if k=="string" then return quote(v) end
        if k=="number" then return string.format("%.17g",num(v)) end
        if k=="boolean" then return v and "true" or "false" end
        if k=="table" then
            local a={}
            if v.array then
                for i=1,#v do a[#a+1]=json(v[i]) end
                return "["..table.concat(a,",").."]"
            end
            for name,value in pairs(v) do a[#a+1]=quote(name)..":"..json(value) end
            table.sort(a);return "{"..table.concat(a,",").."}"
        end
        error("unsupported JSON value")
    end
    cache.scan=function(operation)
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
            local function text(s)
                local v=s and s.value
                assert(type(v)=="string","localized game text unavailable")
                return (v:gsub("<[^>]*>",""))
            end
            local map=assert(W.service and W.service.map,"world map unavailable")
            assert(map.IsScenePrepared,"world map not prepared")
            local mapid=num(field(field(map,"m_Local","Azur.Gameplay.World.Service.Map.LocalMap"),"m_CacheMapId","System.Int32"))
            assert(mapid>0 and mapid%1==0,"not in a world map")
            if operation=="map" then return json({schema=2,map=mapid}) end
            assert(operation=="scan" or operation=="step","unsupported scanner operation")
            if not cache.colors then
                local colors,qualities={},{}
                -- Colors are optional. Missing or mixed quality data uses neutral gray.
                local good=pcall(function()
                    local it=assert(T.TDPetEggTable.GetInstance()):GetEnumerator()
                    local n=0
                    while it:MoveNext() do
                        n=n+1;assert(n<=256,"egg definition capacity exceeded")
                        local r=it.Current.Value;local wid=num(r.worldItemId)
                        local valid,color=pcall(function()
                            local id=num(r.rare);assert(id>0 and id<=16 and id%1==0)
                            if qualities[id] then return qualities[id] end
                            local q=T.TDRarityTable.GetData(id);assert(num(q.id)==id)
                            local hex=tostring(q.colorCircle):gsub("^#","")
                            assert((#hex==6 or #hex==8) and not hex:find("[^%x]"))
                            local rgb=tonumber(hex:sub(1,6),16);qualities[id]=rgb;return rgb
                        end)
                        color=valid and color or 12500670
                        if colors[wid] and colors[wid]~=color then color=12500670 end
                        colors[wid]=color
                    end
                    it:Dispose()
                end)
                cache.colors=good and colors or {}
            end
            if operation=="scan" then
                local dynamic=map:GetDynamicObjects()
                local static=map:GetObjectsIdByType(mapid,CS.Lens.Gameplay.Modules.Azur.EWorldObjectType.KiboEgg)
                assert(dynamic and dynamic.Count<=8192,"dynamic world object capacity exceeded")
                assert(static and static.Count<=8192,"static world object capacity exceeded")
                local queue,seen={},{}
                for _,source in ipairs({{dynamic,true},{static,false}}) do
                    for i=0,source[1].Count-1 do
                        local id=num(source[1][i]);assert(id>0 and id<=2147483647 and id%1==0,"invalid world identity")
                        if not seen[id] then assert(#queue<16384,"world object scan capacity exceeded");queue[#queue+1]={id,source[2]};seen[id]=true end
                    end
                end
                cache.pending={map=mapid,queue=queue,done=0,rows={array=true},excluded=0,considered=0,spawners={}}
            end
            local p=assert(cache.pending,"scan was not started")
            assert(p.map==mapid,"map changed during scan; scan again")
            -- At most 128 world records per Game callback, including non-egg objects.
            local last=math.min(p.done+128,#p.queue)
            for i=p.done+1,last do
                local id,dynamic=p.queue[i][1],p.queue[i][2]
                local cfg=dynamic and map:GetDynamicData(id) or T.TDWorldmapTable.GetData(id,mapid)
                assert(cfg,"world object configuration unavailable")
                assert(dynamic and num(cfg.worldMapId)==id and num(cfg.mapId)==mapid or
                    not dynamic and num(cfg.id)==id and num(cfg.cityId)==mapid,"world object identity changed")
                local sid=num(cfg.spawnerId);local sp=p.spawners[sid]
                if sp==nil then
                    local r=T.TDWorldSpawnerTable.GetData(sid)
                    assert(num(r.id)==sid,"spawner configuration unavailable")
                    sp=false
                    if r.ObjectType==CS.Lens.Gameplay.Modules.Azur.EWorldObjectType.KiboEgg then
                        sp={name=text(r.name),color=cache.colors[num(r.resourceId)] or 12500670}
                    end
                    p.spawners[sid]=sp
                end
                if sp then
                    p.considered=p.considered+1
                    local server=map:GetServerData(id)
                    if server and (server.complete or not server.active) then
                        p.excluded=p.excluded+1
                    else
                        local pos=dynamic and cfg.pos or cfg.Position
                        if server and field(server,"hasBornPositionSet","System.Boolean",true) then
                            pos=field(server,"bornPosition","UnityEngine.Vector3")
                        end
                        assert(pos,"egg position unavailable")
                        local x,y,z=num(pos.x),num(pos.y),num(pos.z)
                        assert(math.abs(x)<=1e7 and math.abs(y)<=1e7 and math.abs(z)<=1e7,"invalid egg position")
                        assert(#p.rows<256,"world egg capacity exceeded")
                        p.rows[#p.rows+1]={id=id,map=mapid,name=sp.name,x=x,y=y,z=z,color=sp.color}
                    end
                end
            end
            p.done=last
            if last<#p.queue then return json({schema=2,map=mapid,scanning=true,done=last,total=#p.queue}) end
            cache.pending=nil
            return json({schema=2,map=mapid,scanning=false,rows=p.rows,excluded=p.excluded,considered=p.considered})
        end)
        if ok then return result end
        cache.pending=nil
        return '{"error":'..quote(tostring(result):sub(1,240))..'}'
    end
end
return cache.scan(operation)
