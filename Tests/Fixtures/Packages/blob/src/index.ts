import { gen } from "@haniya/engine";
/** A pointed thing, twice as large as you say. */
export const pointed = (size: number) => gen.test_blob({ size: size * 2 });
