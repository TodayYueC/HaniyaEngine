const game = {
  stage: "title",
  since: 0,
  paused: false,
  /** Words over the picture, and for how long still. */
  said: "",
  saying: 0,
  /** 0 is seen, 1 is dark. */
  dark: 1,
  get running() {
    return !this.paused && (this.stage === "playing" || this.stage === "won");
  },
  go(stage) {
    this.stage = stage;
    this.since = 0;
  },
  say(what) {
    this.said = what;
    this.saying = 4;
  }
};
export {
  game
};
