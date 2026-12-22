"""The menu's design rules, measured on the shapes and texts the real menu draws (driver.cpp writes them as .geo files).

Every length is in units (docs/ui.md, "Design tokens"): pixels divided by ApexUi::Unit(). A rule that needs exact
positions runs only at 100% text size, where a unit is a pixel; the rules about words run at every size and language.
"""
import collections
import re

TEXT_SIZES = (12, 13, 15, 17, 23, 26)       # micro, small, body, card title, page title, display
ICON_SIZES = (12, 14, 16, 18, 20, 22)       # 12: a link's arrow; the others are kIconSmall .. kIconPage
CORNERS = (6, 8, 10, 12, 16)                # VioletTheme::kRadius*
PAD = 16                                    # a card's padding on its four sides, and the space between two cards
WORDS = 64                                  # kPageMark: where the words start beside an icon
ICON_CENTRE = 34                            # the middle of the 36-unit icon column
RIGHT_EDGES = (PAD, PAD + 6, PAD + 8)       # a control; an 18-unit icon or a 14-unit chevron in a 30-unit button
ROW_GAPS = (12, 15, 16, 22, 24, 25, 26, 28, 32, 33, 38) # under a group's label, rows, a row without a description, list, group
WIDE_CARD = 440                             # narrower cards have no icon column (docs/ui.md, "One icon column")
MIN_CONTRAST = 3.5
MIN_TARGET = 24

RULES = {
    "text-cut": "Words are cut by an edge or leave their box. Let them wrap, or use a widget that shortens them with a tooltip.",
    "text-overlap": "Two texts are drawn over each other.",
    "word-cut": "A word is broken in the middle. Give the text more room or a shorter wording.",
    "text-size": "A text size outside the type scale. Use the row and title widgets, or the k*Scale constants.",
    "icon-size": "An icon size outside the scale: kIconSmall 14, a button's 16, kIconMedium 18, kIconRail 20, kIconPage 22.",
    "corner": "A corner outside the scale: VioletTheme::kRadius* (6, 8, 10, 12, 16) or fully round.",
    "color": "A color that is not a theme token. Use VioletTheme::k*, so the menu follows every theme, dark and light.",
    "contrast": "Words too close to the color behind them.",
    "card-padding": "A card's content does not keep 16 units from its sides.",
    "card-gap": "Two cards are not 16 units apart (12 between tiles).",
    "words-column": "The words of a row do not start in the card's column, 64 units from its side. Draw the row with a row widget.",
    "icon-column": "An icon is not centred in the icon column.",
    "right-edge": "A control does not end at the card's right padding.",
    "row-gap": "Two rows are not on the spacing scale. Leave the gap to the widgets; never add Spacing, Dummy or NewLine.",
    "blurry": "A surface's edge falls between two pixels. Round the position (std::round) before drawing.",
    "small-target": "Something to click is lower than 24 units.",
    "page-title": "The page has no title in the title's place. Every page starts with PageHeader, PageTitle or BreadcrumbHeader.",
    "untranslated": "A text without a translation. Add it to i18n/tr_*.cpp and every i18n/lang_<code>.cpp.",
    "imgui-error": "ImGui reported an error on this page.",
}

Shape = collections.namedtuple("Shape", "kind order x0 y0 x1 y1 size color clip text")
Finding = collections.namedtuple("Finding", "rule page text x0 y0 x1 y1 detail")


def alpha(color):
    return int(color[:2], 16)


def rgb(color):  # ImGui's AABBGGRR
    return int(color[6:8], 16), int(color[4:6], 16), int(color[2:4], 16)


def luminance(c):
    f = [v / 255 / 12.92 if v <= 10 else ((v / 255 + 0.055) / 1.055) ** 2.4 for v in c]
    return 0.2126 * f[0] + 0.7152 * f[1] + 0.0722 * f[2]


def near(value, scale, tolerance=0.6):
    return any(abs(value - s) <= tolerance for s in scale)


