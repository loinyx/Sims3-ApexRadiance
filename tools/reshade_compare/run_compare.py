r"""ReShade vs Looks: every technique of every pack run on the same picture by ReShade itself (rs_harness.exe with
ReShade's d3d9.dll) and by Apex Radiance's Looks (looks_fx_check --render), compared pixel by pixel.

  python run_compare.py <work folder> [--pack <name>]... [--variants] [--jobs 4]

<work folder> holds: rs\ (rs_harness.exe, d3d9.dll = ReShade32.dll, ReShade.ini template), build\looks_fx_check.exe,
apexroot\Shaders\Packs\<pack>\ (the packs), input.bgra (1280x720). Writes cases\<pack>\<technique>\ and results.csv.
Each pack runs alone, with ReShade standard effects' .fxh headers beside it, the same on both sides.
"""
import argparse, concurrent.futures as cf, csv, json, os, re, shutil, subprocess, sys, threading
import numpy as np

W, H = 1280, 720
TECH_RE = re.compile(r'^\s*technique\s+([A-Za-z_]\w*)', re.M)
UNIFORM_RE = re.compile(r'uniform\s+(bool|int|uint|float)([234])?\s+(\w+)\s*<(.*?)>\s*(?:=\s*([^;]*))?;', re.S)
RS = 'rs'  # the folder with rs_harness.exe, d3d9.dll and ReShade.ini (--rs)
TIME_SOURCES = ('timer', 'frametime', 'framecount', 'random', 'pingpong', 'date')


def headers(work):
    std = os.path.join(work, 'apexroot', 'Shaders', 'Packs', 'ReShade standard effects', 'Shaders')
    return [os.path.join(std, f) for f in os.listdir(std) if f.lower().endswith('.fxh')]


def pack_root(work, pack):
    """apexroot_<pack>: an Apex Radiance folder with only this pack (a junction) and the standard headers"""
    root = os.path.join(work, 'roots', re.sub(r'\W+', '_', pack))
    sh = os.path.join(root, 'Shaders')
    if not os.path.exists(sh):
        os.makedirs(os.path.join(sh, 'Packs'))
        os.makedirs(os.path.join(sh, 'Shaders'))
        os.makedirs(os.path.join(sh, 'Textures'))
        # a copy, not a junction: Looks' scan skips reparse points on purpose
        shutil.copytree(os.path.join(work, 'apexroot', 'Shaders', 'Packs', pack), os.path.join(sh, 'Packs', pack))
        for h in headers(work):
            if not os.path.exists(os.path.join(work, 'apexroot', 'Shaders', 'Packs', pack, 'Shaders', os.path.basename(h))):
                shutil.copy(h, os.path.join(sh, 'Shaders'))
    return root


def techniques(work, pack):
    base = os.path.join(work, 'apexroot', 'Shaders', 'Packs', pack, 'Shaders')
    out = []
    for dp, _, fs in os.walk(base):
        for f in sorted(fs):
            if not f.lower().endswith('.fx'):
                continue
            src = open(os.path.join(dp, f), encoding='utf-8', errors='replace').read()
            src_nc = re.sub(r'//[^\n]*|/\*.*?\*/', '', src, flags=re.S)
            timed = any(re.search(r'source\s*=\s*"%s"' % s, src_nc) for s in TIME_SOURCES)
            for t in dict.fromkeys(TECH_RE.findall(src_nc)):
                out.append({'file': f, 'technique': t, 'timed': timed})
    return out


_rs_lock = threading.Lock()


