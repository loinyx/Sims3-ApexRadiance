#!/usr/bin/env python3
"""Draws the real menu outside the game and checks its design (README.md). From any folder, on Linux:

    python3 tools/menu_check/run.py                     every page, width, theme and language, as CI runs it
    python3 tools/menu_check/run.py --page shadows      one page (or several: a,b), while working on it
    python3 tools/menu_check/run.py --script file.txt   what a script opens: clicks, expectations, pictures
    python3 tools/menu_check/run.py --self-test         every rule finds its own mistake, and the model page has none

Pictures and the report (index.html) go to outputs/menu_check/report. Exits with 1 on a finding not in accepted.txt.
"""
import argparse
import concurrent.futures as futures
import fnmatch
import html
import os
import pathlib
import queue
import re
import shutil
import subprocess
import sys
import time

import rules

HERE = pathlib.Path(__file__).resolve().parent
REPO = HERE.parents[1]
OUT = REPO / "outputs/menu_check"
DEPS, OBJ, REPORT = OUT / "deps", OUT / "obj", OUT / "report"
TARGET = "i686-w64-mingw32"
JOBS = os.cpu_count() or 4

# The versions of vcpkg.json's baseline; only sources and headers are used
LIBRARIES = {
    "imgui": ("https://github.com/ocornut/imgui.git", "8936b58fe26e8c3da834b8f60b06511d537b4c63"),              # 1.92.8
    "tomlplusplus": ("https://github.com/marzer/tomlplusplus.git", "30172438cee64926dc41fdd9c11fb3ba5b2ba9de"), # 3.4.0
    "detours": ("https://github.com/microsoft/Detours.git", "e4bfd6b03e50de46b47abfbd1e46b384f0c5f833"),        # 4.0.1
}
FLAGS = ["--target=" + TARGET, "-std=c++20", "-O1", "-w", "-fms-extensions", "-fno-ms-compatibility", "-fasm-blocks", "-fdeclspec",
         "-fno-char8_t", "-femulated-tls", "-msse4.2", "-mxsave", "-mfpmath=sse", "-mstackrealign", "-DNOMINMAX", "-DWIN32", "-D_WINDOWS", "-DNDEBUG",
         "-DUNICODE", "-D_UNICODE", "-D_WIN32_WINNT=0x0A00", "-I" + str(OUT / "include"), "-I" + str(REPO)]
FLAGS += ["-I" + str(REPO / d) for d in ("framework", "features", "patches", "shaders", "ui", "tools/atmosphere_snapshot")]
FLAGS += ["-I" + str(DEPS / d) for d in ("imgui", "tomlplusplus/include", "detours/src")]
LIBS = ("d3d9 ole32 oleaut32 uuid shell32 shlwapi psapi gdi32 user32 advapi32 version winmm ws2_32 wininet winhttp urlmon bcrypt crypt32 "
        "imm32 dwmapi dxgi dbghelp windowscodecs comdlg32 propsys ntdll rpcrt4").split()
# Sources of the mod the check does without: answered by stubs.cpp, drawn from another file, or built by MSVC alone (none
# draws a page). A new source that clang cannot build stops the run: make it build, or add it here when it draws nothing.
WITHOUT = {"apex_gui.cpp", "dllmain.cpp", "framework/overlay.cpp", "ui/logo.cpp", "features/video_mp4.cpp"}
# Fonts in the places of Windows' own, which cannot be shared: of about the same widths, and every script the menu speaks
FONTS = {
    "segoeui.ttf": "truetype/open-sans/OpenSans-Regular.ttf",
    "seguisb.ttf": "truetype/open-sans/OpenSans-Semibold.ttf",
    "LeelawUI.ttf": "opentype/tlwg/Loma.otf",
    **dict.fromkeys(("YuGothM.ttc", "malgun.ttf", "msyh.ttc", "msjh.ttc"), "opentype/noto/NotoSansCJK-Regular.ttc"),
}
HEADERS = ("Psapi.h", "Shellapi.h", "ShlObj.h", "Shlwapi.h", "TlHelp32.h", "Windows.h", "Winternl.h") # MinGW's are lower case


class Failed(Exception):
    pass


def write_new(path, text):
    """Writes a generated file only when it changes, so what was built from it stays current"""
    if not path.exists() or path.read_text(encoding="utf-8") != text:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
    return path


def run(command, **options):
    return subprocess.run([str(c) for c in command], capture_output=True, text=True, errors="replace", **options)


