"""Live check of the VJ Compositor against a running OBS (obs-websocket, no auth).

Usage: OBS_WS_PORT=4455 python check.py "<mix scene>" "<filter name>"

Needs numpy, pillow, websockets. Set up the mix first: CH 1 and CH 2 each hold
an opaque image that fills the canvas, and CH 2's source should carry a filter
that is not sRGB-aware (a shader filter, a colour key): that is the case that
once came out encoded twice. The check

  1. with CH 1 hidden (opacity 0), overlay/soft light/difference on CH 2 must
     equal native rendering of CH 2;
  2. with both visible, each mode must match the W3C formulas (ref.py) within
     3 levels on opaque pixels.

It restores nothing: run it on a throw-away copy of the collection.
"""
import asyncio, sys
import numpy as np
import ref
from obsws import OBS

MIX, FILTER = sys.argv[1], sys.argv[2]
MODES = ("overlay", "soft_light", "difference")


async def main():
    failed = False
    async with OBS() as o:
        async def setup(a, b, mode=None):
            for ch, v in ((1, a), (2, b)):
                await o.req("SetSourceFilterSettings", {"sourceName": f"CH {ch}", "filterName": "Opacity",
                                                        "filterSettings": {"opacity": v}})
            await o.req("SetSourceFilterSettings", {"sourceName": MIX, "filterName": FILTER, "overlay": False,
                                                    "filterSettings": {"blends": {"CH 2": mode} if mode else {}}})
            await asyncio.sleep(1.5)
            return np.asarray(await o.shot(MIX), dtype=float) / 255

        native = await setup(0, 1)
        for m in MODES:
            d = np.abs(await setup(0, 1, m) - native).max() * 255
            print(f"{m:11s} no backdrop vs native: max {d:.2f}")
            failed |= d > 1.5
        base, top = await setup(1, 0), await setup(0, 1)
        ok = (base[..., 3] > 0.999) & (top[..., 3] > 0.999)
        for m in MODES:
            r = await setup(1, 1, m)
            prem, a = ref.composite(m, base[..., :3], base[..., 3], top[..., :3], top[..., 3])
            d = (np.abs(r[..., :3] - ref.to_gam(prem / np.maximum(a, 1e-9))) * 255)[ok]
            print(f"{m:11s} two layers vs formula: max {d.max():.2f} mean {d.mean():.3f}")
            failed |= d.max() > 3
    print("FAILED" if failed else "ok")
    sys.exit(1 if failed else 0)


asyncio.run(main())
