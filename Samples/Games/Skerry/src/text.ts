import type { StepContext } from "@haniya/engine";
import { kept } from "./kept";

const en = {
  name: "English", subtitle: "Two keepers, three nights, and ships that count on the light.", alone: "Play alone", host: "Host a game for two", join: "Join a game", settings: "Settings", quit: "Quit", go: (n: number) => `Go on from night ${n}`, fresh: "From the first night",
  back: "Back", resume: "Go on", leave: "Leave the island", language: "Language", music: "Music", effects: "Sounds", quality: "Picture", levels: ["Low", "Medium", "High"], screen: "Full screen", on: "On", off: "Off",
  address: "Address of the host", connect: "Join", type: "Type the address that the host sees, such as 192.168.1.5",
  keys: "WASD  walk      E  take, put down, use      Space  strike      Esc  menu",
  night: (n: number) => ["The first night", "The second night", "The third night"][n]!, dawn: "Morning", dark: "The light was out too long", darkMore: "Two of three ships must come home. The night begins again.",
  won: "All three nights", wonMore: (home: number) => `${home} of 9 ships came home.`, stats: (fed: number, felled: number) => `Oil and wood ${fed}      Sent back to sea ${felled}`, again: "Ring the bell for another three nights",
  tasks: { shore: "Ring the bell when you are ready", feed: "Bring driftwood to the tower", barrel: "A barrel: two can carry it much faster", wave: "A wave! Get away from the striped rock", dawn: "Take one gift", dawnWait: "Waiting for the other keeper", low: "The light is too weak for the next ship", old: "The old crab: strike it from behind" },
  gifts: ["Boots: faster", "Hook: longer reach", "Wick: burns slower"], use: { ring: "Ring the bell", take: "Take it", lift: "Lift the barrel", help: "Help to carry", drop: "Put it down", gift: "Take the gift" },
  mate: "Keeper (computer)", you: "You", other: "Your partner", hostAt: (a: string) => `Others join at ${a}`, opening: "Opening the harbour...", looking: "Looking for the host...", lost: "The connection is lost. Trying again...", came: "Your partner is here", left: "Your partner is away. The computer helps.", ping: (ms: number) => `${ms} ms`,
  problems: { "": "", closed: "The host has left the island.", nobody: "Nobody hosts a game at this address.", full: "There are two keepers already.", version: "The host has another version of the game.", port: "The game could not be opened for others: the port is in use." },
};
const zh: typeof en = {
  name: "中文", subtitle: "两位守灯人，三个夜晚，和仰赖这盏灯的船。", alone: "单人游戏", host: "创建双人游戏", join: "加入游戏", settings: "设置", quit: "退出", go: (n) => `从第 ${n} 夜继续`, fresh: "从第一夜开始",
  back: "返回", resume: "回到游戏", leave: "离开小岛", language: "语言", music: "音乐", effects: "音效", quality: "画质", levels: ["低", "中", "高"], screen: "全屏", on: "开", off: "关",
  address: "主机地址", connect: "加入", type: "输入主机屏幕上显示的地址，例如 192.168.1.5",
  keys: "WASD  移动      E  拾取、放下、使用      空格  挥杖      Esc  菜单",
  night: (n) => ["第一夜", "第二夜", "第三夜"][n]!, dawn: "清晨", dark: "灯灭得太久了", darkMore: "三艘船中至少要有两艘平安归航。这一夜重新开始。",
  won: "三个夜晚都过去了", wonMore: (home) => `9 艘船中有 ${home} 艘平安归航。`, stats: (fed, felled) => `添柴加油 ${fed}      赶回海里 ${felled}`, again: "敲响钟，再守三夜",
  tasks: { shore: "准备好了就去敲钟", feed: "把浮木送到灯塔", barrel: "油桶两个人抬会快得多", wave: "大浪要来了！离开有条纹的岩石", dawn: "选一件礼物", dawnWait: "等待另一位守灯人", low: "灯光太弱，下一艘船看不见", old: "老蟹：从背后攻击它" },
  gifts: ["靴子：走得更快", "钩杖：打得更远", "灯芯：烧得更慢"], use: { ring: "敲钟", take: "拿起", lift: "抬起油桶", help: "一起抬", drop: "放下", gift: "拿走礼物" },
  mate: "守灯人（电脑）", you: "你", other: "同伴", hostAt: (a) => `同伴可以加入：${a}`, opening: "正在开放港口……", looking: "正在寻找主机……", lost: "连接中断，正在重连……", came: "同伴到了", left: "同伴暂时离开，由电脑帮忙。", ping: (ms) => `${ms} 毫秒`,
  problems: { "": "", closed: "主机已经离开小岛。", nobody: "这个地址没有人在主持游戏。", full: "已经有两位守灯人了。", version: "主机的游戏版本不同。", port: "无法让别人加入：端口已被占用。" },
};
export const words = (ctx: StepContext): typeof en => ((kept.settings.language || ctx.input.language).startsWith("zh") ? zh : en);