# ---- build ----

def fetch(name, url, commit):
    folder = DEPS / name
    if (folder / ".git/HEAD").exists() and run(["git", "-C", folder, "rev-parse", "HEAD"]).stdout.strip() == commit:
        return
    shutil.rmtree(folder, ignore_errors=True)
    folder.mkdir(parents=True)
    for step in (["init", "-q"], ["fetch", "-q", "--depth", "1", url, commit], ["checkout", "-q", "FETCH_HEAD"]):
        done = run(["git", "-C", folder, *step])
        if done.returncode:
            raise Failed(f"{name}: {done.stderr.strip()}")


def newest(depfile):
    """The newest file an object was built from (its .d file)"""
    names = re.sub(r"\\\n", " ", depfile.read_text()).split(": ", 1)[1]
    return max((os.path.getmtime(n) if os.path.exists(n) else float("inf")) for n in re.split(r"(?<!\\)\s+", names.strip()))


def compile_one(source, target, extra=()):
    started = time.time()
    if target.exists() and target.with_suffix(".d").exists() and newest(target.with_suffix(".d")) < target.stat().st_mtime:
        return None
    language = [] if source.suffix != ".c" else ["-x", "c"]
    flags = [f for f in FLAGS if source.suffix != ".c" or not f.startswith("-std")]
    done = run(["clang" if language else "clang++", *flags, *extra, *language, "-MMD", "-c", source, "-o", target])
    if done.returncode:
        return f"{source}\n" + "\n".join([l for l in done.stderr.splitlines() if "error:" in l][:6])
    os.utime(target, (started, started)) # (a source edited while it compiled is newer than this)
    return None


def sources():
    project = next(REPO.glob("*.vcxproj")).read_text(encoding="utf-8-sig")
    names = [n.replace("\\", "/") for n in re.findall(r'<ClCompile Include="([^"]+)"', project)]
    return [REPO / n for n in names if n not in WITHOUT]


def guarded_memory():
    """framework/memory_patch.cpp reads the game's memory under a structured exception; here a bad address is asked first"""
    text = (REPO / "framework/memory_patch.cpp").read_text(encoding="utf-8")
    old = "if (address < 0x10000 || !out) return false;"
    if text.count(old) != 1:
        raise Failed("framework/memory_patch.cpp changed: update guarded_memory() in run.py")
    return write_new(OUT / "memory_patch.cpp", text.replace(old, "if (address < 0x10000 || !out || IsBadReadPtr((void*)address, count)) return false;"))


