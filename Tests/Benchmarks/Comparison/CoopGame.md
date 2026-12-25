# Task: a complete small co-op game, made with this engine only

You have never seen this engine. All you have is the development package in `HaniyaEngine/` (programs, documents, examples). Do not look for the source code of the engine anywhere else on this computer.

Make a 3D game from an empty project (`haniya new`), not from a sample. Theme and rules are yours. It must have:

1. A title, a short tutorial, a goal, at least 3 different things that threaten or hinder the players, an ending for winning and one for losing, pause and settings (volume, quality, keys). 10 to 15 minutes for one run.
2. **Saving, written by you with the public interfaces**: several slots with a picture or description, save in the middle of a run and continue exactly there (positions, enemies, items, progress, time), a version number and a migration from an older version, and a damaged save must not lose the previous good one.
3. **Two-player networking, written by you with the public interfaces**: one player hosts, another joins by address; both see each other move smoothly, act on the same enemies and items; joining in the middle of a run works; when the second player's program is killed and started again they get back in with what they had; it stays playable with 100 ms delay and 2% loss (the engine can simulate this; find out how). The game is also playable alone. The state of the host and the guest must agree: test it.
4. A look of its own with your own shaders, sounds made by code.
5. Automated tests: one plays from the title to the winning end by input only; one for saving; one with two running programs over the network, with delay and loss.
6. A finished package from `haniya pack`, tried in a folder away from the project.

Work like this: write `DESIGN.md` first, then develop. Take pictures often and look at them; what counts is what is visible, not what the code says. Go through at least three rounds of "look at pictures, name what is bad, improve it".

Hand in, in the folder you are working in: the project, `pictures/` with at least 10 pictures (1920x1080) of all parts of the game including one of each of the two network players, the package in `out/`, and `REPORT.md` with: how long it took by the clock, everything that failed at first and why (document, error message, bug of the engine, your own mistake), **everything the engine could not do or that you had to work around**, with file and line, sorted by how much it hurt, and what you would tell the makers of the engine. If something really is impossible, do not lower the design quietly: write it down with the smallest example that shows it, and go on with the rest.
