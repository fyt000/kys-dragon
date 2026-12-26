"""Read palette entries from RLE runs and keep clothing colors faithful to the source."""
from __future__ import annotations

from collections import Counter

import numpy as np
from PIL import Image

from .legacy import PNG, Sprite, decode

# The DOS palette contains repeated colors. Retain the index while decoding.
INDICES = np.zeros((257,4),np.uint8)
INDICES[:256,0] = np.arange(256)
INDICES[:256,3] = 255


def histogram(raw):
    """Count palette indices without including transparent gaps or padding."""
    if raw.startswith(PNG):
        raise ValueError("A truecolor PNG has no DOS color indices")
    pic = decode(raw,INDICES)
    if pic is None:
        raise ValueError("Empty source picture")
    a = np.asarray(pic.image)
    return Counter(map(int,a[:,:,0][a[:,:,3]>0]))


def report(data,bank,ids,selected=None):
    frames = []
    total = Counter()
    for sid in ids:
        counts = histogram(data.raw(bank,sid))
        if selected is not None:
            counts = Counter({i:c for i,c in counts.items() if i in selected})
        total.update(counts)
        frames.append({"id":sid,"source":data.crc(bank,sid),"counts":dict(sorted(counts.items()))})
    colors = []
    for i,count in sorted(total.items()):
        rgb = data.palette[i,:3]
        colors.append(dict(index=i,dos=(rgb//4).tolist(),rgb=rgb.tolist(),
                           hex="#%02X%02X%02X"%tuple(rgb),pixels=count))
    return dict(bank=bank,frames=frames,colors=colors,pixels=total.total())


def match_green(data,sid,painted):
    """Map the robe to that pose's DOS greens while retaining luminance ordering.

    The darkest and lightest shades vary across the sword and standing frames.
    Do this after fitting the painting and before the contact shadow, and use
    lossless WebP. Otherwise resampling or chroma subsampling changes the hue.
    """
    counts = histogram(data.raw("scene",sid))
    used = [i for i in range(60,47,-1) if counts[i]]
    if not used:
        raise ValueError(f"Missing green robe on SMP {sid}")
    p = np.array(painted.image)
    r,g,b,a = p.astype(np.int16).transpose(2,0,1)
    # These selected figures have only one green material. Exclude neighboring
    # trim, faces, the sword, outlines and fully transparent samples.
    power = (g-np.maximum(r,b))/np.maximum(1,g)
    mask = (power>.12) & (g>12) & (a>0)
    rgb = p[:,:,:3][mask]
    if len(rgb)<100:
        raise ValueError(f"Missing painted robe for SMP {sid}")
    # Rank by luminance, then distribute the original frequencies over the
    # finer raster. Identical luminances share a shade, avoiding scanline noise.
    values = rgb.astype(np.int32) @ [2126,7152,722]
    _,inverse,freq = np.unique(values,return_inverse=True,return_counts=True)
    quantile = (np.cumsum(freq)-freq*.5)/len(rgb)
    target = np.cumsum([counts[i] for i in used])
    colors = data.palette[used,:3].astype(float)
    # Indices 54..57 are almost the entire front-facing robe. Interpolate
    # folds between the recorded colors to avoid wide, flat bands. Preserve
    # each pose's peak color exactly, including #002800 in the sword stance.
    midpoint = (target-np.asarray([counts[i] for i in used])*.5)/target[-1]
    peak = int(np.argmax([counts[i] for i in used]))
    width = counts[used[peak]]/target[-1]*.16
    knots = np.insert(midpoint,peak,midpoint[peak]-width)
    knots[peak+1] += width
    colors = np.insert(colors,peak,colors[peak],axis=0)
    ramp = np.stack([np.interp(quantile,knots,v) for v in colors.T],axis=-1)
    # Avoid turning compression noise or a neutral blade green.
    mix = ((power[mask]-.12)/.15).clip(0,1)[:,None]
    p[:,:,:3][mask] = np.rint(rgb + mix*(ramp[inverse]-rgb)).clip(0,255).astype(np.uint8)
    return Sprite(Image.fromarray(p),painted.x,painted.y,painted.scale)
