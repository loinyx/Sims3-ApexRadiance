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
RIGHT_EDGES = {18: PAD + 6, 14: PAD + 8, 16: PAD + 7} # an icon's, by its size, in the middle of its 30-unit button; anything else: PAD
ROW = 30                                    # the least a row is high: a name alone has this much room, though its words are 15
WIDE_CARD = 440
ROW_GAPS = (12, 15, 16, 32)                 # over or under what is not a row, a group's label or a header
COLUMN = 280                                # the widest control column: a button is as wide as its words
NEIGHBOUR = 8                               # between a control and what is beside or under it
CONTROLS = (22, 38)                         # how high a button or a field is (chips are lower, tiles higher)
SWITCH = (32, 18)
MIN_CONTRAST = 3.5
MIN_SEEN = 1.5                              # an icon is a mark: it may be faint, not lost in its ground
MIN_TARGET = 24
LOW_WINDOW = 460                            # kLowWindow: page titles leave their second line out
SCREEN = 1080 - 32                          # pixels: the most a dialog is high
OVER = ("##Tooltip", "##Popup", "##Combo", "##Menu", "##Notice", "##UndoToast", "##ApexCaptureNote") # what opens for a moment; any other window over the page is a dialog
DOT = "fdb7cf"                              # VioletTheme::kAccentText (BBGGRR), the changed dot after a row's label

RULES = {
    "text-cut": "Words are cut by an edge or leave their box. Let them wrap, or use a widget that shortens them with a tooltip.",
    "text-overlap": "Two texts are drawn over each other.",
    "word-cut": "A word is broken in the middle. Give the text more room or a shorter wording.",
    "text-size": "A text size outside the type scale. Use the row and title widgets, or the k*Scale constants.",
    "icon-size": "An icon size outside the scale: kIconSmall 14, a button's 16, kIconMedium 18, kIconRail 20, kIconPage 22.",
    "corner": "A corner outside the scale: VioletTheme::kRadius* (6, 8, 10, 12, 16) or fully round.",
    "color": "A color that is not a theme token. Use VioletTheme::k*, so the menu follows every theme, dark and light.",
    "contrast": "Words or an icon too close to the color behind them.",
    "card-padding": "A card's content does not keep 16 units from its sides.",
    "card-gap": "Two cards, or a card and the title, note or heading over it, are not 16 units apart (12 between tiles), have a line between them, or stand side by side with different heights.",
    "words-column": "The words of a row do not start in the card's column, 64 units from its side, or stand loose between two cards. Draw the row with a row widget.",
    "icon-column": "An icon is not centred in the icon column.",
    "right-edge": "A control or a value does not end at the card's right padding, or is cut by the card's side.",
    "row-gap": "Two rows are not on the spacing scale (16 between rows and around a header's one line, 32 over a group's label, 12 under it), or a label has nothing under it. Leave the gap to the widgets; never add Spacing, Dummy, Separator or NewLine.",
    "row-shape": "A row unlike the others: name 15, description 13 and muted in at most four lines, icon 18, and all of it, its value and its control on one middle line; a name is cut only where there is no room.",
    "row-icon": "Two rows of a card with one icon, one with its card's icon, or a row or an action without one beside others that have it. Give the row its own in ui/row_icons.h.",
    "control": "A button or field unlike the others: corners 8, icon 16, words in the middle and inside, as high as the one beside it and no wider than its words need; two or three choices stay in sight in English. Use the button and field widgets.",
    "crowded": "Less than 8 units between a control and what is beside, over or under it.",
    "main-button": "Two main buttons in sight, or one that is not the last of its buttons. A page has one main action, the others are secondary buttons; a dialog's stands at the right under a line (ModalFooter, ModalLastAction).",
    "card-shape": "A card that is empty, inside another card, with two headers, narrower than the page or drawn by hand; or a setting outside a card. Use BeginCard and EndCard.",
    "popup": "A tooltip, menu, list or dialog that runs out of the window, or whose words touch its edge; a dialog higher than a 1080p screen; a menu's line with nothing under it. Use Tooltip, BeginActionMenu, BeginDropdown, BeginModal.",
    "blurry": "A surface's edge falls between two pixels. Round the position (std::round) before drawing.",
    "small-target": "Something to click is lower than 24 units.",
    "same-id": "Two controls with one ImGui id: a click reaches the wrong one. Another label, a ## suffix, or PushID around each card.",
    "changed": "A row says it is changed with every setting at its default: the default given to the row is not the registered one.",
    "page-title": "The page has no title in the title's place, has two, one without its line or under a control, or says it again in a card; or a dialog has no header (ModalHeader). Every page starts with PageHeader, PageTitle or BreadcrumbHeader; a card whose name is the page's has no header.",
    "untranslated": "A text without a translation, or drawn without asking for one. Add it to i18n/tr_*.cpp and every i18n/lang_<code>.cpp; I18n::Trf for a text with values.",
    "imgui-error": "ImGui reported an error on this page.",
}

LETTERS = {"russian": "[\u0400-\u04FF]", "japanese": "[\u3040-\u30FF\u4E00-\u9FFF]"} # the languages whose own letters tell a text left in English

