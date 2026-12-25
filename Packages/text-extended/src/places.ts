// Where things are in what ctx.layoutText returns: for text fields, selections and links.
import type { TextLayout } from "@haniya/engine";

export interface Box { left: number; right: number; bottom: number; top: number }
export interface Caret { x: number; bottom: number; top: number; line: number }
export type Move = "left" | "right" | "up" | "down" | "home" | "end";

type Letter = TextLayout["letters"][number];
const lettersOf = (layout: TextLayout, line: number): Letter[] => layout.letters.filter((l) => l.line === line);

// Where a letter begins or ends. At the ends of a line a letter of the other direction leaves that to the line.
function edgeOf(line: TextLayout["lines"][number], letters: Letter[], i: number, end: boolean): number {
  const letter = letters[i];
  if (!letter || (letter.rtl !== line.rtl && (end ? i === letters.length - 1 : i === 0))) return end === line.rtl ? line.left : line.right;
  return end === letter.rtl ? letter.left : letter.right;
}

/** Where text goes in when it is put before character `at`; behind the last one at the end. */
export function caretAt(layout: TextLayout, at: number): Caret {
  let number = layout.lines.findIndex((l, i) => at < l.to || i === layout.lines.length - 1 || (at === l.to && layout.lines[i + 1]!.from > at));
  if (number < 0) number = layout.lines.length - 1;
  const line = layout.lines[number]!, letters = lettersOf(layout, number);
  return { x: edgeOf(line, letters, letters.findLastIndex((l) => l.at <= at), at >= line.to), bottom: line.bottom, top: line.top, line: number };
}

/** The character before which a click at x, y puts the caret. */
export function indexAt(layout: TextLayout, x: number, y: number): number {
  let number = layout.lines.findIndex((l) => y >= l.bottom);
  if (number < 0) number = layout.lines.length - 1;
  const line = layout.lines[number]!, letters = lettersOf(layout, number);
  let best = line.from, distance = Infinity;
  for (const [i, l] of letters.entries()) {
    const after = letters[i + 1]?.at ?? line.to;
    // The end of a line that goes on in the next one belongs to that one.
    const edges: [number, number][] = [[edgeOf(line, letters, i, false), l.at]];
    if (i + 1 < letters.length || layout.lines[number + 1]?.from !== line.to) edges.push([edgeOf(line, letters, i, true), after]);
    for (const [edge, at] of edges) if (Math.abs(edge - x) < distance) distance = Math.abs(edge - x), best = at;
  }
  return best;
}

/** What the characters from `from` to `to` cover: one box for each line, more where the direction changes. */
export function boxesOf(layout: TextLayout, from: number, to: number): Box[] {
  const out: (Box & { line: number })[] = [];
  const parts = layout.letters.filter((l) => l.at >= from && l.at < to && l.right > l.left).sort((a, b) => a.line - b.line || a.left - b.left);
  for (const l of parts) {
    const last = out.at(-1), { bottom, top } = layout.lines[l.line]!;
    if (last && last.line === l.line && l.left - last.right < (top - bottom) * 0.02) last.right = Math.max(last.right, l.right);
    else out.push({ left: l.left, right: l.right, bottom, top, line: l.line });
  }
  return out.map(({ left, right, bottom, top }) => ({ left, right, bottom, top }));
}

/** Where a key moves the caret. `x` is where it wants to be when lines are shorter: keep the caret's x of the first up or down. */
export function moved(layout: TextLayout, at: number, move: Move, x?: number): number {
  const { line } = caretAt(layout, at), { from, to, rtl } = layout.lines[line]!;
  const stops = [...layout.letters.map((l) => l.at), ...layout.lines.map((l) => l.to)].sort((a, b) => a - b);
  switch (move) {
    case "home": return from;
    case "end": return layout.lines[line + 1]?.from === to ? (layout.letters.findLast((l) => l.at < to)?.at ?? from) : to;
    case "up": case "down": {
      const other = layout.lines[line + (move === "up" ? -1 : 1)];
      if (!other) return move === "up" ? layout.lines[0]!.from : layout.lines.at(-1)!.to;
      return indexAt(layout, x ?? caretAt(layout, at).x, (other.top + other.bottom) / 2);
    }
    default: return (move === "left") === rtl ? (stops.find((s) => s > at) ?? at) : (stops.findLast((s) => s < at) ?? at);
  }
}
