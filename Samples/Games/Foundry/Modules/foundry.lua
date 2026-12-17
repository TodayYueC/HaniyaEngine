-- A single content graph feeds a 3D crate and a 2D sign. Inputs may follow their users.
return {
    name = "foundry",
    register = function(api)
        api.generator{key="sign", op="paint", inputs={"board", "tiles"}, lifetime="load"}
        api.generator{key="tiles", op="checker", params={width=64, height=32, tile=8}, lifetime="load", seed=19}
        api.generator{key="board", op="panel", params={width=4, height=2}}
        api.generator{key="crate", op="box", params={width=3, height=3, depth=2}}

        api.system{
            name="foundry.build", phase="pregame",
            writes={"core.Transform", "core.MeshInstance", "core.Lens", "core.Canvas", "core.Light"},
            run=function(ctx)
                if ctx.tick ~= 0 then return end
                local crate = ctx:generated("crate")
                local sign = ctx:generated("sign")
                ctx:spawn({
                    ["core.Transform"]={position={-2.6,0,0}, rotation={0,math.sin(0.32),0,math.cos(0.32)}},
                    ["core.MeshInstance"]={mesh=crate.mesh, materials=crate.materials, tint={0.93,0.36,0.09}}
                }, "crate")
                ctx:spawn({
                    ["core.Transform"]={position={2.6,0,0}},
                    ["core.MeshInstance"]={mesh=sign.mesh, materials=sign.materials, tint={0.2,0.85,0.72}},
                    ["core.Canvas"]={layer=1}
                }, "sign")
                ctx:spawn{["core.Transform"]={position={0,0,10}}, ["core.Lens"]={orthographic=true,height=7}}
                ctx:spawn{["core.Transform"]={}, ["core.Light"]={kind="directional", intensity=1.4}}
            end
        }
    end
}