Shape = collections.namedtuple("Shape", "kind order x0 y0 x1 y1 size color clip text player", defaults=("",)) # player: in the color a ColorField picks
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
    """One picture's shapes: T texts, F fills, S outlines, C icons, I items, D discs, L lines, M a shaded picture (a color per corner),
    E lines that end inside a word, N two or three choices drawn as a list; and U the texts without a translation, G ImGui's errors"""

    def __init__(self, name, lines, layer=""):
        self.name, self.shapes, self.layer = name, collections.defaultdict(list), layer
        self.sweep = (name.split("~") + [""])[1]
        lines = list(lines)
        self.missing, self.errors = [], []
        layers = {}
        for order, line in enumerate(lines):
            p = line.rstrip("\n").split("\t")
            if len(p) > 9 and p[9] != layer:
                layers[p[9]] = True
                continue
            if p[0] == "W":
                self.x, self.y, self.unit = float(p[1]), float(p[2]), float(p[5])
                self.w, self.h = (float(p[3]) - self.x) / self.unit, (float(p[4]) - self.y) / self.unit
                self.still = float(p[6]) < 1 # nothing is scrolled away
                self.exact = self.unit in (1, 2) and self.still # and whole pixels
            elif p[0] == "U":
                self.missing.append(p[1])
            elif p[0] == "G":
                self.errors.append(p[1])
            elif p[0] in "TFSCIEMDLN" and len(p) > 8:
                u, box, clip = self.unit, [float(v) for v in p[1:5]], [float(v) for v in p[7].split(",")]
                at = lambda b: ((b[0] - self.x) / u, (b[1] - self.y) / u, (b[2] - self.x) / u, (b[3] - self.y) / u)
                size = float(p[5]) / (1 if p[0] == "I" else u)
                s = Shape(p[0], order, *at(box), size, p[6], at(clip), p[8], *p[10:11])
                if self.visible(s) and not (layer and s.kind == "F" and area(s) > self.w * self.h - 1): # (what darkens the page under a dialog)
                    self.shapes[p[0]].append(s)
        self.texts = [t for t in self.shapes["T"] if t.text.strip() and alpha(t.color) > 8]
        self.fills = [f for f in self.shapes["F"] if alpha(f.color) > 20]
        self.lines = [s for s in self.shapes["S"] if alpha(s.color) > 20]
        self.icons, self.items = self.shapes["C"], self.shapes["I"]
        self.paint = [s for s in self.shapes["M"] + self.shapes["D"] + self.shapes["L"] if alpha(s.color) > 20]
        self.framed = [s for s in self.lines if abs(s.size - 12) < 0.6 and s.x1 - s.x0 > 200]
        framed = [s for s in self.framed if s.y1 - s.y0 > 40]
        self.cards = sorted((c for c in framed if not any(inside(c, d) and area(d) > area(c) + 1 for d in framed)),
                            key=lambda c: (c.x0, c.y0))
        # a search result's place over its name ("Lighting › Outside"): small words that are a link, exactly as wide
        self.crumbs = [t for t in self.texts if near(t.size, (13,)) and any(inside(t, i) and abs(i.x0 - t.x0) < 1 and abs(i.x1 - t.x1) < 1 for i in self.items)]
        self.controls = self.boxes()
        if layer: # (a tooltip of one line is as high as a button)
            self.controls = [c for c in self.controls if area(c) < max(area(f) for f in self.fills + self.lines) - 1]
        self.dialog = bool(layer) and not layer.startswith(OVER)
        if self.dialog: # (its rows and buttons keep a card's measures)
            self.cards = [max(self.fills + self.lines, key=area)]
        self.popups = [Page(name, lines, l) for l in layers if l] if not layer else [] # what is open over the page, each on its own
        self.ink = next((rgb(t.color) for t in self.texts if t.size > 16.4), None) # the page's title is in the color of every name

    def boxes(self):
        """The buttons and fields: what is filled or outlined and as high as one, but not a part of another (a segment)"""
        found = {}
        for s in self.fills + self.lines:
            if CONTROLS[0] <= s.y1 - s.y0 <= CONTROLS[1] and s.x1 - s.x0 >= 24:
                found.setdefault((round(s.x0), round(s.y0), round(s.x1), round(s.y1)), s)
        ring = lambda s, o: inside(o, s) and s.y1 - s.y0 - (o.y1 - o.y0) > 4 # (around the control in use, or the row it is in)
        found = [s for s in found.values() if not any(ring(s, o) for o in found.values())]
        return [s for s in found if not any(inside(s, o) and area(o) > area(s) + 2 for o in found)]

    def visible(self, s):
        c = s.clip
        return (s.x1 > c[0] + 0.5 and s.x0 < c[2] - 0.5 and s.y1 > c[1] + 0.5 and s.y0 < c[3] - 0.5
                and (self.layer or s.x1 > 0 and s.x0 < self.w and s.y0 < self.h))

    def contents(self, card):
        """What is drawn in a card, but its own surface and what spans it from side to side"""
        width = card.x1 - card.x0
        return [s for s in self.texts + self.icons + self.fills + self.lines
                if s is not card and inside(s, card) and s.x1 - s.x0 < width - 4]


def inside(a, b):
    return a.x0 >= b.x0 - 0.6 and a.x1 <= b.x1 + 0.6 and a.y0 >= b.y0 - 0.6 and a.y1 <= b.y1 + 0.6


def area(s):
    return (s.x1 - s.x0) * (s.y1 - s.y0)


def middle(s):
    return (s.y0 + s.y1) / 2


def is_switch(s):
    return s.kind == "F" and near(s.x1 - s.x0, SWITCH[:1]) and near(s.y1 - s.y0, SWITCH[1:])


