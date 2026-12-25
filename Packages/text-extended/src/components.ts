import { defineComponent, entity, f32, i32, str, vec4 } from "@haniya/engine";

/** Text with markup on this entity, in place of ctx.setLabel. It shows in the step after it was added or changed. */
export const RichText = defineComponent("text.RichText", {
  /** Such as "Found [icon=key] a [gold]key[/]!" */
  text: str(),
  /** Of a letter's em, in the unit of the entity. All sizes in markup and looks are multiples of it. */
  size: f32(24),
  /** A look given to text.look, for all of it. */
  look: str(),
  /** Linear, for parts that have none. Its alpha counts for all, icons included. */
  color: vec4([1, 1, 1, 1]),
  font: str(),
  align: str("left"),
  baseline: str("alphabetic"),
  direction: str("auto"),
  language: str(),
  lineHeight: f32(1.25),
  /** Wraps lines that are longer; 0 never does. */
  maxWidth: f32(0),
  /** Ends with "…" where there would be more lines; 0 for any number. */
  maxLines: i32(0),
  /** How many letters can be seen; all when it is below 0. Lines are where they will be when all is there. */
  shown: f32(-1),
  /** Letters that appear in a second; `shown` counts up from 0, and is -1 again at the end. */
  speed: f32(0),
  layers: i32(1),
});

/** An icon between the letters: a child of the entity with the text, made by this package. */
export const TextIcon = defineComponent("text.Icon", { of: entity(), number: i32(), name: str() });
