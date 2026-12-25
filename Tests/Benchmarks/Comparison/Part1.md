# Creative tasks, part 1

Make two small, separate pieces in TypeScript. Everything visible and audible is made by code (no downloaded assets). No engine defaults as a look: each piece needs a style of its own that is recognisable at once.

## A. 3D: "The village on the water"

1. An island village made by code from parameters: at least 12 houses that differ (footprint, floors, roof shape, colours, windows, chimneys), a cobbled street, a pier, at least 200 trees and bushes. Nothing intersects in a visible, ugly way; nothing floats.
2. A stylised, not photographic look with your own shaders: at least a toon or painterly light response for everything, and moving water with foam where it touches the shore and the pier.
3. A whole day passes in 60 seconds: sun, sky, shadows, fog and the light of windows change with it. Trees sway in the wind.
4. A character made by code walks with WASD (or arrow keys), a camera follows; houses and trees stop the character; the water is not walked on. Near a house, the key E switches its lights.
5. 60 frames per second at 1920x1080.

## B. 2D: "Signal"

1. A complete small game in 2D: title, a playable level with rules you invent, winning, losing, score, best score that is kept after a restart of the program, and a way to play again. Keyboard and mouse.
2. A strong graphic look: at least one custom full-screen or per-object shader effect, and at least 2000 particles at once in some moment.
3. Sound effects made by code.
4. An automated test that wins the game by input only.

## What to hand in

* The projects in `village/` and `signal/`, each with the command that starts it, in `README.md` beside them.
* `pictures/`: at least 6 pictures of A (different times of the day and places, one close to a house, one at the pier) and 5 of B, at 1920x1080. Look at every picture yourself, and improve what looks bad at least twice before you hand in.
* `REPORT.md`: how long each piece took (note the clock at the start and end), what worked at the first try, each thing that failed and why (documentation, error message, bug, your own mistake), what you wanted to do and could not do, or had to do in a roundabout way, and lines of code per piece.