def notes(p):
    return [f for f in p.fills if near(f.size, (10,), 0.4) and f.x1 - f.x0 > 200 and not any(inside(f, c) for c in p.cards)]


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
    boxes = [f for f in p.fills if f.x1 - f.x0 > 20 and f.y1 - f.y0 > 7 and alpha(f.color) > 40] + p.controls
    for t in p.texts:
        over = max(t.x1 - t.clip[2], t.clip[0] - t.x0)
        if over > 1:
            yield t, f"{over:.0f} units past the edge that clips it"
        elif p.still and not p.layer and max(t.y1 - t.clip[3], t.clip[1] - t.y0) > 3:
            yield t, f"{max(t.y1 - t.clip[3], t.clip[1] - t.y0):.0f} units of its height are cut"
        elif not p.layer and (t.x0 < 0 or t.x1 > p.w + 0.5):
            yield t, "outside the window"
        else:
            x = (t.x0 + t.x1) / 2
            box = min((f for f in boxes if (f.x0 <= t.x0 < f.x1 or f.x0 <= x < f.x1) and f.y0 <= middle(t) < f.y1), default=None, key=area)
            if not box:
                continue
            if t.x1 > box.x1 - 2 or t.x0 < box.x0 + 2 and box in p.controls:
                yield t, f"{max(t.x1 - box.x1, box.x0 - t.x0) + 2:.0f} units too long for its {box.x1 - box.x0:.0f}-unit box"
            elif t.size > box.y1 - box.y0:
                yield t, f"higher than its {box.y1 - box.y0:.0f}-unit box: a size that is not multiplied by Unit()?"


def text_overlap(p):
    over = lambda a, b: min(a.x1, b.x1) - max(a.x0, b.x0) > 2 and min(a.y1, b.y1) - max(a.y0, b.y0) > 4
    for i, a in enumerate(p.texts):
        for b in p.texts[i + 1:]:
            if over(a, b) and a.text != b.text and max(a.clip[0], b.clip[0]) < min(a.clip[2], b.clip[2]):
                yield a, f'over "{b.text[:40]}"'
        if not p.still:
            continue # (a bar at the page's end covers what scrolls under it)
        for b in p.icons + [f for f in p.fills if f.order > a.order and alpha(f.color) > 100 and f.x1 - f.x0 > 6]:
            if over(a, b):
                yield a, "under a control" if b.kind == "F" else f"over the icon {b.text}"


def word_cut(p):
    for t in p.shapes["E"]:
        yield t, f"at the end of a line of {t.x1 - t.x0:.0f} units"


def in_english(p):
    letters = LETTERS.get(p.sweep)
    for t in p.texts if letters else ():
        said = [w for w in t.text.split() if re.fullmatch(r"\(?[A-Za-z']{3,}[,.;:!?)]*", w)] # (not files, keys, versions or names in capitals)
        if len(said) > 1 and any(w.islower() for w in said) and not re.search(letters, t.text):
            yield t, "in English on a translated page"


def text_size(p):
    top = min((c.y0 for c in p.cards), default=240) # (a page without a card: under four lines of tabs)
    for t in p.texts:
        title = 17 <= t.size <= 23.6 and t.y0 < top # a title too narrow for its longest word is drawn smaller
        if not title and not near(t.size, TEXT_SIZES, 0.75):
            yield t, f"{t.size:.1f} units"


def contrast(p):
    grounds = sorted(p.shapes["F"] + p.shapes["D"] + p.shapes["M"], key=lambda f: f.order)
    for t in p.texts + p.icons:
        x, y = (t.x0 + t.x1) / 2, middle(t)
        under, ground, shades = (0, 0, 0), (0, 0, 0), []
        for f in grounds:
            if f.order < t.order and f.x0 <= x <= f.x1 and f.y0 <= y <= f.y1:
                a = alpha(f.color) / 255
                if not (f.kind == "M" and shades): # (a shaded picture is four colors, one per corner: the worst counts)
                    under, shades = ground, []
                ground = tuple(g + (c - g) * a for g, c in zip(under, rgb(f.color)))
                shades = shades + [ground] if f.kind == "M" else []
        a = alpha(t.color) / 255
        ratio = 99
        for g in shades or [ground]:
            ink = tuple(k + (c - k) * a for k, c in zip(g, rgb(t.color)))
            light, dark = sorted((luminance(ink), luminance(g)), reverse=True)
            ratio = min(ratio, (light + 0.05) / (dark + 0.05))
        least = MIN_CONTRAST if t.kind == "T" else MIN_SEEN
        if ratio < least:
            yield t, f"{ratio:.1f}:1, at least {least}:1"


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
    for s in p.texts + p.icons + p.fills + p.lines + p.paint:
        if not s.player and not any(max(abs(a - b) for a, b in zip(rgb(s.color), t)) <= 1 for t in tokens):
            yield s, {"D": "dot ", "L": "stroke "}.get(s.kind, "") + "#%02X%02X%02X" % rgb(s.color) # (an accepted swatch does not cover them)


def card_padding(p):
    for card in p.cards:
        inner = [s for s in p.contents(card) if not hairline(s)]
        if not inner or card.y1 > p.h - 1 and not p.layer:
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
            elif not tile and side in ("top", "bottom") and d > PAD + room(next(b for b in bands(inner) if s in b[2])) + 4.6:
                yield s, f"{d:.0f} units from the card's {side}"


def page_marks(p):
    top = min((c.y0 for c in p.cards), default=0)
    return [f for f in p.fills if near(f.x1 - f.x0, (44,)) and near(f.y1 - f.y0, (44,)) and f.y1 < top]


