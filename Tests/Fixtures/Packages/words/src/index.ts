import { definePackage } from "@haniya/engine";
import { names } from "./names.js";
let said = 0;
export const wordFor = (n: number): string => (said++, names[n] ?? String(n));
definePackage("test-words", { state: () => ({ said }) });
