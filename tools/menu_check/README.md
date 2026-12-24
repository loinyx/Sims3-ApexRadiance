# menu_check

Draws the real menu outside the game, on Linux, and checks its design: every page, in nine combinations of theme,
language, text size, height, the Seasons expansion there or not, and features on, off or at their defaults, at up to five
widths, and what opens after a click.
It compiles `apex_gui.cpp`, the widgets and every feature as they are, so a new page is checked as soon as it is in the
menu.

## Run

```sh
python3 tools/menu_check/run.py                   # everything, as CI does; keeps three pictures of each page
python3 tools/menu_check/run.py --page banding    # one page and its states, with every picture: while working on it
python3 tools/menu_check/run.py --script file.txt # what a script opens: while writing it
python3 tools/menu_check/run.py --self-test       # each rule finds its own mistake, and the model page has none
```

The report is `outputs/menu_check/report/index.html`: what was found, marked on its picture, then the pages. The first
run downloads ImGui, toml++ and Detours (the versions of `vcpkg.json`) and compiles about 190 files, up to seven minutes on
four cores; the next ones compile what changed. Drawing the whole menu then takes about three.

Packages on Ubuntu 24.04:

```sh
sudo dpkg --add-architecture i386 && sudo apt-get update
sudo apt-get install --no-install-recommends clang g++-mingw-w64-i686-posix wine wine32:i386 \
    fonts-open-sans fonts-noto-cjk fonts-tlwg-loma-otf
```

It was only tried on Ubuntu 24.04; Windows needs WSL. Without either, the "Menu design" check of a pull request runs it and
keeps the report.

## What it checks

`rules.py` has the rules, each with what to do about it:

- Words, in English, German, French, Japanese and Russian: cut, drawn over each other or under a control, broken inside,
  too close to their ground's color, of a size outside the scale, without a translation, or drawn without asking for one.
- Colors: only the theme's, and in a `ColorField` the player's.
- A card, at 100% and 200%: its padding, the gaps around it, its two sides, nothing in it, a card inside a card, a
  setting, words or a line outside one.
- A row: the words' and the icons' columns, the right edge, the space to the next row, its name, description, icon, value
  and control on one middle line, an icon of its own.
- A control: its height, corners and words, the space around it, one main button, the last of its line, targets too low to
  click.
- What opens: inside the window, its words off its edge. A dialog also keeps a card's padding and rows, a header, and its
  main button at the right under a line; the actions of a menu have an icon each.
- The page: its title once, with its line, a stop in `kTour`, a line in `SearchParts`, no changed dot while every setting
  is at its default, no two controls with one id, and ImGui's own errors.

A finding is to be fixed. What breaks a rule on purpose has a line in `accepted.txt` with the reason; a line that no
longer matches fails the run, so the list does not go stale.

`model.cpp` has the page to copy from (`Model`) and the page with one mistake per rule (`Wrong`). A new rule needs its
mistake there. What else a rule looks for has its mistake on the pages after it, with `//!`, the rule and words of what the
rule says: `--self-test` wants each one found.

## States

A still page does not show its lists, popups, questions and notices. `states/<page>.txt` opens them, with the page's name
in `kTour`; every run plays it in the dark and in the light theme and measures each `check`. A page that opens something
has one.

```text
# profiles: the question before a preset is shared
features on
go profiles
window 960 0
click Share
expect Cancel
check share
```

| Command | Does |
|---|---|
| `go <page>` | Opens a page by its `kTour` name, without what was searched or open before; `welcome` is what a new player sees, `model`, `wrong` and `wrong-...` are the pages of `model.cpp` |
| `window <width> <height>` | In units; height 0 makes it as tall as the page |
| `language <code>`, `text <scale>` | Menu language and text size |
| `features on\|off`, `feature <name> on\|off`, `fresh` | Every feature's switch, or one; every setting and feature at its default |
| `seasons on\|off` | As if the Seasons expansion were installed, or not (a script starts without it) |
| `unfold` | Opens every Advanced of the page |
| `click <text>`, `rightclick <text>`, `hover <text>` | The pointer on a text: the one that is the whole text, else the first that starts with it |
| `clickat <x> <y>`, `hoverat <x> <y>` | The pointer on what has no words (a switch, a color), in units from the window's corner; a picture has 12 pixels around the window. A row's words in place of y take its height: `clickat 760 Soft glow` |
| `search <words>`, `type <text>`, `key <name>`, `wheel <n>`, `frames <n>` | The menu's search (alone: empty again); input, `f7` pressed as in the game included; time |
| `recording on\|off` | A recording for a report, started or cancelled |
| `log held` | The log file held by another program until the script ends, so that saving a report fails |
| `open <preset>`, `shader <name.fx>` | A saved preset as the file chosen for Import; a shader file of the player's |
| `expect <text>`, `absent <text>`, `texts` | Fails when the text is missing or still there after five seconds; lists the texts |
| `check <name>`, `shapes <name>` | The picture and its shapes, or the shapes alone, as `<page>~states~<name>` and `<page>~states-light~<name>` |

A place in units is right until the page changes above it, so `expect` what the click brings by its own words ("Update
at dusk turned off", not "Undo"). The red button of a question ignores a double click: write `frames 80` before clicking
it. A click on a feature's switch turns it on or off without its hooks, which are the game's.

## Limits

- The game is not there: what a page shows from it (lamps, weather, a save) comes from
  `tools/atmosphere_snapshot/fixture.cpp` or is empty, and a call to it returns 0 (`missing.s` in the output folder).
- The fonts are Open Sans, Noto Sans CJK and Loma in the place of Windows' own, so a word may be a little wider or
  narrower than in the game.
- `framework/overlay.cpp`, `ui/logo.cpp`, `features/video_mp4.cpp` and `dllmain.cpp` are not part of it (`WITHOUT` in
  `run.py`).
- Words over a picture, and what moves when something opens, are not measured. The shapes of a page are measured only
  while all of it is in the window.
- It says whether a page keeps the design, not whether it is a good page. Look at the pictures.