def run_reshade(work, slot, pack, case_dir, preset, seconds=7):
    rs = os.path.join(work, 'rs_slots', str(slot))
    os.makedirs(rs, exist_ok=True)
    for f in ('rs_harness.exe', 'd3d9.dll'):  # (again when a copy went missing)
        if not os.path.exists(os.path.join(rs, f)): shutil.copy(os.path.join(work, RS, f), rs)
    root = pack_root(work, pack)
    ini = open(os.path.join(work, RS, 'ReShade.ini'), encoding='ascii').read()
    eff = 'EffectSearchPaths=%s\\**,%s' % (os.path.join(root, 'Shaders', 'Packs', pack), os.path.join(root, 'Shaders', 'Shaders'))
    tex = 'TextureSearchPaths=%s\\**' % os.path.join(root, 'Shaders', 'Packs', pack)
    ini = re.sub(r'EffectSearchPaths=.*', lambda m: eff, ini)
    ini = re.sub(r'TextureSearchPaths=.*', lambda m: tex, ini)
    open(os.path.join(rs, 'ReShade.ini'), 'w', encoding='ascii').write(ini)
    open(os.path.join(rs, 'ReShadePreset.ini'), 'w', encoding='utf-8').write(preset)
    for f in ('ReShade.log',):
        try: os.remove(os.path.join(rs, f))
        except OSError: pass
    out = os.path.join(case_dir, 'reshade.bgra')
    r = subprocess.run([os.path.join(rs, 'rs_harness.exe'), os.path.join(work, 'input.bgra'), str(W), str(H), out, str(seconds)], cwd=rs, capture_output=True, text=True, timeout=180)
    log = open(os.path.join(rs, 'ReShade.log'), encoding='utf-8', errors='replace').read() if os.path.exists(os.path.join(rs, 'ReShade.log')) else ''
    errs = [l for l in log.splitlines() if '| ERROR' in l or 'failed to compile' in l.lower() or 'error X' in l]
    open(os.path.join(case_dir, 'reshade.log'), 'w', encoding='utf-8').write(log)
    # a run counts only when ReShade compiled the effect: otherwise its picture is the input plus its error banner
    failed = any('Failed to compile' in l for l in errs)
    m = re.search(r'ok (\d+) frames', r.stdout)
    return os.path.exists(out) and not failed, errs[-5:], int(m.group(1)) if m else 450


def run_apex(work, pack, case_dir, preset_path, frames=450):
    root = pack_root(work, pack)
    out = os.path.join(case_dir, 'apex.bgra')
    r = subprocess.run([os.path.join(work, 'build', 'looks_fx_check.exe'), os.path.join(root, 'Shaders'), '%dx%d' % (W, H), '--render', preset_path,
                        os.path.join(work, 'input.bgra'), out, str(max(frames - 1, 1))], capture_output=True, text=True, timeout=600)
    open(os.path.join(case_dir, 'apex.log'), 'w', encoding='utf-8').write(r.stdout + '\n' + r.stderr[-4000:])
    lines = [l for l in r.stdout.splitlines() if l.startswith('render:')]
    ran = os.path.exists(out) and 'render: ok' in r.stdout and not any('-> not run' in l or 'did not run' in l for l in lines)
    return ran, lines


