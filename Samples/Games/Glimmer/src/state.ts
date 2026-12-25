// Where the game is, for everybody to see.
export type Stage = "title" | "playing" | "lost" | "through" | "won" | "end";
export type Said = "" | "lanterns" | "deep" | "open" | "hush" | "now";
export const game = {
  stage: "title" as Stage, since: 0, paused: false,
  /** Words over the picture, and for how long still. */
  said: "" as Said, saying: 0,
  /** 0 is seen, 1 is dark. */
  dark: 1,
  get running(): boolean { return !this.paused && (this.stage === "playing" || this.stage === "won"); },
  go(stage: Stage): void { this.stage = stage; this.since = 0; },
  say(what: Said): void { this.said = what; this.saying = 4; },
};
