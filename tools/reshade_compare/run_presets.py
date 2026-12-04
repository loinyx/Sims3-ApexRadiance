r"""Whole presets through ReShade itself and through Looks on the same picture (see README.md): the player's looks and
random ones (3 to 5 techniques of several packs, every parameter at a random value in its range).

  python run_presets.py <work> [--looks <folder>] [--random N] [--seed S] [--jobs 3] [--rs rs2]

<work> as run_compare.py's, plus describe\<pack>.json (looks_fx_check --describe of each pack) and results-*.csv (the
single-technique runs: random presets take techniques that were the same there and not timed). Each preset gets a
folder with only the packs it names, one copy of each file it names, the same for both programs.
"""
import argparse, concurrent.futures as cf, csv, glob, json, os, random, re, shutil, subprocess, threading
import numpy as np

W_, H_ = 1280, 720


def load_packs(work):
    packs = {}
    for p in glob.glob(os.path.join(work, 'describe', '*.json')):
        root_name = os.path.splitext(os.path.basename(p))[0]
        packdir = os.path.join(work, 'roots', root_name, 'Shaders', 'Packs')
        names = os.listdir(packdir) if os.path.isdir(packdir) else []
        if names: packs[names[0]] = json.load(open(p, encoding='utf-8'))
    return packs


def ranks(repo):
    s = open(os.path.join(repo, 'features', 'looks_packs_index.h'), encoding='utf-8', errors='replace').read()
    rows = re.findall(r'\{ "[^"]*", "[^"]*", "([^"]*)", "[^"]*", "[^"]*", "[0-9a-f]*", "[^"]*", \d+u, \d+, (\d+), \d+, kFiles', s)
    return {folder: int(rank) for folder, rank in rows}


def parse_techniques(ini):
    m = re.search(r'^\s*Techniques\s*=\s*(.*)$', ini, re.M)
    out = []
    for t in (m.group(1).split(',') if m else []):
        t = t.strip()
        if '@' in t: out.append((t.split('@')[0], t.split('@', 1)[1]))
    return out


def preset_root(work, files, packs, rank):
    """A Shaders folder with the packs holding the named files (the best ranked pack per file), each named file once"""
    where = {}
    for f in files:
        holders = sorted([p for p, d in packs.items() if any(x['file'].lower() == f.lower() for x in d)], key=lambda p: rank.get(p, 999))
        if holders: where[f.lower()] = holders[0]
    chosen = sorted(set(where.values()), key=lambda p: rank.get(p, 999))
    key = re.sub(r'\W+', '_', '+'.join(chosen))[:120] + '_' + str(abs(hash(tuple(sorted(where.items())))) % 10**8)
    root = os.path.join(work, 'proots', key)
    sh = os.path.join(root, 'Shaders')
    if not os.path.exists(sh):
        os.makedirs(os.path.join(sh, 'Shaders')); os.makedirs(os.path.join(sh, 'Textures'))
        std = os.path.join(work, 'apexroot', 'Shaders', 'Packs', 'ReShade standard effects', 'Shaders')
        for h in os.listdir(std):
            if h.lower().endswith('.fxh'): shutil.copy(os.path.join(std, h), os.path.join(sh, 'Shaders'))
        for p in chosen:
            shutil.copytree(os.path.join(work, 'apexroot', 'Shaders', 'Packs', p), os.path.join(sh, 'Packs', p))
        # a named file kept only in its pack: the copies in the other chosen packs go
        for p in chosen:
            for dp, _, fs in os.walk(os.path.join(sh, 'Packs', p)):
                for f in fs:
                    if f.lower() in where and where[f.lower()] != p: os.remove(os.path.join(dp, f))
    return root, chosen