def card_gap(p):
    boxes = p.cards + notes(p)
    top = min((c.y0 for c in p.cards), default=0)
    title = page_marks(p)
    for b in boxes:
        over = [s for s in p.texts + p.icons + p.fills + p.lines if s.y0 < b.y0 - 1 and not inside(b, s) and min(s.x1, b.x1) - max(s.x0, b.x0) > 4]
        a = max(over, key=lambda s: s.y1, default=None)
        over = [s for s in boxes + title if a and abs(s.y1 - a.y1) < 1]
        if over and not near(b.y0 - a.y1, (12, PAD)):
            yield b, f"{b.y0 - a.y1:.0f} units under the " + ("card" if over[0] in p.cards else "title" if over[0] in title else "note")
        elif a and b.y0 - a.y1 < 11.4:
            yield b, f"{b.y0 - a.y1:.0f} units under what is over it"
    loose = [s for s in p.texts + p.fills if s.y0 > top and s.x0 > min((c.x0 for c in p.cards), default=0) - 1 and not any(inside(s, c) for c in p.framed)]
    for t in [t for t in loose if t.kind == "T" and near(t.size, (17,), 0.4)]: # (a heading over cards)
        over = [c.y1 for c in p.framed if c.y1 <= t.y0]
        under = [c.y0 for c in p.framed if c.y0 >= t.y1]
        if over and t.y0 - max(over) > 34.6 or under and min(under) - t.y1 > 28:
            yield t, f"a heading {t.y0 - max(over, default=t.y0):.0f} units under a card and {min(under, default=t.y1) - t.y1:.0f} over the next"
    for s in loose:
        if hairline(s) and s.x1 - s.x0 > 200 and any(c.y0 > s.y0 for c in p.framed) and not any(t.kind == "T" and t.y0 < s.y0 < t.y1 for t in loose):
            yield s, "a line between cards"
    for a in p.cards:
        for b in p.cards:
            if b.x0 > a.x1 - 4 and min(a.y1, b.y1) - max(a.y0, b.y0) > 4 and b.x0 - a.x1 < 60:
                if not near(b.x0 - a.x1, (12, PAD), 1.1):
                    yield b, f"{b.x0 - a.x1:.0f} units beside another card"
                if max(abs(a.y0 - b.y0), abs(a.y1 - b.y1)) > 1:
                    yield b, "not level with the card beside it"


def card_shape(p):
    left, right = min((c.x0 for c in p.cards), default=0), max((c.x1 for c in p.cards), default=0)
    if p.cards and p.w - right > p.w / 5:
        yield p.cards[0], f"ends {p.w - right:.0f} units before the window"
    for c in p.framed + notes(p):
        if any(c is not d and inside(c, d) and area(d) > area(c) + 1 for d in p.framed):
            yield c, "inside another card"
        elif not any(s.kind == "T" for s in p.contents(c)) and c.y1 < p.h - 1:
            yield c, "nothing in it"
        elif p.cards and max(right - c.x1, c.x0 - left) > 1 and not any(d is not c and (min(c.y1, d.y1) - max(c.y0, d.y0) > 4 or abs(d.x0 - c.x0) + abs(d.x1 - c.x1) < 2) for d in p.cards):
            yield c, f"ends {right - c.x1:.0f} units before the others" if right - c.x1 > 1 else f"starts {c.x0 - left:.0f} units after the others"
    for card, lines in rows(p):
        for line in [line for _, _, line in lines if Row(p, card, [0, 0, line]).header][1:]:
            yield min(line, key=lambda s: s.x0), "a second header in one card"
    top = min((c.y0 for c in p.cards), default=0)
    for s in p.fills + p.lines:
        width, height = s.x1 - s.x0, s.y1 - s.y0
        if s.y0 <= top or any(inside(s, c) for c in p.cards):
            continue
        if s.kind == "F" and (is_switch(s) or near(height, (4,)) and width > 60) or s in p.controls and width >= 130 and any(
                i.text.startswith("chevron") and inside(i, s) and s.x1 - i.x1 < 14 for i in p.icons):
            yield s, f"a {'field' if s in p.controls else 'setting'} outside a card"
        elif s.kind == "S" and width > 200 and height > 60:
            yield s, f"a surface with corners of {s.size:.0f} units: not a card"


def main_button(p):
    shaded = {} # (a gradient button: its fill, then its two colors in the same place)
    for a, b in zip(p.fills, p.fills[1:]):
        if a.size > 0 and b.size == 0 and a.y1 - a.y0 >= CONTROLS[0] and (a.x0, a.y0, a.x1, a.y1) == (b.x0, b.y0, b.x1, b.y1):
            shaded[a.x0, a.y0] = a
    for s in list(shaded.values())[1:]:
        yield s, "the second one"
    for s in shaded.values():
        if any(0 <= c.x0 - s.x1 < 2 * PAD and abs(middle(c) - middle(s)) < 4 for c in p.controls):
            yield s, "not the last of its buttons"
        elif p.dialog and not near(p.cards[0].x1 - s.x1, (PAD,), 1.1):
            yield s, f"{p.cards[0].x1 - s.x1:.0f} units from the dialog's right side"
        elif p.dialog:
            over = max((t.y1 for t in p.texts if t.y1 <= s.y0 and not any(inside(t, c) for c in p.controls)), default=0) # (its buttons may be one over the other)
            if s.y0 - over < PAD - 0.6 and not any(hairline(f) and over <= f.y0 <= s.y0 for f in p.fills):
                yield s, f"{s.y0 - over:.0f} units under the dialog's words, without a line"


