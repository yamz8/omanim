# Omanim

Build [Manim](https://www.manim.community) animations by hand or in code, for [Omarchy](https://omarchy.org). Put shapes, graphs, text and equations on a canvas, drag them to where they should move, and watch it play at once. The file is an ordinary Manim `.py` file all along: what you do on the canvas is written into the code, and what you write in the code shows on the canvas.

![Omanim with a point and its label following a graph, beside the code](docs/screenshot.png)

## Installing

On Omarchy, or any Arch Linux:

```sh
sudo pacman -S --needed base-devel cmake qt6-base qt6-declarative qt6-multimedia qt6-multimedia-ffmpeg qt6-svg qt6-wayland typst xdg-desktop-portal
git clone https://github.com/yamz8/omanim
cd omanim
bin/build
cmake --install build --prefix ~/.local
```

Omanim is then in the app launcher, and `omanim` on the command line when `~/.local/bin` is on the `PATH`.

## Making a scene

Press `1` for a circle, or pick any shape on the left. It is added at the playhead, where the mouse is on the canvas or else in free space, with an animation that brings it in. Drag it to place it. Turn on **Animate** (`A`) and drag it again, and it moves there instead: that is one step on the timeline, and dragging further corrects the same step. Resizing, turning and coloring work the same way. Press `N` first to make the next drag a move of its own.

Something small, such as a dot, snaps onto curves and outlines, and on a graph to its ends, its crests and where it is zero. An X typed in the panel keeps it on the graph. With Animate on, drag it from one place on a curve to another and it travels along the curve. Press `F` to send it all the way: round a circle, or to the end of a graph.

To keep a label beside a dot, pick both and press `L`. From there on it goes wherever the dot goes, and dragging it changes where it sits beside it. `L` again lets it go. `X` fades out whatever is picked, at the playhead.

`K` keeps things together in other ways. Pick a line and a dot on a graph, and the line touches the graph there from then on, turning as the dot goes along. Pick a dot on each of two graphs, and the second stays over the same x as the first. Pick a line and two objects, and it joins them wherever they go. `L` lets go of any of these.

To turn one object into another, place both, pick the first and then the second, and press `I`. If the second has only just appeared, it comes from the first instead of being drawn.

Drag a corner to size a shape, or an end of a line or arrow to point it somewhere else. What you drag snaps to the middle of the frame, its margins and the other objects; hold Ctrl to place it freely, or type its X, Y and angle in the panel. `Ctrl+D` duplicates it. Click again to pick what lies underneath. Hold Shift and click, or drag a box around them, to pick several objects, then move, line up, space, color and animate them together.

Press `G` for a graph. It comes with axes when there are none, and its function is written as on paper: `x^2 / 4 - 2 sin(x)`, `e^x` or `|x|`. What is written together belongs together: `1/2x` is one over 2x, and `1/2 x` is half of x. One without values everywhere, such as `sqrt(x)` or `1/x`, is drawn where it has them. A graph stays on its axes, so dragging either moves both.

`C` shows the code beside the canvas, with the line that makes what you picked marked in it. Drag the line between them to give either more room, and double-click it to put it back.

On the timeline, drag a step to another place, or its right edge to change how long it takes. The panel sets its pace: smooth, even, or there and back. `[` and `]` move it too, and `J` plays it together with the one before. Ctrl and the mouse wheel zoom it. The keys work on the step you click, or else on the one at the playhead.

Each change touches only the characters it has to. Comments, loops and everything else you wrote stay as they are, and one undo covers the canvas and the code. If the file changes in another editor, Omanim follows, and asks first if you have unsaved changes.

Ctrl+S includes what you're typing in the panel. If a value is invalid, correct it or press Escape to restore the previous value. Undo stops at the last save, even in a series of arrow-key moves.

If two objects share a Python name, Omanim blocks deletion on the canvas and points to the other assignment. Give the objects distinct names in the code before deleting one.

## What the canvas shows

The canvas draws Circle, Dot, Ellipse, Square, Rectangle, Triangle, Star, Polygon, Line, Arrow, Vector, Arc, Text, MathTypst, Axes, NumberPlane and the graphs of `axes.plot(lambda x: …)`, and the usual animations, moves along a path, labels kept beside what they name and lines that touch a graph among them, without starting Manim. Anything else in a scene (a loop, a 3D shape, a custom animation) is kept, marked on the timeline, and shown when you preview with Manim.

A Polygon, an Arc and a Vector are written in the code, such as `Polygon([0, 0, 0], [3, 0, 0], [0, 4, 0])`.

Equations are written in [Typst](https://typst.app/docs/reference/math/)'s syntax with Manim's `MathTypst`, so they need no LaTeX.

## Manim

Previews and exports are rendered by Manim, which Omanim offers to install when it's missing:

```sh
uv tool install --with typst manim
```

It looks for `manim` on the `PATH`, then in `~/.local/bin`. `OMANIM_MANIM=/path/to/manim` picks another. A preview that finishes while you work on waits until you press `R` again. While it shows, the timeline seeks in it. Rendering runs the Python in the file, so Omanim only does it when you ask, never on opening one.

Exports are MP4, GIF, transparent MOV, or the last frame as a PNG, from 480p to 4K.

## Shortcuts

| Key | Action |
| --- | --- |
| 1 – 8 | Add a circle, square, rectangle, triangle, star, line, arrow or dot |
| 9, 0 | Add axes, or a number plane |
| G | Add a graph |
| T, M | Add text, or an equation |
| A | Animate changes |
| N | Start another move, rather than correct the last |
| F | Move the object along the curve it is on, or along the other one picked |
| L | Attach one object to another, or detach it |
| K | Keep a line touching a graph or between two objects, or a dot over the same x as another |
| I | Turn the first object picked into the second |
| X | Fade out what is picked |
| Space | Play or pause |
| Tab, Shift+Tab | Select the next or previous object |
| Ctrl+A | Select all objects |
| Shift+click | Add an object to the selection, or take it out |
| Arrows, Shift+arrows | Move the object a little, or a whole unit. With nothing selected, Left and Right step through time |
| + − | Resize |
| , . | Turn |
| Return | Edit the text or the function, or the code when it shows |
| Ctrl+D | Duplicate |
| Delete | Delete the object or the step |
| W | Add a pause |
| [ ] | Move the step earlier or later |
| J | Play with the one before |
| PgUp, PgDn, Home, End | Step before or after, start or end |
| C, Ctrl+E | Show or hide the code |
| Escape | Let go of a drag, or leave the code, the preview or the render |
| R, Ctrl+R | Preview with Manim |
| Ctrl+Shift+E | Export |
| Ctrl+Z, Ctrl+Shift+Z | Undo, redo |
| Ctrl+N, Ctrl+O, Ctrl+S, Ctrl+Shift+S | New, open, save, save as |
| ?, F1 | Show the shortcuts |
| Q, Ctrl+Q | Quit |

## Command line

```sh
omanim scene.py                               # open the window
omanim check scene.py --json                  # its scenes and steps
omanim frame scene.py --at 2.5 -o frame.png   # one moment, without Manim
omanim render scene.py -o film.mp4            # the film, with Manim
omanim skill install                          # teach Claude Code these commands
```

## Building

```sh
bin/build
bin/test
cmake --install build --prefix ~/.local
```

It needs CMake, a C++ compiler, and Qt 6's base, declarative, multimedia, SVG and Wayland modules. The tests also need `typst`.

MIT licensed. The file picker is from [Omacut](https://github.com/omacom/omacut).
