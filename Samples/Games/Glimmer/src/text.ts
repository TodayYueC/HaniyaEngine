import type { StepContext } from "@haniya/engine";
import { progress } from "./save";

const en = {
  name: "English",
  subtitle: "Carry the last spark back to the heart of the hill", go: "Continue", fresh: "New game", settings: "Settings", quit: "Quit", resume: "Go on", title: "To the title", back: "Back",
  language: "Language", music: "Music", effects: "Sounds", screen: "Full screen", on: "On", off: "Off",
  signs: ["", "Move with A D or the stick. Jump with Space, longer for higher.", "J throws a spark. It lights lanterns and burns what lives in the dark. You can also jump on the soft ones.", "A plate stays down as long as something heavy is on it."],
  places: ["Moss Hollow", "The Flooded Works", "The Heart of the Hill"], lanterns: "Light every lantern to open the gate", deep: "Something in here drinks the light", open: "The gate is open", sure: "Start over? The old journey is lost", yes: "Start over", no: "Keep it", hush: "The Hush drinks the light.  Light all three lanterns at once!", now: "It is stunned. Throw!",
  end: "The great lantern burns again.", stats: (t: string, c: number, all: number, d: number) => `Time ${t}     Crystals ${c} / ${all}     Falls ${d}`, thanks: "Thank you for playing", again: "Press Enter", keys: "A D  move      Space  jump      S + Space  drop down      J  throw      Esc  menu",
};
const zh: typeof en = {
  name: "中文",
  subtitle: "把最后一点火种，带回山丘的心脏", go: "继续", fresh: "新的旅程", settings: "设置", quit: "退出", resume: "回到游戏", title: "回到标题", back: "返回",
  language: "语言", music: "音乐", effects: "音效", screen: "全屏", on: "开", off: "关",
  signs: ["", "A D 或摇杆移动。空格跳跃，按得久跳得高。", "J 扔出火花：点亮灯笼，也能烧掉黑暗里的东西。软的家伙还可以踩。", "压板上一直有重物，它才会一直陷下去。"],
  places: ["苔藓谷", "淹没的工坊", "山丘之心"], lanterns: "点亮所有灯笼，打开大门", deep: "这里有什么东西在吞掉光", open: "大门打开了", sure: "重新开始？旧的旅程会消失", yes: "重新开始", no: "保留", hush: "“寂”在吞掉光。同时点亮三盏灯笼！", now: "它被照晕了，快扔火花！",
  end: "大灯笼重新亮了起来。", stats: (t, c, all, d) => `用时 ${t}     水晶 ${c} / ${all}     倒下 ${d} 次`, thanks: "感谢游玩", again: "按回车键", keys: "A D  移动      空格  跳跃      S + 空格  跳下木板      J  扔火花      Esc  菜单",
};
export const words = (ctx: StepContext): typeof en => ((progress.settings.language || ctx.input.language).startsWith("zh") ? zh : en);