def compare(case_dir):
    a = np.fromfile(os.path.join(case_dir, 'reshade.bgra'), np.uint8).reshape(H, W, 4)[..., :3].astype(np.int16)
    b = np.fromfile(os.path.join(case_dir, 'apex.bgra'), np.uint8).reshape(H, W, 4)[..., :3].astype(np.int16)
    i = np.fromfile(os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(case_dir))), 'input.bgra'), np.uint8).reshape(H, W, 4)[..., :3].astype(np.int16)
    d = np.abs(a - b).max(axis=2)
    res = dict(mean=float(np.abs(a - b).mean()), max=int(d.max()), over2=float((d > 2).mean() * 100), over8=float((d > 8).mean() * 100),
               rs_change=float(np.abs(a - i).mean()), apex_change=float(np.abs(b - i).mean()))
    if res['max'] > 2:
        import cv2
        side = np.concatenate([a, b, np.clip(d[..., None] * 8, 0, 255).repeat(3, 2)], axis=1).astype(np.uint8)
        cv2.imwrite(os.path.join(case_dir, 'side.jpg'), cv2.resize(side, (side.shape[1] // 2, side.shape[0] // 2)), [cv2.IMWRITE_JPEG_QUALITY, 88])
    return res


def verdict(r):
    if not r.get('rs_ok') and not r.get('apex_ok'): return 'neither runs (D3D9)'
    if not r.get('rs_ok'): return 'ReShade fails'
    if not r.get('apex_ok'):
        if any('has no technique of this name' in l for l in r.get('apex_lines', [])): return 'not a technique here'
        return 'Apex fails'
    if r['max'] <= 2: return 'same' if r['rs_change'] > 0.05 else 'same (no change)'
    if r['timed'] and r['mean'] < 3: return 'time-dependent'
    return 'differs' if r['over2'] > 0.5 or r['max'] > 16 else 'close'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('work'); ap.add_argument('--pack', action='append'); ap.add_argument('--jobs', type=int, default=4); ap.add_argument('--rs', default='rs')
    a = ap.parse_args()
    global RS
    RS = a.rs
    work = os.path.abspath(a.work)
    packs = a.pack or sorted(os.listdir(os.path.join(work, 'apexroot', 'Shaders', 'Packs')))
    cases = []
    for p in packs:
        for t in techniques(work, p):
            t['pack'] = p
            cases.append(t)
    for p in packs: pack_root(work, p)  # (made once, before the workers)
    print(len(cases), 'cases in', len(packs), 'packs', flush=True)
    slots = list(range(a.jobs)); slot_lock = threading.Lock()
    results = []

    def one(c):
        with slot_lock:
            slot = slots.pop()
        try:
            case_dir = os.path.join(work, 'cases', re.sub(r'\W+', '_', c['pack']), re.sub(r'\W+', '_', c['file'] + '_' + c['technique']))
            os.makedirs(case_dir, exist_ok=True)
            preset = 'Techniques=%s@%s\nTechniqueSorting=%s@%s\n' % (c['technique'], c['file'], c['technique'], c['file'])
            pp = os.path.join(case_dir, 'preset.ini'); open(pp, 'w', encoding='utf-8').write(preset)
            r = dict(c)
            r['rs_ok'], r['rs_errors'], r['rs_frames'] = run_reshade(work, slot, c['pack'], case_dir, preset)
            r['apex_ok'], r['apex_lines'] = run_apex(work, c['pack'], case_dir, pp, r['rs_frames'])  # (as many frames as ReShade showed)
            if r['rs_ok'] and r['apex_ok']: r.update(compare(case_dir))
            r['verdict'] = verdict(r)
            if r['verdict'] in ('differs', 'close', 'time-dependent'):
                # ReShade once more: an effect with random or timed values differs from itself; that is the yardstick
                os.replace(os.path.join(case_dir, 'reshade.bgra'), os.path.join(case_dir, 'reshade1.bgra'))
                run_reshade(work, slot, c['pack'], case_dir, preset)
                if os.path.exists(os.path.join(case_dir, 'reshade.bgra')):
                    a = np.fromfile(os.path.join(case_dir, 'reshade1.bgra'), np.uint8).reshape(H, W, 4)[..., :3].astype(np.int16)
                    b = np.fromfile(os.path.join(case_dir, 'reshade.bgra'), np.uint8).reshape(H, W, 4)[..., :3].astype(np.int16)
                    r['rs_self_mean'] = float(np.abs(a - b).mean()); r['rs_self_max'] = int(np.abs(a - b).max())
                    if r['rs_self_max'] > 2 and r['mean'] <= max(1.5 * r['rs_self_mean'], r['rs_self_mean'] + 0.5):
                        r['verdict'] = 'same as ReShade varies'
                    elif r['rs_self_max'] > 2:
                        r['verdict'] = 'differs (ReShade varies too)'
            print('%-16s %-28s %-28s %s %s' % (r['verdict'], c['pack'][:28], (c['file'] + ':' + c['technique'])[:28], ('max %d mean %.2f >2 %.2f%%' % (r['max'], r['mean'], r['over2'])) if 'max' in r else '', ''), flush=True)
            json.dump(r, open(os.path.join(case_dir, 'result.json'), 'w'), indent=1, default=str)
            return r
        except Exception as e:
            print('ERROR', c, e, flush=True)
            return dict(c, verdict='harness error', error=str(e))
        finally:
            with slot_lock:
                slots.append(slot)

    with cf.ThreadPoolExecutor(a.jobs) as ex:
        results = list(ex.map(one, cases))
    keys = ['pack', 'file', 'technique', 'timed', 'verdict', 'max', 'mean', 'over2', 'over8', 'rs_self_mean', 'rs_self_max', 'rs_change', 'apex_change', 'rs_ok', 'apex_ok', 'rs_errors', 'apex_lines']
    with open(os.path.join(work, 'results.csv'), 'w', newline='', encoding='utf-8') as f:
        w = csv.DictWriter(f, keys, extrasaction='ignore'); w.writeheader(); [w.writerow(r) for r in results]
    from collections import Counter
    print(Counter(r['verdict'] for r in results))


if __name__ == '__main__':
    main()