def build():
    OBJ.mkdir(parents=True, exist_ok=True)
    with futures.ThreadPoolExecutor(3) as pool:
        list(pool.map(lambda item: fetch(item[0], *item[1]), LIBRARIES.items()))
    for header in HEADERS:
        write_new(OUT / "include" / header, f"#include <{header.lower()}>\n")
    write_new(OUT / "include/detours/detours.h", "#include <detours.h>\n")

    prelude, flags = OBJ / "prelude.pch", write_new(OUT / "flags.txt", " ".join(FLAGS)) # (written before the first one is built, or the second run builds all again)
    if not prelude.exists() or prelude.stat().st_mtime < max((HERE / "prelude.h").stat().st_mtime, flags.stat().st_mtime):
        done = run(["clang++", *FLAGS, "-x", "c++-header", HERE / "prelude.h", "-o", prelude])
        if done.returncode:
            raise Failed(done.stderr[:2000])
        for old in OBJ.glob("*.o"):
            old.unlink()

    replaced = {REPO / "framework/memory_patch.cpp": guarded_memory()}
    units = [HERE / "stubs.cpp", HERE / "driver.cpp", HERE / "model.cpp", REPO / "tools/atmosphere_snapshot/fixture.cpp"] + sources()
    units += [DEPS / "imgui" / f for f in ("imgui.cpp", "imgui_draw.cpp", "imgui_widgets.cpp", "imgui_tables.cpp")]
    objects = [OBJ / (str(u.relative_to(REPO)).replace("/", "_") + ".o") for u in units]
    began = time.time()
    with futures.ThreadPoolExecutor(JOBS) as pool:
        work = [pool.submit(compile_one, replaced.get(u, u), o, () if u.suffix == ".c" else ("-include-pch", prelude)) for u, o in zip(units, objects)]
        problems = []
        for number, one in enumerate(futures.as_completed(work), 1):
            problems += [one.result()] if one.result() else []
            if number % 40 == 0 and time.time() - began > 5:
                print(f"compiled {number} of {len(work)}", flush=True)
    if problems:
        raise Failed("clang could not build (see WITHOUT in run.py):\n" + "\n".join(problems))

    wraps = [f"-Wl,--wrap={s}" for s in re.findall(r'WRAP(?:_FREE)?\([\w:* ]+, \w+, "(\w+)"', (HERE / "driver.cpp").read_text())]
    exe, linked = OUT / "menu.exe", write_new(OUT / "linked.txt", "\n".join([*wraps, *map(str, objects)]))
    if exe.exists() and exe.stat().st_mtime > max(f.stat().st_mtime for f in (*objects, linked)):
        return exe
    # (stubs.o comes first: its definitions are the ones used)
    link = lambda out, extra: run([TARGET + "-g++-posix", "-static", "-Wl,--allow-multiple-definition", "-Wl,--no-demangle", "-Wl,--stack,8388608",
                                   *wraps, "-o", out, *objects, *extra, *("-l" + l for l in LIBS)])
    first = link(exe, [])
    missing = sorted(set(re.findall(r"undefined reference to `([^']+)'", first.stderr)))
    if first.returncode and not missing:
        raise Failed("\n".join(first.stderr.splitlines()[-20:]))
    if missing: # what only the game or Windows has: a function that says its name and returns 0
        code = ".text\n" + "".join(f'.globl "{s}"\n"{s}":\n pushl $L{i}\n call _menu_check_stub\n addl $4, %esp\n xorl %eax, %eax\n ret\n' for i, s in enumerate(missing))
        code += ".data\n" + "".join(f'L{i}: .asciz "{s}"\n' for i, s in enumerate(missing))
        (OUT / "missing.s").write_text(code)
        for done in (run(["clang", "--target=" + TARGET, "-c", OUT / "missing.s", "-o", OUT / "missing.o"]), link(exe, [OUT / "missing.o"])):
            if done.returncode:
                raise Failed("\n".join([l for l in done.stderr.splitlines() if "undefined" in l or "error" in l][:20]) or done.stderr[-2000:])
    return exe


# ---- run ----

def wine(prefix, folder, *arguments, seconds=600):
    environment = {"PATH": os.environ.get("PATH", ""), "HOME": os.environ.get("HOME", "/tmp"), "WINEPREFIX": str(prefix), "WINEDEBUG": "-all", "WINEARCH": "win32",
                   "WINEDLLOVERRIDES": "mscoree,mshtml=", "LANG": "C.UTF-8"}
    program = next((p for p in ("/usr/lib/wine/wine", shutil.which("wine")) if p and os.path.exists(p)), None)
    if not program:
        raise Failed("Wine is missing: see README.md for the packages")
    try:
        return run([program, *arguments], cwd=folder, env=environment, timeout=seconds)
    except subprocess.TimeoutExpired as late:
        raise Failed(f"a run took longer than {seconds} s: {' '.join(map(str, arguments))}") from late


def prefixes(count):
    """A Wine folder for each run at a time: one made by Wine, the others its copies, which share the files that never change"""
    first, fonts = OUT / "wine0", {name: pathlib.Path("/usr/share/fonts") / source for name, source in FONTS.items()}
    absent = sorted({str(f) for f in fonts.values() if not f.exists()})
    if absent:
        raise Failed(f"missing: {', '.join(absent)}. README.md has the packages")
    if not (first / "system.reg").exists():
        first.mkdir(parents=True, exist_ok=True)
        wine(first, first, "wineboot", "-i")
        subprocess.run([shutil.which("wineserver") or "/usr/lib/wine/wineserver", "-w"], env={"WINEPREFIX": str(first)})
        for name, font in fonts.items():
            (first / "drive_c/windows/Fonts" / name).symlink_to(font)
    folders = [first] + [OUT / f"wine{i}" for i in range(1, count)]
    for folder in folders[1:]:
        if not folder.exists():
            shutil.copytree(first, folder, symlinks=True, copy_function=os.link)
            for registry in folder.glob("*.reg"): # (each writes its own)
                registry.unlink()
                shutil.copy2(first / registry.name, registry)
    return folders


def clear_report():
    shutil.rmtree(REPORT, ignore_errors=True)
    REPORT.mkdir(parents=True)


