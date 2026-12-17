import {
  defineAsset, defineComponent, defineSystem, ext, gen,
  f32, i32, vec2,
  Transform, MeshInstance, Canvas, Light, Lens,
  type EntityId, type StepContext,
} from "@haniya/engine";
import {
  ARENA_HALF_H, ARENA_HALF_W, DASH_SPEED, FIRST_SHARD_POS, HAZARD_COUNT,
  HIT_RADIUS, INVULN_TICKS, KEY_A, KEY_D, KEY_DOWN, KEY_ENTER, KEY_LEFT,
  KEY_LSHIFT, KEY_R, KEY_RIGHT, KEY_S, KEY_SPACE, KEY_UP, KEY_W,
  MAX_HP, MODE_LOST, MODE_PLAYING, MODE_TITLE, MODE_WON,
  PICKUP_RADIUS, PLAYER_SPEED, WIN_SCORE,
} from "./rules.js";

defineAsset("arena_floor",
  gen.paint(gen.box({ width: 480, height: 260, depth: 8 }), gen.checker({ width: 64, height: 64, tile: 8 })),
  { lifetime: "static", seed: 101n });
defineAsset("player_body", gen.box({ width: 22, height: 22, depth: 22 }), { lifetime: "static", seed: 102n });
defineAsset("shard_prism", gen.starter_prism({ radius: 16, height: 28 }), { lifetime: "static", seed: 103n });
defineAsset("hazard_cube", gen.box({ width: 20, height: 20, depth: 20 }), { lifetime: "static", seed: 104n });

const GameState = defineComponent("starter.GameState", {
  mode: i32(MODE_TITLE),
  score: i32(0),
  hp: i32(MAX_HP),
  invuln: i32(0),
  hudRev: i32(-1),
});
const Player = defineComponent("starter.Player", { x: f32(0), y: f32(0) });
const Shard = defineComponent("starter.Shard", { x: f32(FIRST_SHARD_POS[0]), y: f32(FIRST_SHARD_POS[1]), spin: f32(0) });
const Hazard = defineComponent("starter.Hazard", { pos: vec2([0, 0]), vel: vec2([0, 0]) });
const HudTag = defineComponent("starter.HudTag", { role: i32(0) }); // 1=title, 2=status, 3=hpBar, 4=goalBar, 5=sun

const HAZARD_SPAWNS: readonly [number, number, number, number][] = [
  [-150, 85, 85, -62],
  [150, 85, -78, -70],
  [-150, -85, 72, 68],
  [150, -85, -88, 60],
];

const hazPosBuf = new Float32Array(HAZARD_COUNT * 2);
const hazVelBuf = new Float32Array(HAZARD_COUNT * 2);

function makeHudQuad(ctx: StepContext, name: string, w: number, h: number) {
  const hw = w * 0.5;
  const hh = h * 0.5;
  return ctx.createMesh({
    name,
    positions: new Float32Array([-hw, -hh, 0, hw, -hh, 0, hw, hh, 0, -hw, hh, 0]),
    normals: new Float32Array([0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1]),
    indices: new Uint32Array([0, 1, 2, 0, 2, 3]),
  });
}

