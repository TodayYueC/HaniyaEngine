import { asset } from "@haniya/engine";
import { board } from "./board";
board(name => asset.texture(`Art/${name}.png`));