def play(exe, prefix, script, folder, theme="", label=""):
    """One script: its output lines. The menu's own files start empty every time"""
    for documents in prefix.glob("drive_c/users/*/Documents/Electronic Arts"):
        shutil.rmtree(documents)
    done = wine(prefix, folder, exe, script, HERE / theme if theme else "-", label)
    lines = done.stdout.splitlines()
    if not lines or not lines[-1].startswith("END"):
        raise Failed(f"{pathlib.Path(script).name} did not end:\n" + "\n".join(lines[-8:]) + done.stderr[-500:])
    return lines


# name: what the script sets, widths, height (0: as tall as the page), theme
SWEEPS = {
    "dark": ("features on\nseasons on\nlanguage en\ntext 1", (1280, 960, 820, 560, 420), 0, ""),
    "off": ("features off\nseasons off\nlanguage en\ntext 1", (960, 420), 0, ""),
    "low": ("features on\nseasons off\nlanguage en\ntext 1", (960, 420), 460, ""),
    "german": ("features on\nseasons on\nlanguage de\ntext 1.5", (960, 420), 0, ""),
    "french": ("features on\nseasons off\nlanguage fr\ntext 2", (820, 420), 0, ""),
    "japanese": ("features on\nseasons on\nlanguage ja\ntext 1", (960, 420), 0, ""),
    "fresh": ("fresh", (960,), 0, ""), # (last of its theme: it puts the settings back)
    "light": ("features on\nseasons on\nlanguage en\ntext 1", (960, 420), 0, "light.toml"),
    "russian": ("features on\nseasons off\nlanguage ru\ntext 0.9", (960, 420), 0, "light.toml"),
}
STATES = {"states": "", "states-light": "light.toml"} # a script's pictures, in both themes
PICTURES = ("dark~960", "dark~420", "light~960") # always drawn; the others when they have a finding, or with --page
RUN = 90 # drawings in one run of the menu


def draw(exe, names, pictures, scripts=()):
    """Draws these ("page~sweep~width"), as many runs at a time as there are cores: the shapes, and the picture where
    pictures(name) says so; and what these scripts open. Returns the lines the runs printed"""
    works = [(script, theme, label) for script in scripts for label, theme in STATES.items()]
    for theme in sorted({s[3] for s in SWEEPS.values()}):
        mine = [n for n in names if SWEEPS[n.split("~")[1]][3] == theme]
        mine.sort(key=lambda n: (list(SWEEPS).index(n.split("~")[1]), names.index(n)))
        for part in range(0, len(mine), RUN):
            lines, sweep, page = [], "", ""
            for name in mine[part:part + RUN]:
                now = name.split("~")
                setup, widths, height, _ = SWEEPS[now[1]]
                if now[1] != sweep:
                    lines.append(setup)
                if (now[1], now[0]) != (sweep, page):
                    lines.append(f"go {now[0]}")
                lines.append(f"window {now[2]} {height}")
                if not height:
                    lines.append("unfold")
                lines.append(("check " if pictures(name) else "shapes ") + name)
                sweep, page = now[1], now[0]
            works.append((write_new(OUT / f"run{len(works)}.txt", "\n".join(lines)), theme, ""))
    if not works:
        return []
    free = queue.Queue()
    for prefix in prefixes(min(JOBS, len(works))):
        free.put(prefix)

    def one(work):
        prefix = free.get()
        try:
            return [f"FAIL {work[0].name}{l[4:]}" if l.startswith("FAIL") else l for l in play(exe, prefix, work[0], REPORT, *work[1:])]
        finally:
            free.put(prefix)
    with futures.ThreadPoolExecutor(free.qsize()) as pool:
        return [line for lines in pool.map(one, works) for line in lines]


def names_of(pages):
    return [f"{page}~{sweep}~{width}" for sweep, (_, widths, _, _) in SWEEPS.items() for page in pages for width in widths]


# ---- check ----

def tokens(theme):
    """The theme's colors, from the file the launcher would write or VioletTheme's own"""
    if theme:
        values = re.findall(r'theme_ui_\w+ = "#(\w{6})"', (HERE / theme).read_text())
    else:
        values = re.findall(r"^inline unsigned k\w+ = 0x(\w{6})", (REPO / "ui/violet_theme.h").read_text(encoding="utf-8"), re.M)
    if len(values) < 20:
        raise Failed("the theme's colors were not found: ui/violet_theme.h changed (tokens() in run.py)")
    colors = {tuple(bytes.fromhex(v)) for v in values}
    if theme: # words on a tinted chip are a quarter darker in the light (InkOf in ui/widgets.cpp)
        ink = tuple(bytes.fromhex(re.search(r'theme_ui_text = "#(\w{6})"', (HERE / theme).read_text())[1]))
        colors |= {tuple(round(a + (b - a) * 0.25) for a, b in zip(c, ink)) for c in colors}
    return colors