defineSystem({
  name: "starter.bootstrap",
  phase: "Begin",
  reads: [GameState],
  writes: [Transform, MeshInstance, Canvas, Light, Lens, GameState, Player, Shard, Hazard, HudTag],
  run(ctx: StepContext) {
    let exists = false;
    ctx.query([GameState], (q) => { exists = q.count > 0; });
    if (exists) return;

    const cam = ctx.spawn({ member: ["camera"] });
    ctx.setTransform(cam, { position: [0, 0, 260] });
    ctx.add(cam, Lens, { orthographic: true, height: 360, near: 1, far: 600 });

    const sun = ctx.spawn({ member: ["sun"] });
    ctx.setTransform(sun, { position: [80, 120, 220], rotation: [-0.25, 0.2, 0, Math.sqrt(1 - 0.0625 - 0.04)] });
    ctx.add(sun, Light, { kind: "directional", color: [1.0, 0.96, 0.92], intensity: 2.2, castShadows: false });
    ctx.add(sun, HudTag, { role: 5 });

    const state = ctx.spawn({ member: ["state"] });
    ctx.add(state, GameState, { mode: MODE_TITLE, score: 0, hp: MAX_HP, invuln: 0, hudRev: -1 });

    const floorMat = ctx.createMaterial({ name: "floor_mat", baseColor: [0.16, 0.2, 0.27, 1], roughness: 0.85 });
    const playerMat = ctx.createMaterial({ name: "player_mat", baseColor: [0.2, 0.88, 0.82, 1], roughness: 0.35 });
    const shardMat = ctx.createMaterial({ name: "shard_mat", baseColor: [1.0, 0.82, 0.2, 1], roughness: 0.25, unlit: true });
    const hazardMat = ctx.createMaterial({ name: "hazard_mat", baseColor: [0.95, 0.28, 0.32, 1], roughness: 0.4 });
    const hpMat = ctx.createMaterial({ name: "hp_mat", baseColor: [0.22, 0.86, 0.48, 1], unlit: true });
    const goalMat = ctx.createMaterial({ name: "goal_mat", baseColor: [0.98, 0.78, 0.18, 1], unlit: true });
    const bgBarMat = ctx.createMaterial({ name: "bar_bg_mat", baseColor: [0.1, 0.12, 0.16, 1], unlit: true });

    const floor = ctx.spawn({ member: ["arena", "floor"] });
    ctx.setTransform(floor, { position: [0, 0, -18] });
    ctx.add(floor, MeshInstance, { mesh: ctx.mesh("arena_floor"), material: floorMat, castShadows: false, pickable: false });

    const player = ctx.spawn({ member: ["player"] });
    ctx.setTransform(player, { position: [0, 0, 0] });
    ctx.add(player, Player, { x: 0, y: 0 });
    ctx.add(player, MeshInstance, { mesh: ctx.mesh("player_body"), material: playerMat, castShadows: false, pickable: true });

    const shard = ctx.spawn({ member: ["shard"] });
    ctx.setTransform(shard, { position: [FIRST_SHARD_POS[0], FIRST_SHARD_POS[1], 4] });
    ctx.add(shard, Shard, { x: FIRST_SHARD_POS[0], y: FIRST_SHARD_POS[1], spin: 0 });
    ctx.add(shard, MeshInstance, { mesh: ctx.mesh("shard_prism"), material: shardMat, castShadows: false, pickable: true });

    const hazardMesh = ctx.mesh("hazard_cube");
    for (let i = 0; i < HAZARD_COUNT; i++) {
      const [hx, hy, vx, vy] = HAZARD_SPAWNS[i];
      const hz = ctx.spawn({ member: ["hazard", String(i)] });
      ctx.setTransform(hz, { position: [hx, hy, 0] });
      ctx.add(hz, Hazard, { pos: [hx, hy], vel: [vx, vy] });
      ctx.add(hz, MeshInstance, { mesh: hazardMesh, material: hazardMat, castShadows: false, pickable: true });
    }

    const barQuad = makeHudQuad(ctx, "hud_bar_quad", 150, 14);
    const hpBg = ctx.spawn({ member: ["hud", "hp_bg"] });
    ctx.setTransform(hpBg, { position: [-215, 152, 0] });
    ctx.add(hpBg, Canvas, { layer: 1, order: 1 });
    ctx.add(hpBg, MeshInstance, { mesh: barQuad, material: bgBarMat, castShadows: false, pickable: false });

    const hpBar = ctx.spawn({ member: ["hud", "hp_bar"] });
    ctx.setTransform(hpBar, { position: [-215, 152, 0] });
    ctx.add(hpBar, Canvas, { layer: 1, order: 2, scissor: [0.0, 0.0, 0.3, 1.0] });
    ctx.add(hpBar, MeshInstance, { mesh: barQuad, material: hpMat, castShadows: false, pickable: false });
    ctx.add(hpBar, HudTag, { role: 3 });

    const goalBg = ctx.spawn({ member: ["hud", "goal_bg"] });
    ctx.setTransform(goalBg, { position: [215, 152, 0] });
    ctx.add(goalBg, Canvas, { layer: 1, order: 1 });
    ctx.add(goalBg, MeshInstance, { mesh: barQuad, material: bgBarMat, castShadows: false, pickable: false });

    const goalBar = ctx.spawn({ member: ["hud", "goal_bar"] });
    ctx.setTransform(goalBar, { position: [215, 152, 0] });
    ctx.add(goalBar, Canvas, { layer: 1, order: 2, scissor: [0.7, 0.0, 0.01, 1.0] });
    ctx.add(goalBar, MeshInstance, { mesh: barQuad, material: goalMat, castShadows: false, pickable: false });
    ctx.add(goalBar, HudTag, { role: 4 });

    const titleText = "PRISM DRIFT";
    const tm = ctx.measureText(titleText, { size: 22 });
    const title = ctx.spawn({ member: ["hud", "title"] });
    ctx.setTransform(title, { position: [-tm.width * 0.5, 142, 0] });
    ctx.add(title, Canvas, { layer: 1, order: 3 });
    ctx.add(title, HudTag, { role: 1 });
    ctx.setLabel(title, { text: titleText, size: 22, color: [0.95, 0.98, 1.0, 1], pickable: false });

    const status = ctx.spawn({ member: ["hud", "status"] });
    ctx.setTransform(status, { position: [-160, -158, 0] });
    ctx.add(status, Canvas, { layer: 1, order: 3 });
    ctx.add(status, HudTag, { role: 2 });
    ctx.setLabel(status, { text: "SPACE / CLICK TO START", size: 15, color: [0.85, 0.92, 1.0, 1], pickable: false });
    ctx.metric("titleW", tm.width);
  },
});

