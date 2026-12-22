# menu_check

Draws the real menu outside the game, on Linux, and checks its design: every page, in eight combinations of theme,
language, text size and height, at up to five widths. It compiles `apex_gui.cpp`, the widgets and every feature as they
are, so a new page is checked as soon as it is in the menu.

## Run

```sh
python3 tools/menu_check/run.py                   # everything, as CI does
python3 tools/menu_check/run.py --page banding    # one page, with every picture: while working on it
python3 tools/menu_check/run.py --self-test       # each rule finds its own mistake, and the model page has none
```

The report is `outputs/menu_check/report/index.html`: what was found, marked on its picture, then the pages. The first
run downloads ImGui, toml++ and Detours (the versions of `vcpkg.json`) and compiles for about two minutes; the next ones
compile what changed. The menu then takes about a minute on four cores.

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

- Words, at every size and language: cut, drawn over each other, broken inside, too close to their ground's color, of a
  size outside the scale, or without a translation.
- Colors: only the theme's.
- Shapes, at 100% and 200%: card padding and gaps, the words' and the icons' columns, the right edge, the space between
  rows, corners, icon sizes, edges between two pixels, targets too low to click.
- The page: its title, a stop in `kTour`, a line in `SearchParts`, and ImGui's own errors.

A finding is to be fixed. What breaks a rule on purpose has a line in `accepted.txt` with the reason; a line that no
longer matches fails the run, so the list does not go stale.

`model.cpp` has the page to copy from (`Model`) and the page with one mistake per rule (`Wrong`). A new rule needs its
mistake there.

## Scripts

`--script file.txt` drives the menu for what a still page does not show: a popup, a confirmation, a state after a click.

```text
features on
go profiles
window 960 0
click Share
expect Cancel
check share
```

| Command | Does |
|---|---|
| `go <page>` | Opens a page by its `kTour` name; `model` and `wrong` are the pages of `model.cpp` |
| `window <width> <height>` | In units; height 0 makes it as tall as the page |
| `language <code>`, `text <scale>` | Menu language and text size |
| `features on\|off`, `feature <name> on\|off` | Every feature's switch, or one |
| `unfold` | Opens every Advanced of the page |
| `click <text>`, `hover <text>`, `clickat <x> <y>`, `wheel <n>`, `type <text>`, `key <name>`, `frames <n>` | Input; a text is found whole, then by its start |
| `expect <text>`, `absent <text>`, `texts` | Fails when the text is missing or still there; lists the texts |
| `check <name>`, `shapes <name>` | Writes the picture and the shapes, or the shapes alone, to the report folder |

## Limits

- The game is not there: what a page shows from it (lamps, weather, a save) comes from
  `tools/atmosphere_snapshot/fixture.cpp` or is empty, and a call to it returns 0 (`missing.s` in the output folder).
- The fonts are Open Sans, Noto Sans CJK and Loma in the place of Windows' own, so a word may be a little wider or
  narrower than in the game.
- `framework/overlay.cpp`, `ui/logo.cpp` and `features/video_mp4.cpp` are not part of it (`WITHOUT` in `run.py`).
- It says whether a page keeps the design, not whether it is a good page. Look at the pictures.