def rows(p):
    for card in p.cards:
        yield card, bands([s for s in p.contents(card) if not hairline(s)])


def hairline(s):
    return s.kind in "FL" and s.y1 - s.y0 < 1.6 and s.x1 - s.x0 > 60


def room(band):
    """What a low band leaves free of its row, over and under it"""
    return max(0, (ROW - band[1] + band[0]) / 2)


class Row:
    """A band of a card with its icon in the icon column and its words in theirs"""

    def __init__(self, p, card, band):
        line = band[2]
        self.band, self.icon = band, next((s for s in line if s.kind == "C" and s.x0 - card.x0 < WORDS - 2), None)
        texts = sorted((s for s in line if s.kind == "T" and s not in p.crumbs and near(s.x0 - card.x0, (WORDS,), 1.1)), key=lambda s: s.y0)
        self.words = texts
        self.header = any(s.kind == "F" and near(s.x0 - card.x0, (PAD,)) and near(s.x1 - s.x0, (36,)) for s in line)
        named = bool(texts) and rgb(texts[0].color) == p.ink
        self.kind = "header" if self.header else "row" if named and self.icon else "label" if named and len(line) == 1 else "other"


def words_column(p):
    top, left = min((c.y0 for c in p.cards), default=0), min((c.x0 for c in p.cards), default=0)
    for t in p.texts:
        if top < t.y0 and t.x0 > left - 1 and any(c.y0 >= t.y1 for c in p.cards) and not any(inside(t, b) for b in p.framed + notes(p) + p.controls) and not near(t.x0 - left, (WORDS,)):
            yield t, "loose between cards, not a heading over the words of their rows"
    for card, lines in rows(p):
        for _, _, line in lines:
            texts = [s for s in line if s.kind == "T"]
            if texts:
                first = min(texts, key=lambda s: s.x0)
                left = min([first.x0] + [b.x0 for b in line if b.kind in "FS" and inside(first, b)] # (a button's own edge)
                           + [b.x0 for b in line if b in p.controls and b.x0 > card.x0 + WORDS - 2 and not (near(b.x1 - b.x0, (36,)) and near(b.y1 - b.y0, (36,)))]) - card.x0
                if not near(left, (WORDS,)):
                    yield first, f"{left:.0f} units from the card's side"


def icon_column(p):
    for card, lines in rows(p):
        for _, _, line in lines:
            for s in line:
                middle = (s.x0 + s.x1) / 2 - card.x0
                if s.kind == "C" and s.x0 - card.x0 < WORDS - 2 and not near(middle, (ICON_CENTRE,)):
                    yield s, f"centred {middle:.0f} units from the card's side"


def row_icon(p):
    if p.layer: # (a menu's actions)
        names = [t for t in p.texts if near(t.size, (15,), 0.75) and not any(abs(t.y0 - o.y1) < 2 and abs(t.x0 - o.x0) < 1 for o in p.texts)] # (not a name's second line)
        marks = {t: next((i.text for i in p.icons if near(i.size, (16,), 0.3) and 0 < t.x0 - i.x1 < 12 and abs(middle(i) - middle(t)) < 4), None) for t in names}
        for t in names if sum(m is not None for m in marks.values()) > 1 else (): # (two actions of one kind may share theirs)
            if not marks[t]:
                yield t, "has no icon"
        return
    for card, lines in rows(p):
        if any(inside(c, card) for c in p.crumbs):
            continue # (the search's results are rows of many cards)
        seen, bare, icons = {}, [], 0
        for _, _, line in lines:
            head = Row(p, card, [0, 0, line])
            if head.header and head.icon and head.words:
                seen[head.icon.text, None] = head.words[0]
            row = next((t for t in sorted(line, key=lambda s: s.x0) if t.kind == "T" and near(t.x0 - card.x0, (WORDS,)) and near(t.size, (15,), 0.75)), None)
            icon = next((c for c in line if c.kind == "C" and near((c.x0 + c.x1) / 2 - card.x0, (ICON_CENTRE,)) and near(c.size, (18,), 0.3)), None)
            if row and icon:
                icons += 1
                other = seen.get((icon.text, None)) or seen.setdefault((icon.text, icon.color), row) # (icons of one drawing and different hues tell their rows apart)
                if other.text != row.text and icon.text != "grip-vertical": # (the handle of a list's rows)
                    yield row, f'has the icon of "{other.text[:40]}", {icon.text}'
            elif row and any(s.kind in "FS" and s.x0 - card.x0 > 200 for s in line) and not any(s.kind == "C" and s.x0 - card.x0 < WORDS - 2 for s in line):
                bare.append(row)
        for row in bare if icons else ():
            yield row, "has no icon"


def same_id(p):
    first = {}
    for i in p.items:
        other = first.setdefault(i.color, i)
        if abs(other.x0 - i.x0) > 1 or abs(other.y0 - i.y0) > 1:
            yield i, f"at {i.x0:.0f}, {i.y0:.0f} and {other.x0:.0f}, {other.y0:.0f}"


def changed(p):
    if p.sweep == "fresh":
        for o in p.shapes["D"]:
            card = next((c for c in p.cards if inside(o, c)), None)
            if card and near(o.size, (3,), 0.1) and o.color[2:] == DOT:
                yield min((t for t in p.texts if inside(t, card) and t.x1 < o.x0 + 1 and t.y0 < (o.y0 + o.y1) / 2 < t.y1), default=o, key=lambda t: t.x0), "marked as changed"


