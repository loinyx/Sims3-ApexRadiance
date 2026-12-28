"""Single-frame flashes in a recording's Video.mjpeg (the TV picture showing an old frame for one frame).

python -I tools/ingame_runner/profilers/tv_stale.py <Video.mjpeg> [--box x0 y0 x1 y1 (fractions, default the centre)]
    [--ffmpeg <ffmpeg.exe>] [--sheet out.jpg]

A frame counts when it differs from both neighbours by more than `--min` (the share of the box's pixels whose colour changed, 0..100)
while the neighbours are close to each other: a picture that is there for one frame and gone in the next. Prints the
frames found and their count per second of video.
"""
import argparse
import os
import shutil
import subprocess
import sys

import numpy as np

W, H = 320, 180


def frames(path, ffmpeg):
    p = subprocess.run([ffmpeg, '-loglevel', 'error', '-f', 'mjpeg', '-i', path, '-vf', f'scale={W}:{H}',
                        '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], capture_output=True, check=True)
    return np.frombuffer(p.stdout, np.uint8).reshape(-1, H, W, 3).astype(np.int16)


def flashes(v, box, minimum):
    # colour histograms of the box (16 levels per channel): a moving camera shifts the picture but keeps its colours
    x0, y0, x1, y1 = (int(box[0] * W), int(box[1] * H), int(box[2] * W), int(box[3] * H))
    q = (v[:, y0:y1, x0:x1] // 16).astype(np.int32)
    idx = (q[..., 0] * 256 + q[..., 1] * 16 + q[..., 2]).reshape(len(v), -1)
    h = np.stack([np.bincount(x, minlength=4096) for x in idx]).astype(float)
    h /= h.sum(1, keepdims=True)
    d = lambda a, b: np.abs(h[a] - h[b]).sum() * 50  # 0..100: the share of pixels that changed colour
    out = []
    for i in range(1, len(v) - 1):
        a, b, n = d(i, i - 1), d(i, i + 1), d(i - 1, i + 1)
        if min(a, b) > minimum and min(a, b) > 1.4 * n:
            out.append((i, min(a, b), n))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('video')
    ap.add_argument('--box', nargs=4, type=float, default=[0.3, 0.2, 0.7, 0.6])
    ap.add_argument('--min', type=float, default=8.0)
    ap.add_argument('--fps', type=float, default=0, help='video frames per second (Recording.txt), for the rate')
    ap.add_argument('--ffmpeg', default=shutil.which('ffmpeg') or os.path.expandvars(r'%LOCALAPPDATA%\Programs\Stremio\ffmpeg.exe'))
    ap.add_argument('--sheet')
    a = ap.parse_args()
    v = frames(a.video, a.ffmpeg)
    f = flashes(v, a.box, a.min)
    for i, s, n in f:
        print(f'frame {i}: {s:.1f} from both neighbours, neighbours {n:.1f} apart')
    secs = len(v) / a.fps if a.fps else 0
    print(f'{len(f)} flash frame(s) in {len(v)} frames' + (f' ({len(f) / secs:.2f} per s)' if secs else ''))
    if a.sheet and f:
        from PIL import Image
        picks = [i for i, _, _ in f[:12]]
        sheet = Image.new('RGB', (W * 3, H * len(picks)))
        for r, i in enumerate(picks):
            for k, j in enumerate((i - 1, i, i + 1)):
                sheet.paste(Image.fromarray(v[j].astype(np.uint8)), (k * W, r * H))
        sheet.save(a.sheet)


if __name__ == '__main__':
    sys.exit(main())
