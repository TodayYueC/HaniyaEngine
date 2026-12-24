import { asset } from "@haniya/engine";
import { board, pictures } from "./board";
// The ground by code, the beings from files.
board(name => ["water", "sand", "grass", "stone"].includes(name) ? pictures[name]() : asset.texture(`Art/${name}.png`));
