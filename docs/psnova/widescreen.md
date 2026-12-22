# Widescreen and ultra-wide screens

On a screen wider than 16:9 (21:9 or 32:9), Phantasy Star Nova shows more of the world at the sides and keeps the same
view from top to bottom. Nothing is stretched.

## Settings (F10 > Display)

- **Widescreen**: Window (the default) follows your window's shape, so fullscreen on an ultra-wide monitor uses the whole
  width. On a 16:9 screen the game looks exactly as before. 21:9 and 32:9 set the shape yourself; Off keeps the game's own
  shape with black bars at the sides.
- **HUD**: Edges (the default) moves the side parts of the HUD to the real screen edges. 16:9 keeps the whole HUD in the
  middle. Stretched spreads it across the width.

## Field of view (F10 > the game's page)

**Field of view** makes the view wider or narrower while you play, on any screen: from 0.75× to 1.5×, where 1.00× (the
default) is the game's own. The game's own zooms, such as aiming over the shoulder, work on top of it. Story scenes keep
the view they were made for. For one run, set `RECOMP_FOV`.

## HUD size (F10 > Display)

**HUD size** draws the panels along the screen's edges smaller, each towards its own corner: 1.00× (the default) is the
game's own size, 0.50× half of it. Menus, message boxes, names over characters and what sits in the middle keep their
size, and taps and clicks on the item slots follow the smaller picture. It doesn't go above 1.00×: the column on the
right already fills the height of the screen. For one run, set `RECOMP_HUD_SIZE`.

## What stays 16:9

The title screen, menus over a still picture (such as the planet map), movies and black transitions keep their 16:9
shape, with black bars at the sides.

A wider view draws more pixels. If your fps drops, lower Resolution on the Graphics page.

To override the setting for one run, set `RECOMP_ASPECT` to `21:9`, `32:9`, `window` or `native`.
