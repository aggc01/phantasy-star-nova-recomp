# Frame rate

The Vita runs Phantasy Star Nova at 30 FPS. The recomp runs it at **60**, and the game's timing follows, so nothing
runs at double speed.

## Choosing the frame rate

**F10 → Display → Frame rate.** 60 is the default after Setup. 30 plays as the Vita did.

From 0.2.0 Beta the menu also offers **120, 144, 165, 240 and Unlimited**. Pick the rate your monitor refreshes at.
Above 60 the game needs a faster CPU, and the picture only gets smoother if the monitor can show it.

**F1** shows the frame rate, the frame time and a graph of the last frames in the top left corner. Press it again and it adds:

- **1% low**: 99 of every 100 frames in the last ten seconds were at least this fast. Far below the frame rate, it means stutter.
- **GPU, CPU, VRAM and RAM**: how busy your whole PC is, with every other program included. The GPU's temperature and power show
  when its driver gives them (NVIDIA cards, and newer AMD cards).
- **Picture**: the render scale (F2) and the size of the picture it gives.
- **GPU per frame**: how long your graphics card works on each frame. At 60 FPS it has 16.7 ms.

Green is on target, yellow and red are slow. The target is the frame rate you chose, drawn as the dashed line in the graph.
Press **F1** a third time to turn it off. **F10 → Performance → On-screen stats** does the same, and your choice there is kept.

## Where things stand

- On the PCs it was tested on, a walk through the base and a mission field hold 60 every second, at 1× and at 6× the
  Vita's resolution.
- When other programs keep every CPU core busy, the game can fall to about 45 FPS. A PC with two cores and four
  threads holds 60 when nothing else is running.
- From 0.3.5 Beta, what the game counts in frames of a 60th runs right above 60 too. Before, heads and camera pans in story
  scenes stood still above 120 FPS and the scene waited for them, long hair swung by itself, and a stuck companion did not
  look for another way.
- Holding a direction in a menu starts to repeat after about a quarter of a second at every rate, as on the Vita. Then the
  list moves 20 rows a second at 60 and above, and 10 at 30.

## If the game runs slow

1. Close programs that use a lot of CPU while you play (video encoders, browsers with many tabs, game launchers that
   update in the background).
2. Pick a lower preset at the top of **F10 → Graphics**, or lower **Resolution** there. 4× and up needs a strong
   graphics card.
3. You don't need an outside frame limiter (the NVIDIA App, RivaTuner): the game paces itself, so set the rate in F10.
   One set to the game's own rate used to slow the start and the title to about 26 FPS. The game now notices it and
   waits for it without holding up the rest. If a limiter still makes the game stutter, turn it off for the game.
4. Update your graphics driver.

If it is still slow, turn on **F1**, note the numbers and where you were, and open an
[issue](https://github.com/aggc01/phantasy-star-nova-recomp/issues) with a support report from Setup.
