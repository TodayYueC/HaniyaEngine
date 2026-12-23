import type { StepContext } from "@haniya/engine";

const zh = {
  title: "海湾灯节", subtitle: "暴风雨吹散了七盏灯笼。驾船找回它们，点亮灯塔。", start: "按 Enter 或手柄 A 出发",
  find: "寻找漂在海上的灯笼", bring: "把灯笼送到灯塔码头，也可以继续收集", avoid: "小心礁石：碰撞会丢掉最后一盏", lost: "丢了一盏灯笼！它还漂在附近",
  finale: "灯塔亮了", result: "用时", best: "最快", again: "按 Enter 再来一次，或者继续在灯火中航行",
  paused: "暂停", resume: "继续", antialias: "抗锯齿", shadows: "阴影", scale: "渲染分辨率", keys: "按键", quit: "退出游戏",
  off: "关闭", low: "普通", high: "精细", back: "返回", press: "请按新的按键…", reset: "恢复默认按键",
  forward: "前进", reverse: "后退", left: "左转", right: "右转", boost: "加速", hint: "WASD 或左摇杆驾驶   空格加速   鼠标或右摇杆转动视角   Esc 菜单",
};
type Words = typeof zh;
const en: Words = {
  title: "Lantern Bay", subtitle: "The storm has scattered seven lanterns. Sail out, bring them home and light the tower.", start: "Press Enter or A to set sail",
  find: "Find the lanterns adrift in the bay", bring: "Bring them to the lighthouse pier, or collect more", avoid: "Mind the rocks: a crash costs the last lantern", lost: "A lantern came loose! It drifts nearby",
  finale: "The lighthouse is lit", result: "Time", best: "Best", again: "Press Enter to play again, or sail on among the lights",
  paused: "Paused", resume: "Resume", antialias: "Antialiasing", shadows: "Shadows", scale: "Render scale", keys: "Controls", quit: "Quit",
  off: "Off", low: "Normal", high: "Fine", back: "Back", press: "Press a key…", reset: "Restore default keys",
  forward: "Forward", reverse: "Reverse", left: "Turn left", right: "Turn right", boost: "Boost", hint: "WASD or left stick to sail   Space to boost   Mouse or right stick to look   Esc for the menu",
};
export const words = (ctx: StepContext): Words => (ctx.input.language.startsWith("zh") ? zh : en);
export const clock = (seconds: number) => `${Math.floor(seconds / 60)}:${(seconds % 60).toFixed(1).padStart(4, "0")}`;
