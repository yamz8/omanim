# Omanim

Build [Manim](https://www.manim.community) animations by hand or in code, for [Omarchy](https://omarchy.org). Put shapes, graphs, text and equations on a canvas, drag them to where they should move, and watch it play at once. The file is an ordinary Manim `.py` file all along: what you do on the canvas is written into the code, and what you write in the code shows on the canvas.

![Omanim with a scene of a triangle, a circle and an equation](docs/screenshot.png)

## Making a scene

Press `1` for a circle, or pick any shape on the left. It is added at the playhead, with an animation that brings it in. Drag it to place it. Turn on **Animate** (`A`) and drag it again, and it moves there instead: that is one step on the timeline, and dragging further corrects the same step. Resizing, turning and coloring work the same way.

Drag a corner to size a shape, or an end of a line or arrow to point it somewhere else. What you drag snaps to the middle of the frame, its margins and the other objects; hold Ctrl to place it freely. Hold Shift and click, or drag a box around them, to pick several objects, then move, line up, space, color and animate them together.

Press `G` for a graph. It comes with axes when there are none, and its function is written as on paper: `x^2 / 4 - cos(x)`. One without values everywhere, such as `sqrt(x)` or `1/x`, is drawn where it has them. A graph stays on its axes, so dragging either moves both.

On the timeline, drag a step's right edge to change how long it takes, move it with `[` and `]`, and press `J` to play it together with the one before.

Each change touches only the characters it has to. Comments, loops and everything else you wrote stay as they are, and one undo covers the canvas and the code. If the file changes in another editor, Omanim follows, and asks first if you have unsaved changes.

## What the canvas shows

The canvas draws Circle, Dot, Ellipse, Square, Rectangle, Triangle, Star, Line, Arrow, Text, MathTypst, Axes, NumberPlane and the graphs of `axes.plot(lambda x: …)`, and the usual animations, without starting Manim. Anything else in a scene (a loop, a 3D shape, a custom animation) is kept, marked on the timeline, and shown when you preview with Manim.

Equations are written in [Typst](https://typst.app/docs/reference/math/)'s syntax with Manim's `MathTypst`, so they need no LaTeX.

## Manim

Previews and exports are rendered by Manim, which Omanim offers to install when it's missing:

```sh
uv tool install --with typst manim
```

It looks for `manim` on the `PATH`, then in `~/.local/bin`. `OMANIM_MANIM=/path/to/manim` picks another. Rendering runs the Python in the file, so Omanim only does it when you ask, never on opening one.

Exports are MP4, GIF, transparent MOV, or the last frame as a PNG, from 480p to 4K.

## Shortcuts

| Key | Action |
| --- | --- |
| 1 – 8 | Add a circle, square, rectangle, triangle, star, line, arrow or dot |
| 9, 0 | Add axes, or a number plane |
| G | Add a graph |
| T, M | Add text, or an equation |
| A | Animate changes |
| Space | Play or pause |
| Tab, Shift+Tab | Select the next or previous object |
| Ctrl+A | Select all objects |
| Shift+click | Add an object to the selection, or take it out |
| Arrows | Move the object, or step through time when nothing is selected |
| + − | Resize |
| , . | Turn |
| Return | Edit the text or the function |
| Delete | Delete the object or the step |
| W | Add a pause |
| [ ] | Move the step earlier or later |
| J | Play with the one before |
| PgUp, PgDn, Home, End | Step before or after, start or end |
| C, Ctrl+E | Show or hide the code |
| Escape | Leave the code, the preview or the render |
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
omanim skill install                          # teach agents these commands
```

## Building

```sh
bin/build
bin/test
cmake --install build --prefix ~/.local
```

It needs CMake, a C++ compiler, and Qt 6's base, declarative, multimedia, SVG and Wayland modules. The tests also need `typst`.

MIT licensed. The file picker is from [Omacut](https://github.com/omacom/omacut).
