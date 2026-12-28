# Widescreen, ultra-wide and 4:3 screens

On a screen wider than 16:9 (21:9 or 32:9), Phantasy Star Nova shows more of the world at the sides and keeps the same
view from top to bottom. With 4:3 it is the other way round: the same view from side to side, and more of the world above
and below. Nothing is stretched.

## Settings (F10 > Display)

- **Widescreen**: Window (the default) follows your window's shape, so fullscreen on an ultra-wide monitor uses the whole
  width. On a 16:9 screen the game looks exactly as before. 21:9 and 32:9 set the shape yourself; Off keeps the game's own
  shape with black bars.
- **4:3** fills a 4:3 screen, such as a handheld's or a tablet's. You pick it yourself: Window keeps the game's own shape on
  a screen that isn't wide. On a 16:9 screen it gives a 4:3 picture with black bars at the sides.
- **HUD**: Edges (the default) moves the side parts of the HUD to the real screen edges. 16:9 keeps the whole HUD in the
  middle. Stretched spreads it across the width. With 4:3 the same goes for the top and bottom: Edges keeps the panels at the
  real top and bottom of the screen. The HUD stays there while a message or a menu is up; the menu itself sits in the middle.
  Names and markers over places, characters and enemies stay on them as the camera turns.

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

The title screen, loading pictures, menus over a still picture (such as the planet map), movies and black transitions keep
their 16:9 shape, with black bars at the sides (above and below on a 4:3 screen).

A wider or taller view draws more pixels. If your fps drops, lower Resolution on the Graphics page.

To override the setting for one run, set `RECOMP_ASPECT` to `4:3`, `21:9`, `32:9`, `window` or `native`.
