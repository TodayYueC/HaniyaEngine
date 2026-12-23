import { CanvasTexture } from "@haniya/engine";

const wood = (c: CanvasTexture, base: string, grain: string) => {
  c.fillStyle = base;
  c.fillRect(0, 0, c.width, c.height);
  c.strokeStyle = grain;
  c.lineWidth = 2;
  for (let i = 0; i < 14; i++) {
    const y = (i + 0.5) * (c.height / 14);
    c.beginPath();
    c.moveTo(0, y);
    c.bezierCurveTo(c.width * 0.3, y + Math.sin(i * 2.1) * 9, c.width * 0.6, y - Math.cos(i * 1.7) * 9, c.width, y + Math.sin(i) * 5);
    c.stroke();
  }
};
const border = (c: CanvasTexture, color: string) => {
  c.strokeStyle = color;
  c.lineWidth = 12;
  c.beginPath();
  c.roundRect(14, 14, c.width - 28, c.height - 28, 22);
  c.stroke();
};
const words = (c: CanvasTexture, text: string, size: number, x: number, y: number, color: string) => {
  c.font = "";
  c.fontSize = size;
  c.textAlign = "center";
  c.textBaseline = "middle";
  c.fillStyle = color;
  c.fillText(text, x, y);
};

function fish(c: CanvasTexture, x: number, y: number, s: number, color: string): void {
  c.save();
  c.translate(x, y);
  c.scale(s);
  c.fillStyle = color;
  c.beginPath();
  c.moveTo(-60, 0);
  c.bezierCurveTo(-30, -42, 30, -42, 58, 0);
  c.lineTo(92, -30);
  c.quadraticCurveTo(80, 0, 92, 30);
  c.lineTo(58, 0);
  c.bezierCurveTo(30, 42, -30, 42, -60, 0);
  c.closePath();
  c.fill();
  c.fillStyle = "#2b3a4a";
  c.beginPath();
  c.arc(-34, -8, 6, 0, Math.PI * 2);
  c.fill();
  c.strokeStyle = "#ffffff";
  c.lineWidth = 5;
  for (const at of [0, 22]) { c.beginPath(); c.arc(at - 26, 0, 24, -0.8, 0.8); c.stroke(); }
  c.restore();
}

function cup(c: CanvasTexture, x: number, y: number, s: number, color: string): void {
  c.save();
  c.translate(x, y);
  c.scale(s);
  c.strokeStyle = c.fillStyle = color;
  c.beginPath();
  c.moveTo(-44, -14);
  c.lineTo(44, -14);
  c.quadraticCurveTo(42, 44, 0, 46);
  c.quadraticCurveTo(-42, 44, -44, -14);
  c.fill();
  c.lineWidth = 9;
  c.lineCap = "round";
  c.beginPath();
  c.arc(48, 8, 17, -1.4, 1.5);
  c.stroke();
  c.lineWidth = 7;
  for (const at of [-20, 2, 24]) { c.beginPath(); c.moveTo(at, -26); c.bezierCurveTo(at - 14, -40, at + 14, -50, at, -66); c.stroke(); }
  c.restore();
}

function lantern(c: CanvasTexture, x: number, y: number, s: number): void {
  c.save();
  c.translate(x, y);
  c.scale(s);
  const glow = c.createRadialGradient(0, 4, 4, 0, 4, 62).addColorStop(0, "rgba(255,226,150,0.95)").addColorStop(1, "rgba(255,180,80,0)");
  c.fillStyle = glow;
  c.fillRect(-64, -60, 128, 128);
  c.fillStyle = "#7a3a2a";
  c.beginPath(); c.moveTo(-26, -24); c.lineTo(26, -24); c.lineTo(8, -44); c.lineTo(-8, -44); c.closePath(); c.fill();
  c.fillRect(-24, 32, 48, 8);
  c.fillStyle = "#ffc65c";
  c.beginPath(); c.roundRect(-20, -22, 40, 52, 10); c.fill();
  c.strokeStyle = "#7a3a2a";
  c.lineWidth = 4;
  c.beginPath(); c.moveTo(0, -22); c.lineTo(0, 30); c.stroke();
  c.restore();
}

export function fishSign(): CanvasTexture {
  const c = new CanvasTexture(512, 256);
  wood(c, "#2f7f86", "#2a727a");
  border(c, "#f4e6c8");
  fish(c, 150, 128, 1.05, "#f4e6c8");
  words(c, "鲜鱼", 84, 356, 104, "#f4e6c8");
  words(c, "FRESH FISH", 34, 356, 184, "#ffd58a");
  return c;
}
export function teaSign(): CanvasTexture {
  const c = new CanvasTexture(512, 256);
  wood(c, "#b8492f", "#a83f28");
  border(c, "#ffd58a");
  cup(c, 134, 142, 1.25, "#fff3dc");
  words(c, "海风茶屋", 66, 340, 104, "#fff3dc");
  words(c, "SEA BREEZE TEA", 29, 340, 180, "#ffd58a");
  return c;
}
export function towerSign(): CanvasTexture {
  const c = new CanvasTexture(512, 320);
  wood(c, "#4a3226", "#5a3e2f");
  border(c, "#d9a441");
  lantern(c, 256, 92, 1.1);
  words(c, "灯塔码头", 72, 256, 196, "#ffe2a8");
  words(c, "LIGHTHOUSE PIER", 34, 256, 262, "#f4e6c8");
  return c;
}
export function banner(): CanvasTexture {
  const c = new CanvasTexture(1024, 224);
  c.fillStyle = c.createLinearGradient(0, 0, 1024, 0).addColorStop(0, "#a93a26").addColorStop(0.5, "#c9502f").addColorStop(1, "#a93a26");
  c.fillRect(0, 0, 1024, 224);
  c.fillStyle = "#ffe2a8";
  for (let i = 0; i < 32; i++) { c.beginPath(); c.moveTo(i * 32, 224); c.lineTo(i * 32 + 16, 204); c.lineTo(i * 32 + 32, 224); c.fill(); }
  c.fillRect(0, 10, 1024, 6);
  for (const x of [96, 928]) lantern(c, x, 106, 1.15);
  words(c, "海 湾 灯 节", 92, 512, 84, "#fff6e0");
  words(c, "LANTERN FESTIVAL", 40, 512, 162, "#ffd58a");
  return c;
}
export { lantern as drawLantern };