def right_edge(p):
    for card, lines in rows(p):
        for _, _, line in lines:
            last = max(line, key=lambda s: s.x1)
            d = card.x1 - last.x1
            after = any(s.kind == "T" and -2 < last.x0 - s.x1 < 12 for s in line) # (a link's arrow stands beside its words, and words go on in another color)
            said = Row(p, card, [0, 0, line]).words
            if (last in p.controls or is_switch(last)) and said and said[0].y0 < middle(last) < said[-1].y1 and not near(d, (PAD,)): # (under its words it may end anywhere)
                yield last, f"{d:.0f} units from the card's right side"
            elif last.kind != "T" and d < min(60, (card.x1 - card.x0) / 10) and not near(d, (PAD, RIGHT_EDGES.get(round(last.size), PAD) if last.kind == "C" else PAD)) and not (last.kind == "C" and after):
                yield last, f"{d:.0f} units from the card's right side"
            elif last.kind == "T" and not after and last.x0 > (card.x0 + card.x1) / 2 and near(last.size, (13, 15)) and not near(d, (PAD,), 1.1) and said:
                yield last, f"a value {d:.0f} units from the card's right side"
    for s in p.fills + p.lines + p.icons:
        over = max(s.x1 - s.clip[2], s.clip[0] - s.x0)
        if over > 1.5 and s.x1 - s.x0 > 14 and s.y1 - s.y0 > 7:
            yield s, f"{over:.0f} units of it are cut"


def row_gap(p):
    for card, lines in rows(p):
        if lines and Row(p, card, lines[-1]).kind == "label" and card.y1 < p.h - 1:
            yield lines[-1][2][0], f'nothing under "{words(lines[-1][2])}"'
        for a, b, c in zip(lines, lines[1:], lines[2:] + [None]):
            gap, first = b[0] - a[1], min(b[2], key=lambda s: s.x0)
            pair = Row(p, card, a).kind, Row(p, card, b).kind
            want = {("row", "row"): PAD, ("label", "row"): 12, ("row", "label"): 2 * PAD}.get(pair)
            if pair[0] == "header" and pair[1] in ("row", "label") and not any(s.y1 - s.y0 < 1.6 and a[1] <= s.y0 <= b[0] for s in p.fills + p.lines + p.paint):
                yield first, f'no line under the header "{words(a[2])}"'
            if pair == ("label", "label") and c and Row(p, card, c).kind == "row":
                yield first, f'nothing under "{words(a[2])}"'
            lines_between = [f.y0 for f in p.fills if hairline(f) and inside(f, card) and a[1] <= f.y0 <= b[0]]
            free = (0, room(a), room(b), room(a) + room(b)) # (a name alone has room around it, or not)
            if pair == ("row", "row") and lines_between and near(lines_between[0] - a[1], (gap / 2,), 1.6):
                want, free = 24, free + (9,) # (a list, or one part of a card after another: the hairline is in the middle)
            if len(lines_between) > 1:
                yield first, f'two lines under "{words(a[2])}"'
            elif want is None and lines_between and words(a[2]) and words(b[2]) and not any(s.clip[3] < lines_between[0] for s in a[2]): # (not under a list that scrolls)
                far = max(lines_between[0] - a[1] - room(a), b[0] - lines_between[0] - 1 - room(b))
                if far > PAD + 4.6:
                    yield first, f'{far:.0f} units from the line between "{words(a[2])}" and "{words(b[2])}"'
            elif want is None:
                if not p.layer and not lines_between and card.x1 - card.x0 >= WIDE_CARD and words(a[2]) and words(b[2]) and (12.6 < gap and not any(near(gap - f, ROW_GAPS) for f in free)
                        or gap < 11 and pair[0] == "row" and not any(c.y0 < b[1] and c.y1 > b[0] and inside(c, card) for c in p.controls)): # (a button may stand 8 under its row)
                    yield first, f'{gap:.0f} units between "{words(a[2])}" and "{words(b[2])}"'
            elif not near(gap - want, free, 2.1):
                yield first, f'{gap:.0f} units between "{words(a[2])}" and "{words(b[2])}", {want:.0f} is the scale'


def row_shape(p):
    for card, lines in rows(p):
        for band in lines:
            r = Row(p, card, band)
            if not r.words or not r.icon:
                continue
            name, *line = r.words
            if r.kind == "other" and near(r.icon.size, (18,)):
                yield name, "a name in another color than the other rows'"
            if r.kind not in ("row", "header"):
                continue
            if not near(name.size, (15, 17) if r.header else (15,)):
                yield name, f"a name of {name.size:.0f} units"
            if not near(r.icon.size, (18,)):
                yield r.icon, f"an icon of {r.icon.size:.0f} units"
            line = [t for t in line if (round(t.size), t.color) != (round(name.size), name.color)] # (a long name takes two lines)
            if len(line) > 4 and card.x1 - card.x0 >= WIDE_CARD:
                yield name, f"{len(line)} lines of description"
            for t in line[:1]:
                if not near(t.size, (13,)) or rgb(t.color) == p.ink:
                    yield t, "a description as strong as its name"
            if r.header and near(r.icon.y0 - 9, (name.y0,), 1.6):
                continue # (words higher than the tile: they start together)
            centres = [(name.y0 + t.y1) / 2 for t in r.words] # (a value or an action may stand under the name and its description)
            if len(r.words) > 1 and near(r.words[1].size, (13,)):
                centres = centres[1:]
            beside = lambda s: s.x0 > name.x0 + 8 and s.y0 < r.words[-1].y1 - 1 and s.y1 > name.y0 + 1
            values = [s for s in band[2] if s.kind in "TC" and s not in p.crumbs and beside(s) and not any(inside(s, c) for c in p.controls)]
            for s in [r.icon] + [s for s in band[2] if is_switch(s)] + [c for c in p.controls if inside(c, card) and beside(c)] + values:
                level = centres + [middle(t) for t in r.words] if s in values else centres # (words may go on in another color)
                if not near(middle(s), level, 1.6):
                    yield s, f"{min(abs(middle(s) - c) for c in level):.0f} units off the middle of its row"
            free = min([s.x0 for s in band[2] if s.x0 >= name.x1] + [card.x1 - PAD]) - name.x1
            if name.text.endswith("\u2026") and free > 40:
                yield name, f"cut short with {free:.0f} units free beside it"


