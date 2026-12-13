# Bloom and Brightness

Nova adds a soft glow (bloom) over every 3D frame. Some players like the picture clearer. **F10 → Graphics** has two
sliders for it.

- **Bloom**, 0 to 100%. 100% is the game's own picture. Lower it for less glow; at 0% there is none.
- **Brightness**, 50% to 200%, default 100%. It raises the game's own exposure, so shadows and mid-tones come up
  without greying the blacks, and the menus and HUD keep their brightness.

The glow is light the game adds to the whole frame, not only around lamps. With less bloom the picture gets darker
overall: with Bloom at 0% the base, a mission field and a story scene came out 22-29% darker. **Brightness at about
150%** brings it back to the usual level.

Both sliders cost nothing: the frame rate is the same at any setting. A change shows at the next frame.

In `settings.ini` they are `bloom_strength` (0 to 1) and `brightness` (0.5 to 2). The older `bloom = 0` from Beta 3
still means 0%.

## How it works

Every 3D frame, the game draws a bright copy of the scene into two small targets (240×136 and 120×68), blurs it, and
adds it back in one last pass that also applies the game's tone curve. The recomp finds that pass (the pack names it
with `RECOMP_BLOOM_COMPOSITE` and `RECOMP_BLOOM_TARGETS`) and scales two of its values for that one draw: the bloom
weights for **Bloom** and the exposure for **Brightness**. At 0% the two bloom targets are also left black. The game's
own curve does the rest, which is why the picture stays natural. The code is in `runtime/gfx/gfx_dispatch.c`.

The title screen, the loading screens and the planet map have no bloom, so they don't change.
