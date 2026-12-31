---
name: omanim
description: Check, draw and render Manim scenes with Omanim's command line. Use when asked to make or change a Manim animation, or to see what a scene file looks like at some moment, on a computer with Omanim installed.
---

# Omanim

A scene is an ordinary Manim Community `.py` file. Write or edit it as text, then:

- `omanim check scene.py --json` lists its scenes and its steps with their times. A step with `"onCanvas": false` is not drawn as Manim will draw it; `"why"` names the call or keyword. It still renders. `"durationComplete": false` means a block hides plays, so `duration` is only a lower bound.
- `omanim frame scene.py --at 2.5 -o frame.png` draws one moment at once, without Manim. Look at the picture before rendering. `--quality l` draws at 854×480, the same size as a low render; the default is 1920×1080.
- `omanim render scene.py -o film.mp4 --quality l` renders with Manim, which runs the file's Python. Leave `--quality` out for 1080p. `.gif`, `.mov` (transparent) and `.png` (the last frame) work too. `--quality l` is 15 fps; pass `--fps 30` to ask for more. A failure prints the traceback and `line N: Error: ...`. The scene folder is not put ahead of the standard library; a local import still works. Do not add two lists (`[1, 0, 0] + [0, 1, 0]` concatenates). Use `np.array`, or add a list to a point such as `dot.get_center()`. `FadeIn(..., shift=)` needs `UP` or `np.array([...])`, not a list.

Each exits 0, or 1 with the reason on stderr. `--scene Name` picks one of several scenes.

To stay editable on Omanim's canvas, put one statement on each line of `construct()`: `circle = Circle(radius=1, color=BLUE).move_to([2, 0, 0])`, then `self.play(Create(circle), run_time=1)`, `self.play(circle.animate.move_to([0, 1, 0]))`, `self.play(MoveAlongPath(dot, circle), run_time=2)`, `self.wait(1)`. To cover part of a path, add `rate_func=lambda t: 0.25 + 0.5 * smooth(t)`, from one proportion of its length to another. To keep a label beside something that moves, write `label.add_updater(lambda m: m.move_to(dot.get_center() + [0.5, 0.5, 0]))`, and `label.clear_updaters()` to let it go. When the dot itself follows something, write `dot.update().get_center()`, or the label can be a frame late. These the canvas draws, too: `line.add_updater(lambda m: m.put_start_and_end_on(a.get_center(), b.get_center()), call_updater=True)` joins two objects, `dot2.add_updater(lambda m: m.move_to(axes2.i2gp(axes.p2c(dot.get_center())[0], graph2)), call_updater=True)` keeps a dot on its graph over another's x, and a tangent is `line.add_updater(lambda m: m.set_angle(angle_of_vector(axes.i2gp(axes.p2c(dot.get_center())[0] + 0.01, graph) - axes.i2gp(axes.p2c(dot.get_center())[0] - 0.01, graph))).move_to(dot.get_center()), call_updater=True)`. `self.play(ReplacementTransform(a, b))` turns one object into another. The canvas draws Circle, Dot, Ellipse, Square, Rectangle, Triangle, Star, Line, Arrow, Text, MathTypst, Axes and NumberPlane, and graphs written as `graph = axes.plot(lambda x: np.sin(x), color=BLUE)` with one expression of arithmetic and `np` functions. Write equations with `MathTypst("x^2 + y^2")`, in Typst's syntax; it needs no LaTeX.
