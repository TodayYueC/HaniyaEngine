import type { StepContext } from "@haniya/engine";
import { kept } from "./state";

const en = {
  name: "English", subtitle: "The beacon is out. Somebody has to climb.", go: "Continue", fresh: "New journey", settings: "Settings", quit: "Quit", resume: "Go on", title: "To the title", back: "Back",
  language: "Language", music: "Music", effects: "Sounds", quality: "Picture", levels: ["Low", "Medium", "High", "Highest"], screen: "Full screen", speed: "Camera speed", on: "On", off: "Off",
  sure: "Begin anew? The old journey will be lost.", yes: "Begin anew", no: "Keep it",
  keys: "WASD  walk     Mouse  look     Left button  cut     Right button  heavy cut     Space  roll     Q  aim     R  flask     E  use     Esc  menu",
  places: { vale: "The Autumn Vale", barrow: "The Barrow of the Keepers", summit: "The Summit" },
  tasks: { bridge: "Find a way over the gorge: the winch on the hill to the west", stones: "Wake the two old stones", door: "The barrow in the north is open", through: "Go through the barrow", climb: "Climb to the beacon", light: "Light the beacon" },
  deeds: { rest: "Rest at the fire", wake: "Wake the stone", enter: "Go on", light: "Light the beacon", take: "Open the chest" },
  said: { "": "", hearth: "The fire burns. You wake here if you fall.", stone: "One stone is awake. The other one waits in the east or in the west.", door: "Both stones are awake. Far away, stone moves on stone.", bridge: "The bridge is down.", shut: "The bars fall shut.", open: "The way is free.", flask: "The flask is empty.", warden: "The Warden of Frost", spared: "Another flask, and what the keepers left." },
  fell: "You fell", vigor: "Vigour", might: "Might", leave: "Rise", level: "Level", cost: "embers", rest: "The fire warms you. Flasks are full again, and the frozen stand up once more.",
  end: "The beacon burns.", story: "Down in the vale they see it, and light their fires.", stats: (t: string, felled: number, falls: number) => `Time ${t}      Frozen freed ${felled}      Falls ${falls}`, thanks: "Thank you for playing     ·     Enter", warden: "Warden of Frost",
};
const zh: typeof en = {
  name: "中文", subtitle: "烽火熄灭了，总得有人上山。", go: "继续", fresh: "新的旅程", settings: "设置", quit: "退出", resume: "回到游戏", title: "回到标题", back: "返回",
  language: "语言", music: "音乐", effects: "音效", quality: "画质", levels: ["低", "中", "高", "最高"], screen: "全屏", speed: "镜头速度", on: "开", off: "关",
  sure: "重新开始？旧的旅程会消失。", yes: "重新开始", no: "保留",
  keys: "WASD  移动     鼠标  视角     左键  挥砍     右键  重击     空格  翻滚     Q  锁定     R  喝药     E  使用     Esc  菜单",
  places: { vale: "秋日山谷", barrow: "守火人古墓", summit: "雪峰" },
  tasks: { bridge: "想办法越过峡谷：西边山丘上有一台绞盘", stones: "唤醒两块立石", door: "北边的古墓开了", through: "穿过古墓", climb: "登上烽火台", light: "点燃烽火" },
  deeds: { rest: "在火边休息", wake: "唤醒立石", enter: "继续前行", light: "点燃烽火", take: "打开箱子" },
  said: { "": "", hearth: "火燃起来了。倒下后会在这里醒来。", stone: "一块立石醒了，另一块在山谷的另一侧。", door: "两块立石都醒了。远处传来石头移动的声音。", bridge: "吊桥放下来了。", shut: "铁栅落下了。", open: "路通了。", flask: "药瓶空了。", warden: "霜之守望者", spared: "又一只药瓶，还有守火人留下的余烬。" },
  fell: "你倒下了", vigor: "体魄", might: "力量", leave: "起身", level: "等级", cost: "余烬", rest: "火温暖着你。药瓶重新装满，被冰封的人也再次站了起来。",
  end: "烽火重新燃起。", story: "山谷里的人看见了，也点亮了各自的火。", stats: (t, felled, falls) => `用时 ${t}      解放冰封者 ${felled}      倒下 ${falls} 次`, thanks: "感谢游玩     ·     回车键", warden: "霜之守望者",
};
export const words = (ctx: StepContext): typeof en => ((kept.settings.language || ctx.input.language).startsWith("zh") ? zh : en);