def accepted():
    """accepted.txt: rule, page, what the finding says (its text, then its detail), then why; * and ? as in file names"""
    out = []
    for number, line in enumerate((HERE / "accepted.txt").read_text(encoding="utf-8").splitlines(), 1):
        if line.strip() and not line.startswith("#"):
            parts = [p.strip() for p in line.split("|")]
            if len(parts) != 4 or parts[0] not in rules.RULES or not parts[3]:
                raise Failed(f"accepted.txt:{number}: rule | page | finding | why")
            if not re.match(r"\w", parts[1]) or ("*" in parts[1] and not re.search(r"\w|#", parts[2])):
                raise Failed(f"accepted.txt:{number}: too wide. Name the page, and what is accepted on it")
            out.append(parts[:3])
    return out


def check(folder):
    themes = {name: tokens(theme) for name, theme in [*((n, s[3]) for n, s in SWEEPS.items()), *STATES.items()]}
    found = []
    for file in sorted(folder.glob("*.geo")):
        with open(file, encoding="utf-8", errors="replace") as lines:
            page = rules.Page(file.stem, lines)
        found += rules.check(page, themes[page.sweep])
    return found


def is_accepted(finding, exceptions):
    page = finding.page.split("~")[0]
    return next((e for e in exceptions if e[0] == finding.rule and fnmatch.fnmatchcase(page, e[1]) and fnmatch.fnmatchcase(f"{finding.text} {finding.detail}".strip(), e[2])), None)


def write_report(findings):
    """index.html: what was found, marked on its picture, then every page"""
    by_page = {}
    for f in findings:
        by_page.setdefault(f.page, []).append(f)
    def figure(page):
        left, top, width, height = map(int, (REPORT / f"{page}.at").read_text().split())
        with open(REPORT / f"{page}.geo", encoding="utf-8", errors="replace") as shapes:
            scale = float(shapes.readline().split("\t")[5])
        marks = "".join(f'<i style="left:{(f.x0 * scale + 20 - left) / width:.4%};top:{(f.y0 * scale + 20 - top) / height:.4%};width:{max(f.x1 - f.x0, 4) * scale / width:.4%};'
                        f'height:{max(f.y1 - f.y0, 4) * scale / height:.4%}" title="{html.escape(f.rule)}"></i>' for f in by_page.get(page, []) if f.x1)
        notes = "".join(f"<li><b>{f.rule}</b> {html.escape(f.text[:80])} <span>{html.escape(f.detail)}</span></li>" for f in by_page.get(page, []))
        return f'<figure id="{page}"><figcaption>{page.replace("~", " / ")}</figcaption><ul>{notes}</ul><div><img loading="lazy" src="{page}.png" width="{width}">{marks}</div></figure>'
    pages = sorted((p.stem for p in REPORT.glob("*.at")), key=lambda p: (p not in by_page, p))
    used = sorted({f.rule for f in findings})
    text = "<p>No findings.</p>" if not used else "<dl>" + "".join(f"<dt>{r}</dt><dd>{html.escape(rules.RULES[r])}</dd>" for r in used) + "</dl>"
    (REPORT / "index.html").write_text(
        "<!doctype html><meta charset=utf-8><title>Menu check</title><style>body{font:15px system-ui;margin:24px;background:#fff;color:#1b1b1b}figure{margin:32px 0}"
        "figcaption{font-weight:600}div{position:relative;display:inline-block}img{max-width:100%;height:auto;display:block}i{position:absolute;outline:2px solid #e5484d}"
        "dt{font-weight:600}span{color:#666}</style><h1>Menu check</h1>" + text + "".join(map(figure, pages)), encoding="utf-8")


def list_pages(exe):
    script = OUT / "list.txt"
    script.write_text("list\n")
    lines = play(exe, prefixes(1)[0], script, OUT)
    unlisted = [l[9:] for l in lines if l.startswith("UNLISTED")]
    texts = [l[5:] for l in lines if l.startswith("TEXT")]
    if texts:
        raise Failed("the tables of i18n/ do not agree:\n  " + "\n  ".join(texts[:40]))
    if unlisted:
        raise Failed("a page of the menu is missing in apex_gui.cpp: " + "; ".join(unlisted) + ". Without a kTour stop it is not checked, and without a SearchParts line the search does not find its settings")
    return [l[5:] for l in lines if l.startswith("PAGE")] + ["welcome", "studio", "model"]