class Page:
    """One picture's shapes: T texts, F fills, S outlines, C icons, I items, E lines that end inside a word; and U the texts
    without a translation, G ImGui's errors"""

    def __init__(self, name, lines):
        self.name, self.shapes = name, collections.defaultdict(list)
        self.missing, self.errors = [], []
        for order, line in enumerate(lines):
            p = line.rstrip("\n").split("\t")
            if p[0] == "W":
                self.x, self.y, self.unit = float(p[1]), float(p[2]), float(p[5])
                self.w, self.h = (float(p[3]) - self.x) / self.unit, (float(p[4]) - self.y) / self.unit
                self.exact = self.unit in (1, 2) and float(p[6]) < 1 # whole pixels, and nothing is scrolled away
            elif p[0] == "U":
                self.missing.append(p[1])
            elif p[0] == "G":
                self.errors.append(p[1])
            elif p[0] in "TFSCIE" and len(p) > 8:
                u, box, clip = self.unit, [float(v) for v in p[1:5]], [float(v) for v in p[7].split(",")]
                at = lambda b: ((b[0] - self.x) / u, (b[1] - self.y) / u, (b[2] - self.x) / u, (b[3] - self.y) / u)
                size = float(p[5]) / (1 if p[0] == "I" else u)
                s = Shape(p[0], order, *at(box), size, p[6], at(clip), p[8])
                if self.visible(s):
                    self.shapes[p[0]].append(s)
        self.texts = [t for t in self.shapes["T"] if t.text.strip() and alpha(t.color) > 8]
        self.fills = [f for f in self.shapes["F"] if alpha(f.color) > 20]
        self.lines = [s for s in self.shapes["S"] if alpha(s.color) > 20]
        self.icons, self.items = self.shapes["C"], self.shapes["I"]
        framed = [s for s in self.lines if abs(s.size - 12) < 0.6 and s.x1 - s.x0 > 200 and s.y1 - s.y0 > 40]
        area = lambda s: (s.x1 - s.x0) * (s.y1 - s.y0)
        self.cards = sorted((c for c in framed if not any(inside(c, d) and area(d) > area(c) + 1 for d in framed)),
                            key=lambda c: (c.x0, c.y0))

    def visible(self, s):
        c = s.clip
        return (s.x1 > c[0] + 0.5 and s.x0 < c[2] - 0.5 and s.y1 > c[1] + 0.5 and s.y0 < c[3] - 0.5
                and s.x1 > 0 and s.x0 < self.w and s.y0 < self.h)

    def contents(self, card):
        """What is drawn in a card, but its own surface and what spans it from side to side"""
        width = card.x1 - card.x0
        return [s for s in self.texts + self.icons + self.fills + self.lines
                if s is not card and inside(s, card) and s.x1 - s.x0 < width - 4]


def inside(a, b):
    return a.x0 >= b.x0 - 0.6 and a.x1 <= b.x1 + 0.6 and a.y0 >= b.y0 - 0.6 and a.y1 <= b.y1 + 0.6


def bands(shapes):
    """The rows of a card: its contents joined where they share a line"""
    out = []
    for s in sorted(shapes, key=lambda s: s.y0):
        if out and s.y0 < out[-1][1] + 5:
            out[-1][1] = max(out[-1][1], s.y1)
            out[-1][2].append(s)
        else:
            out.append([s.y0, s.y1, [s]])
    return out


def words(shapes):
    return next((s.text[:40] for s in sorted(shapes, key=lambda s: (s.y0, s.x0)) if s.kind == "T"), "")


# ---- the rules about words: every size and language ----

def text_cut(p):
    boxes = [f for f in p.fills if f.x1 - f.x0 > 20 and f.y1 - f.y0 > 14 and alpha(f.color) > 40]
    for t in p.texts:
        over = max(t.x1 - t.clip[2], t.clip[0] - t.x0)
        if over > 1:
            yield t, f"{over:.0f} units past the edge that clips it"
        elif t.x0 < 0 or t.x1 > p.w + 0.5:
            yield t, "outside the window"
        else:
            middle = (t.y0 + t.y1) / 2
            box = min((f for f in boxes if f.x0 <= t.x0 < f.x1 and f.y0 <= middle < f.y1), default=None,
                      key=lambda f: (f.x1 - f.x0) * (f.y1 - f.y0))
            if box and t.x1 > box.x1 - 2:
                yield t, f"{t.x1 - box.x1 + 2:.0f} units too long for its {box.x1 - box.x0:.0f}-unit box"