defineSystem({
  name: "starter.tick",
  phase: "PreGame",
  reads: [GameState, Player, Shard, Hazard, HudTag, Transform],
  writes: [GameState, Player, Shard, Hazard, Transform, MeshInstance, Canvas, Light],
  run(ctx: StepContext) {
    let mode = MODE_TITLE, score = 0, hp = MAX_HP, invuln = 0, hudRev = -1;
    let playerEnt: EntityId | null = null;
    let px = 0, py = 0, sx = FIRST_SHARD_POS[0], sy = FIRST_SHARD_POS[1], spin = 0;

    ctx.query([GameState], (q) => {
      if (q.count === 0) return;
      mode = q.GameState.mode[0];
      score = q.GameState.score[0];
      hp = q.GameState.hp[0];
      invuln = q.GameState.invuln[0];
      hudRev = q.GameState.hudRev[0];
    });
    ctx.query([Player, Transform], (q) => {
      if (q.count === 0) return;
      playerEnt = q.entities[0] as EntityId;
      px = q.Player.x[0];
      py = q.Player.y[0];
    });
    ctx.query([Shard, Transform], (q) => {
      if (q.count === 0) return;
      sx = q.Shard.x[0];
      sy = q.Shard.y[0];
      spin = q.Shard.spin[0];
    });

    const inp = ctx.input;
    const startPressed = inp.keyPressed(KEY_SPACE) || inp.keyPressed(KEY_ENTER) ||
      inp.mousePressed(1) || ctx.actionPressed("start");
    const restartPressed = inp.keyPressed(KEY_R) || ctx.actionPressed("restart");
    let resetWorld = false;

    if ((mode !== MODE_PLAYING && startPressed) || restartPressed) {
      mode = MODE_PLAYING;
      score = 0;
      hp = MAX_HP;
      invuln = 0;
      px = 0;
      py = 0;
      sx = FIRST_SHARD_POS[0];
      sy = FIRST_SHARD_POS[1];
      resetWorld = true;
      ctx.playSound("start", { gain: 0.65 });
    }

    if (mode === MODE_PLAYING) {
      if (invuln > 0) invuln--;
      let ix = (inp.keyDown(KEY_D) || inp.keyDown(KEY_RIGHT) ? 1 : 0) -
        (inp.keyDown(KEY_A) || inp.keyDown(KEY_LEFT) ? 1 : 0);
      let iy = (inp.keyDown(KEY_W) || inp.keyDown(KEY_UP) ? 1 : 0) -
        (inp.keyDown(KEY_S) || inp.keyDown(KEY_DOWN) ? 1 : 0);

      if (ix === 0 && iy === 0 && inp.mouseDown(1) && inp.logicalWidth > 0 && inp.logicalHeight > 0) {
        const aspect = inp.logicalWidth / inp.logicalHeight;
        const wx = ((inp.mouseX / inp.logicalWidth) - 0.5) * 360 * aspect;
        const wy = (0.5 - (inp.mouseY / inp.logicalHeight)) * 360;
        const dx = wx - px;
        const dy = wy - py;
        const dist = Math.hypot(dx, dy);
        if (dist > 4) { ix = dx / dist; iy = dy / dist; }
      }

      const mag = Math.hypot(ix, iy);
      if (mag > 0) {
        const spd = (inp.keyDown(KEY_LSHIFT) || inp.mouseDown(3)) ? DASH_SPEED : PLAYER_SPEED;
        px = Math.max(-ARENA_HALF_W, Math.min(ARENA_HALF_W, px + (ix / mag) * spd * ctx.dt));
        py = Math.max(-ARENA_HALF_H, Math.min(ARENA_HALF_H, py + (iy / mag) * spd * ctx.dt));
      }

      if (Math.hypot(px - sx, py - sy) <= PICKUP_RADIUS) {
        score += 1;
        ctx.playSound("pickup", { gain: 0.75 });
        sx = (ctx.random("shard") * 2 - 1) * (ARENA_HALF_W - 40);
        sy = (ctx.random("shard") * 2 - 1) * (ARENA_HALF_H - 30);
      }

      let hits = 0;
      ctx.query([Hazard, Transform], (q) => {
        const n = Math.min(q.count, HAZARD_COUNT);
        for (let i = 0; i < n; i++) {
          if (resetWorld) {
            const [hx, hy, vx, vy] = HAZARD_SPAWNS[i];
            hazPosBuf[i * 2] = hx; hazPosBuf[i * 2 + 1] = hy;
            hazVelBuf[i * 2] = vx; hazVelBuf[i * 2 + 1] = vy;
          } else {
            hazPosBuf[i * 2] = q.Hazard.pos[i * 2]; hazPosBuf[i * 2 + 1] = q.Hazard.pos[i * 2 + 1];
            hazVelBuf[i * 2] = q.Hazard.vel[i * 2]; hazVelBuf[i * 2 + 1] = q.Hazard.vel[i * 2 + 1];
          }
        }
        hits = ext.starter_step_hazards(hazPosBuf, hazVelBuf, n, ctx.dt, ARENA_HALF_W, ARENA_HALF_H, px, py, HIT_RADIUS * HIT_RADIUS);
        for (let i = 0; i < n; i++) {
          q.Hazard.pos[i * 2] = hazPosBuf[i * 2]; q.Hazard.pos[i * 2 + 1] = hazPosBuf[i * 2 + 1];
          q.Hazard.vel[i * 2] = hazVelBuf[i * 2]; q.Hazard.vel[i * 2 + 1] = hazVelBuf[i * 2 + 1];
          q.Transform.position[i * 3] = hazPosBuf[i * 2];
          q.Transform.position[i * 3 + 1] = hazPosBuf[i * 2 + 1];
        }
      });

      if (hits > 0 && invuln === 0) {
        hp = Math.max(0, hp - 1);
        invuln = INVULN_TICKS;
        ctx.playSound("hit", { gain: 0.85 });
      }
      if (score >= WIN_SCORE) mode = MODE_WON;
      else if (hp <= 0) mode = MODE_LOST;
    }

    spin += ctx.dt * 2.4;
    const halfSpin = spin * 0.5;
    ctx.query([Player, Transform], (q) => {
      if (q.count === 0) return;
      q.Player.x[0] = px; q.Player.y[0] = py;
      q.Transform.position[0] = px; q.Transform.position[1] = py;
    });
    ctx.query([Shard, Transform], (q) => {
      if (q.count === 0) return;
      q.Shard.x[0] = sx; q.Shard.y[0] = sy; q.Shard.spin[0] = spin;
      q.Transform.position[0] = sx; q.Transform.position[1] = sy;
      q.Transform.rotation[2] = Math.sin(halfSpin);
      q.Transform.rotation[3] = Math.cos(halfSpin);
    });
    if (playerEnt !== null) {
      const tint: [number, number, number, number] =
        invuln > 0 ? [1.0, 0.35, 0.35, 1] : (mode === MODE_WON ? [1.0, 0.92, 0.35, 1] : [1, 1, 1, 1]);
      ctx.set(playerEnt, MeshInstance, { tint });
    }

    const rev = mode * 1000 + score * 32 + hp * 4 + (WIN_SCORE & 3);
    if (rev !== hudRev) {
      hudRev = rev;
      const hpFrac = Math.max(0.01, hp / MAX_HP);
      const goalFrac = Math.max(0.01, Math.min(1, score / Math.max(1, WIN_SCORE)));
      ctx.query([HudTag], (q) => {
        for (let i = 0; i < q.count; i++) {
          const ent = q.entities[i] as EntityId;
          const role = q.HudTag.role[i];
          if (role === 2) {
            const msg = mode === MODE_TITLE ? "SPACE / CLICK TO START"
              : mode === MODE_PLAYING ? `SHARDS ${score}/${WIN_SCORE}   HP ${hp}/${MAX_HP}   WASD/MOUSE`
              : mode === MODE_WON ? `VICTORY! ${score}/${WIN_SCORE}  SPACE / R TO REPLAY`
              : `DEFEAT! SHARDS ${score}/${WIN_SCORE}  SPACE / R TO RETRY`;
            ctx.setLabel(ent, { text: msg, size: 15, color: [0.92, 0.96, 1.0, 1], pickable: false });
          } else if (role === 3) {
            ctx.set(ent, Canvas, { layer: 1, order: 2, scissor: [0.04, 0.0, 0.25 * hpFrac, 1.0] });
          } else if (role === 4) {
            ctx.set(ent, Canvas, { layer: 1, order: 2, scissor: [0.71, 0.0, 0.25 * goalFrac, 1.0] });
          } else if (role === 5) {
            ctx.set(ent, Light, { intensity: mode === MODE_WON ? 2.8 : mode === MODE_LOST ? 1.4 : 2.2 });
          }
        }
      });
    }

    ctx.query([GameState], (q) => {
      if (q.count === 0) return;
      q.GameState.mode[0] = mode; q.GameState.score[0] = score;
      q.GameState.hp[0] = hp; q.GameState.invuln[0] = invuln; q.GameState.hudRev[0] = hudRev;
    });
    ctx.metric("mode", mode);
    ctx.metric("score", score);
    ctx.metric("hp", hp);
    ctx.metric("px", px);
    ctx.metric("py", py);
    ctx.metric("winScore", WIN_SCORE);
  },
});