def self_test(exe):
    """Each rule must find its own mistakes on the pages of Wrong(), and the page Model() must have none"""
    source = (HERE / "model.cpp").read_text(encoding="utf-8")
    clear_report()
    draw(exe, names_of(["model", "wrong", *re.findall(r'page == "([\w-]+)"', source)]), lambda name: True)
    found = check(REPORT)
    write_report(found)
    said = {f'{f.rule}: "{f.text}" {f.detail}' for f in found if f.page.startswith("wrong")}
    missed = sorted(set(rules.RULES) - {f.rule for f in found if f.page.startswith("wrong~")})
    mistakes = [m.strip() for line in source.splitlines() for m in line.split("//!")[1:] if ": " in m]
    for mistake in mistakes: # (the rule, then words of what it says)
        rule, words = mistake.split(": ", 1)
        if not any(s.startswith(rule + ": ") and words in s for s in said):
            missed.append(mistake)
    model = [f for f in found if f.page.startswith("model~")]
    for f in model:
        print(f"  {f.rule}: {f.page}: {f.text} {f.detail}")
    if missed or model:
        raise Failed((f"rules that missed their mistake: {', '.join(missed)}. " if missed else "") + (f"{len(model)} finding(s) on the model page" if model else ""))
    print(f"Self-test passed: {len(rules.RULES)} rules found their mistake and {len(mistakes)} more; the model page has none")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--page", help="only these pages, separated by commas")
    parser.add_argument("--script", type=pathlib.Path, help="only what this script opens (README.md)")
    parser.add_argument("--self-test", action="store_true")
    options = parser.parse_args()
    exe = build()
    if options.self_test:
        self_test(exe)
        return False
    pages, scripts = list_pages(exe), sorted((HERE / "states").glob("*.txt"))
    lost = [s.name for s in scripts if s.stem not in pages]
    if lost:
        raise Failed(f"states/{', states/'.join(lost)}: name it after its page: {', '.join(pages)}")
    if options.script:
        pages, scripts = [], [options.script.resolve()]
    elif options.page:
        wanted = options.page.split(",")
        unknown = set(wanted) - set(pages)
        if unknown:
            raise Failed(f"no page {', '.join(sorted(unknown))}. Pages: {', '.join(pages)}")
        pages, scripts = wanted, [s for s in scripts if s.stem in wanted]
    clear_report()
    lines = draw(exe, names_of(pages), lambda name: options.page or name.split("~", 1)[1] in PICTURES, scripts)
    failures = sorted({l for l in lines if l.startswith("FAIL")})
    if options.script:
        print("\n".join(dict.fromkeys(l for l in lines if l not in failures and not l.startswith(("STUB", "END"))))) # (what "texts" lists)
    exceptions, used = accepted(), []
    findings = []
    for f in check(REPORT):
        exception = is_accepted(f, exceptions)
        used.append(exception)
        if not exception:
            findings.append(f)
    draw(exe, sorted({f.page for f in findings if not (REPORT / f"{f.page}.png").exists()}), lambda name: True)
    write_report(findings)
    groups = {}
    for f in findings:
        groups.setdefault((f.rule, f.page.split("~")[0], f.text), []).append(f)
    for rule in sorted({k[0] for k in groups}):
        print(f"{rule}: {rules.RULES[rule]}")
        for (_, page, text), same in groups.items():
            if _ == rule:
                where = ", ".join(sorted({" ".join(f.page.split("~")[1:]) for f in same}))
                print(f'  {page}: "{text}" {same[0].detail} ({where})')
    unused = [e for e in exceptions if e not in used] if not options.page and not options.script else []
    for e in unused:
        print("accepted.txt: no longer needed: " + " | ".join(e))
    print("\n".join(failures))
    print(f"{len(list(REPORT.glob('*.geo')))} drawings of {len(pages)} pages and {len(scripts)} script(s), {len(findings)} finding(s). Report: {REPORT / 'index.html'}")
    return bool(findings or failures or unused)


if __name__ == "__main__":
    try:
        sys.exit(1 if main() else 0)
    except Failed as problem:
        print(f"FAIL {problem}")
        sys.exit(1)