def text_overlap(p):
    for i, a in enumerate(p.texts):
        for b in p.texts[i + 1:]:
            if (min(a.x1, b.x1) - max(a.x0, b.x0) > 2 and min(a.y1, b.y1) - max(a.y0, b.y0) > 4 and a.text != b.text
                    and max(a.clip[0], b.clip[0]) < min(a.clip[2], b.clip[2])):
                yield a, f'over "{b.text[:40]}"'


def word_cut(p):
    for t in p.shapes["E"]:
        yield t, f"at the end of a line of {t.x1 - t.x0:.0f} units"


def text_size(p):
    top = min((c.y0 for c in p.cards), default=200)
    for t in p.texts:
        title = 17 <= t.size <= 23.6 and t.y0 < top # a title too narrow for its longest word is drawn smaller
        if not title and not near(t.size, TEXT_SIZES, 0.75):
            yield t, f"{t.size:.1f} units"


def contrast(p):
    for t in p.texts:
        middle = ((t.x0 + t.x1) / 2, (t.y0 + t.y1) / 2)
        ground = (0, 0, 0)
        for f in p.shapes["F"]:
            if f.order < t.order and f.x0 <= middle[0] <= f.x1 and f.y0 <= middle[1] <= f.y1:
                a = alpha(f.color) / 255
                ground = tuple(g + (c - g) * a for g, c in zip(ground, rgb(f.color)))
        a = alpha(t.color) / 255
        ink = tuple(g + (c - g) * a for g, c in zip(ground, rgb(t.color)))
        x, y = luminance(ink), luminance(ground)
        ratio = (max(x, y) + 0.05) / (min(x, y) + 0.05)
        if ratio < MIN_CONTRAST:
            yield t, f"{ratio:.1f}:1, at least {MIN_CONTRAST}:1"


# ---- the rules about shapes: at 100% text size ----

def icon_size(p):
    for c in p.icons:
        if not near(c.size, ICON_SIZES, 0.3):
            yield c, f"{c.size:.1f} units"


def corner(p):
    for s in p.fills + p.lines:
        side = min(s.x1 - s.x0, s.y1 - s.y0)
        if s.size <= 0 or side <= 8 or s.size >= side / 2 - 0.6:
            continue
        if not near(s.size, CORNERS) and not near(s.size, (c - 1 for c in CORNERS), 0.1): # (a fill inside its outline)
            yield s, f"{s.size:.1f} units on {s.x1 - s.x0:.0f} x {s.y1 - s.y0:.0f}"


def color(p, tokens):
    for s in p.texts + p.icons + p.fills + p.lines:
        if not any(max(abs(a - b) for a, b in zip(rgb(s.color), t)) <= 1 for t in tokens):
            yield s, "#%02X%02X%02X" % rgb(s.color)


def card_padding(p):
    for card in p.cards:
        inner = p.contents(card)
        if not inner or card.y1 > p.h - 1:
            continue
        sides = {
            "left": (min(inner, key=lambda s: s.x0), lambda s: s.x0 - card.x0),
            "right": (max(inner, key=lambda s: s.x1), lambda s: card.x1 - s.x1),
            "top": (min(inner, key=lambda s: s.y0), lambda s: s.y0 - card.y0),
            "bottom": (max(inner, key=lambda s: s.y1), lambda s: card.y1 - s.y1),
        }
        tile = card.y1 - card.y0 < 90 # (centred in a height it shares with its neighbours)
        for side, (s, distance) in sides.items():
            d = distance(s)
            if d < (14 if tile else PAD) - 1.1:
                yield s, f"{d:.0f} units from the card's {side}"
            elif not tile and side in ("top", "bottom") and d > PAD + 10.5:
                yield s, f"{d:.0f} units from the card's {side}"