def run_reshade(work, slot, rs_dir, root, chosen, case, ini_text, seconds=20):
    rs = os.path.join(work, 'rs_slots', 'p%d' % slot)
    os.makedirs(rs, exist_ok=True)
    for f in ('rs_harness.exe', 'd3d9.dll'):
        if not os.path.exists(os.path.join(rs, f)): shutil.copy(os.path.join(work, rs_dir, f), rs)
    ini = open(os.path.join(work, rs_dir, 'ReShade.ini'), encoding='ascii').read()
    sh = os.path.join(root, 'Shaders')
    eff = 'EffectSearchPaths=' + ','.join([os.path.join(sh, 'Packs', p) + '\\**' for p in chosen] + [os.path.join(sh, 'Shaders')])
    tex = 'TextureSearchPaths=' + ','.join(os.path.join(sh, 'Packs', p) + '\\**' for p in chosen)
    ini = re.sub(r'EffectSearchPaths=.*', lambda m: eff, ini)
    ini = re.sub(r'TextureSearchPaths=.*', lambda m: tex, ini)
    open(os.path.join(rs, 'ReShade.ini'), 'w', encoding='ascii').write(ini)
    open(os.path.join(rs, 'ReShadePreset.ini'), 'w', encoding='utf-8').write(ini_text)
    try: os.remove(os.path.join(rs, 'ReShade.log'))
    except OSError: pass
    out = os.path.join(case, 'reshade.bgra')
    r = subprocess.run([os.path.join(rs, 'rs_harness.exe'), os.path.join(work, 'input.bgra'), str(W_), str(H_), out, str(seconds)], cwd=rs, capture_output=True, text=True, timeout=300)
    log = open(os.path.join(rs, 'ReShade.log'), encoding='utf-8', errors='replace').read() if os.path.exists(os.path.join(rs, 'ReShade.log')) else ''
    open(os.path.join(case, 'reshade.log'), 'w', encoding='utf-8').write(log)
    failed = [l for l in log.splitlines() if 'Failed to compile' in l]
    m = re.search(r'ok (\d+) frames', r.stdout)
    return os.path.exists(out), failed, int(m.group(1)) if m else 600


def run_apex(work, root, case, preset_path, frames):
    out = os.path.join(case, 'apex.bgra')
    r = subprocess.run([os.path.join(work, 'build', 'looks_fx_check.exe'), os.path.join(root, 'Shaders'), '%dx%d' % (W_, H_), '--render', preset_path,
                        os.path.join(work, 'input.bgra'), out, str(max(frames - 1, 1))], capture_output=True, text=True, timeout=900)
    open(os.path.join(case, 'apex.log'), 'w', encoding='utf-8').write(r.stdout + '\n' + r.stderr[-4000:])
    return os.path.exists(out) and 'render: ok' in r.stdout, [l for l in r.stdout.splitlines() if l.startswith('render:')]


def diff(a_path, b_path):
    a = np.fromfile(a_path, np.uint8).reshape(H_, W_, 4)[..., :3].astype(np.int16)
    b = np.fromfile(b_path, np.uint8).reshape(H_, W_, 4)[..., :3].astype(np.int16)
    d = np.abs(a - b)
    return float(d.mean()), int(d.max()), float((d.max(axis=2) > 2).mean() * 100)