def control(p):
    boxes = p.controls + [f for f in p.fills if CONTROLS[1] < f.y1 - f.y0 <= 41 and f.size > 0 and f.x1 - f.x0 > 60]
    for c in boxes:
        height, width = c.y1 - c.y0, c.x1 - c.x0
        if c in p.controls and height < 37 and 0 < c.size < height / 2 - 0.6 and not 7 <= c.size <= 8.1:
            yield c, f"corners of {c.size:.0f} units"
        texts = [t for t in p.texts if c.x0 <= (t.x0 + t.x1) / 2 <= c.x1 and c.y0 <= middle(t) <= c.y1]
        framed = any(inside(c, card) for card in p.cards)
        if texts and framed and not p.layer and c in p.controls and not near(height, (30,)):
            yield c, f"{height:.0f} units high, 30 in a card"
        for t in texts:
            if abs(middle(t) - middle(c)) > 2.6:
                yield t, f"{abs(middle(t) - middle(c)):.0f} units off the middle of its button"
            if min(t.x0 - c.x0, c.x1 - t.x1) < 7:
                yield t, f"{min(t.x0 - c.x0, c.x1 - t.x1):.0f} units from the side of its box"
        within = texts + [i for i in p.icons if inside(i, c)]
        if len(texts) == 1 and c in p.controls and not p.layer and width > COLUMN + 1:
            before, after = min(s.x0 for s in within) - c.x0, c.x1 - max(s.x1 for s in within)
            if before > 40 and near(before, (after,), 4):
                yield c, f"a button of {width:.0f} units: as wide as its words is enough"
        for i in p.icons:
            if texts and inside(i, c) and i.size > (16.5 if framed else 18.5):
                yield i, f"an icon of {i.size:.0f} units in a button"
        for o in p.controls:
            if o is not c and c in p.controls and o.x0 >= c.x1 and o.x0 - c.x1 < 14 and min(c.y1, o.y1) - max(c.y0, o.y0) > 4:
                if abs((o.y1 - o.y0) - height) > 2.6 or abs(middle(o) - middle(c)) > 1.6:
                    yield o, f"{o.y1 - o.y0:.0f} units high beside one of {height:.0f}"
    for card in p.cards:
        fields = [c for c in p.controls if inside(c, card) and c.x1 - c.x0 >= 130 and c.x0 - card.x0 > PAD + 2 and (
            sum(inside(t, c) for t in p.texts) > 1 or any(i.text.startswith("chevron") and inside(i, c) and c.x1 - i.x1 < 14 for i in p.icons))]
        for c in fields:
            if abs(c.x0 - min(f.x0 for f in fields)) > 1.6:
                yield c, "does not start where the card's other fields do"
    if p.sweep in ("dark", "light", "states", "states-light"): # (in English; a longer language may need the list)
        for s in p.shapes["N"]:
            if any(inside(s, card) and card.x1 - card.x0 > 600 for card in p.cards): # (as at the default size)
                yield s, "two or three choices drawn as a list: shorter ones stay in sight"
    for s in p.fills:
        height, width = s.y1 - s.y0, s.x1 - s.x0
        if 14 <= height <= 30 and 28 <= width <= 64 and s.size >= height / 2 - 0.6 and not is_switch(s) and not any(
                inside(t, s) or s.x0 < (t.x0 + t.x1) / 2 < s.x1 and s.y0 < middle(t) < s.y1 for t in p.texts):
            yield s, f"a switch of {width:.0f} x {height:.0f} units"


def crowded(p):
    switches = [f for f in p.fills if is_switch(f)]
    for c in p.controls + switches:
        for o in p.texts + p.controls + switches if c in p.controls else switches:
            across, down = max(c.x0, o.x0) - min(c.x1, o.x1), max(c.y0, o.y0) - min(c.y1, o.y1)
            gap = across if down < -4 else down if across < -4 else 99
            if o is not c and -1 < gap < NEIGHBOUR - 0.6:
                yield c, f"{gap:.0f} units from " + (f'"{o.text[:40]}"' if o.kind == "T" else "another control")
            elif o.kind != "T" and max(across, down) <= -1 and not inside(o, c) and not inside(c, o):
                yield c, "over another control"


def blurry(p):
    for s in p.fills + p.lines:
        if s.x1 - s.x0 > 6 and s.y1 - s.y0 > 6:
            at = (s.x0 * p.unit + p.x, s.y0 * p.unit + p.y, s.x1 * p.unit + p.x, s.y1 * p.unit + p.y) # in pixels
            if any(abs(v - round(v)) > 0.12 for v in at):
                yield s, f"at {at[0]:.2f}, {at[1]:.2f}"