def card_gap(p):
    for a, b in zip(p.cards, p.cards[1:]):
        gap = b.y0 - a.y1
        between = any(a.y1 < t.y0 < b.y0 for t in p.texts if a.x0 <= t.x0 < a.x1) # (a heading of its own)
        if abs(a.x0 - b.x0) < 1 and -1 <= gap < 60 and not between and not near(gap, (12, PAD)):
            yield b, f"{gap:.0f} units under the card above"


def rows(p):
    for card in p.cards:
        if card.x1 - card.x0 >= WIDE_CARD and card.y1 - card.y0 > 90:
            yield card, bands(p.contents(card))


def words_column(p):
    for card, lines in rows(p):
        for _, _, line in lines:
            texts = [s for s in line if s.kind == "T"]
            if texts:
                first = min(texts, key=lambda s: s.x0)
                left = min([first.x0] + [b.x0 for b in line if b.kind in "FS" and inside(first, b)]) - card.x0 # (a button's own edge)
                if not near(left, (WORDS,)):
                    yield first, f"{left:.0f} units from the card's side"


def icon_column(p):
    for card, lines in rows(p):
        for _, _, line in lines:
            for s in line:
                middle = (s.x0 + s.x1) / 2 - card.x0
                if s.kind == "C" and s.x0 - card.x0 < WORDS - 2 and not near(middle, (ICON_CENTRE,)):
                    yield s, f"centred {middle:.0f} units from the card's side"


def right_edge(p):
    for card, lines in rows(p):
        for _, _, line in lines:
            last = max(line, key=lambda s: s.x1)
            d = card.x1 - last.x1
            if last.kind != "T" and d < 60 and not near(d, RIGHT_EDGES):
                yield last, f"{d:.0f} units from the card's right side"


def row_gap(p):
    for _, lines in rows(p):
        for a, b in zip(lines, lines[1:]):
            gap = b[0] - a[1]
            if words(a[2]) and words(b[2]) and 12.6 < gap and not near(gap, ROW_GAPS):
                yield min(b[2], key=lambda s: s.x0), f'{gap:.0f} units between "{words(a[2])}" and "{words(b[2])}"'


def blurry(p):
    for s in p.fills + p.lines:
        if s.x1 - s.x0 > 6 and s.y1 - s.y0 > 6:
            at = (s.x0 * p.unit + p.x, s.y0 * p.unit + p.y, s.x1 * p.unit + p.x, s.y1 * p.unit + p.y) # in pixels
            if any(abs(v - round(v)) > 0.12 for v in at):
                yield s, f"at {at[0]:.2f}, {at[1]:.2f}"


def small_target(p):
    for i in p.items:
        height, width = i.y1 - i.y0, i.x1 - i.x0
        if height < MIN_TARGET - 0.6 and not (abs(width - 32) < 1 and abs(height - 18) < 1) and "##Card" in i.text:
            yield i, f"{width:.0f} x {height:.0f} units"


def page_title(p):
    left = min((c.x0 for c in p.cards), default=None)
    if left is None:
        return
    if not any(17 <= t.size <= 23.6 and near(t.x0 - left, (WORDS,), 1.1) and t.y0 < min(c.y0 for c in p.cards) for t in p.texts):
        yield p.cards[0], "no title over the first card"


def check(page, tokens):
    """Every finding on a page"""
    rules = {"text-cut": text_cut, "text-overlap": text_overlap, "word-cut": word_cut, "text-size": text_size, "contrast": contrast,
             "color": lambda p: color(p, tokens)}
    if page.exact:
        rules.update({"icon-size": icon_size, "corner": corner, "card-padding": card_padding, "card-gap": card_gap,
                      "words-column": words_column, "icon-column": icon_column, "right-edge": right_edge,
                      "row-gap": row_gap, "blurry": blurry, "small-target": small_target, "page-title": page_title})
    out = []
    for rule, run in rules.items():
        for s, detail in run(page):
            out.append(Finding(rule, page.name, re.sub(r"#\d+$", "", s.text), s.x0, s.y0, s.x1, s.y1, detail))
    out += [Finding("untranslated", page.name, t, 0, 0, 0, 0, "") for t in page.missing]
    out += [Finding("imgui-error", page.name, t, 0, 0, 0, 0, "") for t in page.errors]
    return out
