-- A pure 2D transit line: trains run around the route, stops mark its corners. Edit `route` while
-- the game runs and reload: trains keep their leg and progress and follow the new line.
local route = {{-6, -3}, {-6, 3}, {6, 3}, {6, -3}}

local function quad(name, h)
    return {name = name, positions = {-h, -h, 0, h, -h, 0, h, h, 0, -h, h, 0}, indices = {1, 2, 3, 1, 3, 4}}
end

-- Point at `progress` (0..1) along leg `leg` (1-based), wrapping legs onto the current route.
local function along(leg, progress)
    local a = route[(leg - 1) % #route + 1]
    local b = route[leg % #route + 1]
    return a[1] + (b[1] - a[1]) * progress, a[2] + (b[2] - a[2]) * progress
end

local function length(leg)
    local x0, y0 = along(leg, 0)
    local x1, y1 = along(leg, 1)
    return math.max(math.sqrt((x1 - x0) ^ 2 + (y1 - y0) ^ 2), 0.001)
end

return {
    name = "transit",
    register = function(api)
        api.component("transit.Train", {leg = api.integer{default = 1, min = 1}, progress = api.number{}, speed = api.number{default = 2}})
        api.component("transit.Stop", {index = api.integer{default = 1, min = 1}})

        api.system{
            name = "transit.build", phase = "pregame",
            writes = {"core.Transform", "core.MeshInstance", "core.Canvas", "core.Lens", "transit.Train", "transit.Stop"},
            run = function(ctx)
                if ctx.tick ~= 0 then return end
                local stopMesh, trainMesh = ctx:mesh(quad("stop", 0.5)), ctx:mesh(quad("train", 0.35))
                local stop = ctx:material{name = "stop", base_color = {0.9, 0.9, 0.85}}
                local train = ctx:material{name = "train", base_color = {0.9, 0.3, 0.1}}
                for i = 1, 8 do
                    ctx:spawn{["core.Transform"] = {},  -- stop
                              ["core.MeshInstance"] = {mesh = stopMesh, materials = {stop}},
                              ["core.Canvas"] = {layer = 0, order = i},
                              ["transit.Stop"] = {index = i}}
                end
                for i = 1, 3 do
                    ctx:spawn{["core.Transform"] = {},  -- train
                              ["core.MeshInstance"] = {mesh = trainMesh, materials = {train}},
                              ["core.Canvas"] = {layer = 1, order = i},
                              ["transit.Train"] = {leg = i, progress = ctx:random(), speed = 1.5 + ctx:random()}}
                end
                ctx:spawn{["core.Transform"] = {position = {0, 0, 10}}, ["core.Lens"] = {orthographic = true, height = 10}}
            end,
        }

        api.system{
            name = "transit.move", phase = "pregame", after = {"transit.build"}, writes = {"transit.Train", "core.Transform"},
            run = function(ctx)
                ctx:query({"transit.Train", "core.Transform"}, function(b)
                    local t, p = b.Train, b.Transform.position
                    for i = 1, b.n do
                        local leg = (t.leg[i] - 1) % #route + 1
                        local progress = t.progress[i] + t.speed[i] * ctx.dt / length(leg)
                        while progress >= 1 do
                            progress = progress - 1
                            leg = leg % #route + 1
                        end
                        t.leg[i], t.progress[i] = leg, progress
                        p.x[i], p.y[i] = along(leg, progress)
                    end
                end)
            end,
        }

        -- Stops sit on the route corners; spare stops hide behind the first one.
        api.system{
            name = "transit.stops", phase = "postgame", reads = {"transit.Stop"}, writes = {"core.Transform"},
            run = function(ctx)
                ctx:query({"transit.Stop", "core.Transform"}, function(b)
                    local p = b.Transform.position
                    for i = 1, b.n do
                        local corner = route[b.Stop.index[i]] or route[1]
                        p.x[i], p.y[i] = corner[1], corner[2]
                    end
                end)
            end,
        }
    end,
}