def small_target(p):
    for i in p.items:
        height, width = i.y1 - i.y0, i.x1 - i.x0
        if height < MIN_TARGET - 0.6 and not (abs(width - 32) < 1 and abs(height - 18) < 1) and (p.layer and not p.dialog or "##Card" in i.text):
            yield i, f"{width:.0f} x {height:.0f} units"


def page_title(p):
    if p.dialog:
        first = next((line for _, lines in rows(p) for _, _, line in lines), None)
        if first and not Row(p, p.cards[0], [0, 0, first]).header:
            yield min(first, key=lambda s: s.x0), "a dialog without a header"
        return
    left = min((c.x0 for c in p.cards), default=None)
    if left is None:
        return
    top = min(c.y0 for c in p.cards)
    titles = [t for t in p.texts if 17 <= t.size <= 23.6 and near(t.x0 - left, (WORDS,), 1.1) and t.y0 < top]
    if not titles:
        yield p.cards[0], "no title over the first card"
    for mark in page_marks(p):
        for c in p.controls:
            if min(c.x1, p.w) - max(c.x0, mark.x0) > 4 and -4 < mark.y0 - c.y1 < PAD:
                yield c, "a control on top of the title"
    big = [t for t in titles if t.size > 18] # (a gallery's heading is a card title's size)
    for a, b in zip(big, big[1:]):
        if b.y0 - a.y1 > 6:
            yield b, "a second title"
    if big and p.h >= LOW_WINDOW and not any(near(t.size, (15,), 0.75) and near(t.x0 - left, (WORDS,), 1.1) and -2 < t.y0 - big[-1].y1 < 8 for t in p.texts):
        yield big[-1], "no line under it that says what the page is for"
    for t in p.texts:
        if t.y0 > top and t.size > 16.4 and any(t.text == o.text for o in titles):
            yield t, "the page's title again"
        elif t.y0 > top and near(t.size, (22.5,)):
            yield t, "a page title's size in a card"


def popup(p):
    """A tooltip, a menu, a list, the notice of a change or a dialog: inside the menu's window, its words off its own edge"""
    ground = max(p.fills + p.lines, key=area, default=None)
    if ground and p.layer != "##ApexCaptureNote": # (over the game, not in the menu)
        over = max(ground.x1 - p.w, -ground.x0, *(() if p.dialog else (ground.y1 - p.h, -ground.y0))) # (a dialog may be higher than a low menu)
        if p.dialog and (ground.y1 - ground.y0) * p.unit > SCREEN:
            yield ground, f"{(ground.y1 - ground.y0) * p.unit:.0f} pixels high: a long body scrolls in a list of its own"
        if over > 1:
            yield ground, f"{over:.0f} units of it are out of the window"
        lines = sorted((s for s in p.fills + p.lines if hairline(s)), key=middle) if p.layer.startswith("##Popup") else []
        for a, b in zip(lines, [s.y0 for s in lines[1:]] + [ground.y1]):
            if not any(a.y0 < t.y0 < b for t in p.texts):
                yield a, "a line with nothing under it"
        for t in p.texts:
            near_side = min(t.x0 - ground.x0, ground.x1 - t.x1, t.y0 - ground.y0, ground.y1 - t.y1)
            if near_side < 6 and t.clip[1] <= t.y0 and t.y1 <= t.clip[3]: # (a list that scrolls cuts its last line)
                yield t, f"{near_side:.0f} units from the popup's side"


def check(page, tokens):
    """Every finding on a page, and on what is open over it"""
    out = findings(page, tokens)
    for p in page.popups:
        out += findings(p, tokens)
    return out


def findings(page, tokens):
    rules = {"text-cut": text_cut, "text-overlap": text_overlap, "word-cut": word_cut, "text-size": text_size, "contrast": contrast,
             "color": lambda p: color(p, tokens), "same-id": same_id, "untranslated": in_english, "changed": changed}
    if page.sweep.startswith("states") and not page.layer:
        del rules["color"] # (under the pointer a button is between two tokens)
    if page.layer:
        rules.update({"icon-size": icon_size, "corner": corner, "popup": popup, "small-target": small_target})
        if page.dialog: # (the lines of a list or a menu are not buttons)
            rules.update({"control": control, "crowded": crowded})
        if page.dialog and page.exact:
            rules.update({"card-padding": card_padding, "row-shape": row_shape, "row-gap": row_gap, "main-button": main_button, "page-title": page_title})
        elif page.layer.startswith("##Popup"):
            rules["row-icon"] = row_icon
    elif page.exact:
        rules.update({"icon-size": icon_size, "corner": corner, "card-padding": card_padding, "card-gap": card_gap,
                      "words-column": words_column, "row-shape": row_shape, "row-icon": row_icon, "control": control, "crowded": crowded, "main-button": main_button,
                      "card-shape": card_shape, "icon-column": icon_column, "right-edge": right_edge,
                      "row-gap": row_gap, "blurry": blurry, "small-target": small_target, "page-title": page_title})
    out = []
    for rule, run in rules.items():
        for s, detail in run(page):
            out.append(Finding(rule, page.name, re.sub(r"#\d+$", "", s.text), s.x0, s.y0, s.x1, s.y1, detail))
    if page.layer:
        return out
    out += [Finding("untranslated", page.name, t, 0, 0, 0, 0, "") for t in page.missing]
    out += [Finding("imgui-error", page.name, t, 0, 0, 0, 0, "") for t in page.errors]
    return out