def random_presets(work, packs, n, seed):
    rnd = random.Random(seed)
    ok = {}
    for f in glob.glob(os.path.join(work, 'results-*.csv')):
        for x in csv.DictReader(open(f, encoding='utf-8')):
            k = (x['pack'], x['file'], x['technique'])
            if x['verdict'] == 'same' and x.get('timed') != 'True': ok[k] = True
            elif k in ok and x['verdict'] != 'same': ok[k] = False
    pool = [k for k, v in ok.items() if v]
    by_pack = {}
    for k in pool: by_pack.setdefault(k[0], []).append(k)
    out = []
    for i in range(n):
        want, picks = rnd.randint(3, 5), []
        order = sorted(by_pack); rnd.shuffle(order)
        for p in order[:3]:
            picks += rnd.sample(by_pack[p], k=min(len(by_pack[p]), rnd.randint(1, 3)))
        for p in order[3:]:
            if len(picks) >= want: break
            picks += rnd.sample(by_pack[p], k=1)
        rnd.shuffle(picks)
        picks = picks[:want]
        names = ['%s@%s' % (t, f) for _, f, t in picks]
        lines = ['Techniques=' + ','.join(names), 'TechniqueSorting=' + ','.join(names), '']
        for p, f, t in picks:
            desc = next((x for x in packs.get(p, []) if x['file'].lower() == f.lower()), None)
            if not desc: continue
            vals = []
            for prm in desc['params']:
                if prm['source'] or prm['hidden']: continue
                kind, comps, lo, hi = prm['kind'], prm['comps'], prm['min'], prm['max']
                v = []
                for c in range(comps):
                    if kind == 2: v.append(str(rnd.randint(0, 1)))
                    elif kind == 3: v.append(str(rnd.randint(0, max(prm['items'] - 1, 0))))
                    elif kind == 1: v.append(str(rnd.randint(int(lo), int(hi)) if hi > lo else int(prm['def'][c])))
                    elif kind == 4: v.append('%.6f' % rnd.random())
                    else: v.append('%.6f' % (rnd.uniform(lo, hi) if hi > lo else prm['def'][c]))
                vals.append('%s=%s' % (prm['key'], ','.join(v)))
            if vals and ('[%s]' % f) not in lines: lines += ['[%s]' % f] + vals + ['']
        out.append(('random%03d' % i, '\n'.join(lines) + '\n'))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('work'); ap.add_argument('--looks'); ap.add_argument('--random', type=int, default=0); ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('--jobs', type=int, default=3); ap.add_argument('--rs', default='rs2')
    a = ap.parse_args()
    work = os.path.abspath(a.work)
    repo = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
    packs, rank = load_packs(work), ranks(repo)
    presets = []
    if a.looks:
        for f in sorted(glob.glob(os.path.join(a.looks, '*.ini'))):
            presets.append(('look ' + os.path.splitext(os.path.basename(f))[0], open(f, encoding='utf-8-sig', errors='replace').read()))
    presets += random_presets(work, packs, a.random, a.seed)
    lock = threading.Lock(); slots = list(range(a.jobs)); results = []
    print(len(presets), 'presets', flush=True)

    def one(item):
        name, text = item
        with lock: slot = slots.pop()
        try:
            case = os.path.join(work, 'pcases', re.sub(r'\W+', '_', name))
            os.makedirs(case, exist_ok=True)
            pp = os.path.join(case, 'preset.ini'); open(pp, 'w', encoding='utf-8').write(text)
            techs = parse_techniques(text)
            with lock: root, chosen = preset_root(work, sorted({f for _, f in techs}), packs, rank)
            r = {'preset': name, 'techniques': len(techs), 'packs': '+'.join(chosen)}
            r['rs_ok'], r['rs_failed'], frames = run_reshade(work, slot, a.rs, root, chosen, case, text)
            r['apex_ok'], r['apex_lines'] = run_apex(work, root, case, pp, frames)
            if r['rs_ok'] and r['apex_ok']:
                r['mean'], r['max'], r['over2'] = diff(os.path.join(case, 'reshade.bgra'), os.path.join(case, 'apex.bgra'))
                if r['max'] > 2:
                    os.replace(os.path.join(case, 'reshade.bgra'), os.path.join(case, 'reshade1.bgra'))
                    run_reshade(work, slot, a.rs, root, chosen, case, text)
                    r['self_mean'], r['self_max'], _ = diff(os.path.join(case, 'reshade1.bgra'), os.path.join(case, 'reshade.bgra'))
            r['verdict'] = ('same' if r.get('max', 99) <= 2 else 'same as ReShade varies' if r.get('self_max', 0) > 2 and r['mean'] <= max(1.5 * r['self_mean'], r['self_mean'] + 0.5)
                            else 'differs') if 'mean' in r else 'did not run'
            print('%-24s %-14s %s' % (r['verdict'], name[:40], ' '.join('%s=%s' % (k, (('%.3f' % v) if isinstance(v, float) else v)) for k, v in r.items() if k in ('mean', 'max', 'self_mean', 'techniques'))), flush=True)
            json.dump(r, open(os.path.join(case, 'result.json'), 'w'), indent=1, default=str)
            return r
        except Exception as e:
            print('ERROR', name, e, flush=True); return {'preset': name, 'verdict': 'harness error', 'error': str(e)}
        finally:
            with lock: slots.append(slot)

    with cf.ThreadPoolExecutor(a.jobs) as ex: results = list(ex.map(one, presets))
    with open(os.path.join(work, 'presets.csv'), 'w', newline='', encoding='utf-8') as f:
        w = csv.DictWriter(f, ['preset', 'verdict', 'techniques', 'packs', 'mean', 'max', 'over2', 'self_mean', 'self_max', 'rs_ok', 'apex_ok', 'rs_failed', 'apex_lines'], extrasaction='ignore')
        w.writeheader(); [w.writerow(r) for r in results]
    from collections import Counter
    print(Counter(r['verdict'] for r in results))


if __name__ == '__main__':
    main()
