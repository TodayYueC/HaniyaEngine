# @haniya/text-extended

Text with colours, icons and links in it, letters that appear one by one, emoji, and what a text field needs.

```ts
import { asset, defineScene, defineSystem, Transform } from "@haniya/engine";
import { RichText, text } from "@haniya/text-extended";

text.emoji();                                                    // At the top level of a file, like the next three.
text.icon("coin", asset.texture("Icons/coin.png"));
text.look("gold", { color: "#ffc833", outline: { width: 0.06 } });
text.look("link", { color: "#66ccff" });

defineScene("main", (s) => {
  s.add("eye", { lens: { orthographic: true, height: 720 }, position: [0, 0, 10] });
  s.add("offer", { position: [-300, 100, 0] }).with(RichText, {
    text: "Only [icon=coin] [gold]120[/] today 🎉\nGo to the [link=shop]shop[/]!", size: 32, maxWidth: 600, shown: 0, speed: 40,
  });
});

defineSystem({ name: "clicks", reads: [Transform], writes: [], run(ctx) {
  if (!ctx.input.mousePressed("left")) return;
  const x = ctx.input.mouseX - ctx.input.width / 2, y = ctx.input.height / 2 - ctx.input.mouseY;  // Where that is for this camera.
  if (text.linkAt(ctx, x, y)?.name === "shop") console.log("to the shop");
} });
```

`ctx.setLabel` alone knows parts with their own colour, size, font, outline and shadow, Arabic, Chinese and emoji. This package adds markup and what is made from it.

## Markup

`[name]` or `[name=value]` begins something, `[/]` ends the last one that began, `[/name]` says so as a check. `[[` is a bracket that is seen. All sizes are multiples of the size of the text.

| | |
| --- | --- |
| `[color=#f80]`, `[color=gold]` | as in an image editor |
| `[size=1.5]` | larger than what is around it |
| `[font=title]` | a name from `fonts` in `project.haniya`, or the key of an `asset.font` |
| `[outline]`, `[outline=red]` | around the letters |
| `[spacing=0.1]`, `[sup]`, `[sub]` | |
| `[icon=coin]` | what `text.icon` made; it has no end |
| `[link=shop]` | a part that `text.linkAt` finds; it looks as `text.look("link", …)` says |
| `[gold]` | any name given to `text.look` |

A mistake is an error that names the character. Text that players write goes in with `[` doubled: `name.replaceAll("[", "[[")`.

## RichText

- `shown` is how many letters are seen. With `speed` it counts up by itself and is `-1`, all, at the end. Lines never move while letters appear; set `shown: -1` to skip.
- `maxLines` ends the text with `…`. `text.fit(ctx, markup, { size }, { width, height })` is the largest size that fits a box, for buttons in every language.
- `look` names a look for all of it. `color` has linear numbers, and its alpha counts for icons and emoji too.
- `align`, `baseline`, `direction`, `language`, `lineHeight` and `maxWidth` are those of `ctx.setLabel`.
- With a `Canvas` on the same entity it is drawn on the canvas, and its icons are, too.
- It is there from the step after it was added. Icons are children of the entity, made and removed by this package: change the text, not them.
- `text.layout(entity)` and `text.links(entity)` give what was shown last, for effects of your own on single letters.

## Text fields

`ctx.layoutText(value, style)` says where all letters are, with y up as in labels. From that:

- `caretAt(layout, at)` is where the caret stands before character `at`, `indexAt(layout, x, y)` the character that a click means,
- `moved(layout, at, "left" | "right" | "up" | "down" | "home" | "end", x)` where a key goes; keep the `x` of the first `up` or `down`,
- `boxesOf(layout, from, to)` what a selection covers.

They know words that are read from the right, and never stop inside of a letter that is made of several characters. `ctx.input.text` and `ctx.setTextInput` bring what is typed.

## Emoji and other fonts

`text.emoji()` loads Noto Color Emoji for all text, also that of `ctx.setLabel` and `CanvasTexture`. It adds 5 MB to the game, and nothing when it is not called. The default fonts have Latin, Greek, Cyrillic and Chinese letters; for others name a font in `project.haniya`, such as Noto Sans Arabic. Every font is tried for letters that the chosen one lacks. `missing` in `ctx.measureText` counts those that none has.

`{ "op": "package", "name": "@haniya/text-extended" }` in `haniya v2` lists all texts: what they say, how many letters are seen, how many are missing, and where their links are.
