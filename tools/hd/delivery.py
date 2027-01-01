"""Image conversion shared by the art kit and the game packages."""
from __future__ import annotations

from io import BytesIO
from pathlib import PurePosixPath

from PIL import Image

PLAYER_WEBP_QUALITY = 80


def webp_name(name: str) -> str:
    return PurePosixPath(name).with_suffix(".webp").as_posix() if name.endswith(".png") else name


def _lossless(data: bytes) -> bool:
    # An extended WebP can have metadata chunks before the image stream.
    pos = 12
    while pos + 8 <= len(data):
        kind = data[pos:pos + 4]
        if kind in (b"VP8L", b"VP8 "):
            return kind == b"VP8L"
        size = int.from_bytes(data[pos + 4:pos + 8], "little")
        pos += 8 + size + (size & 1)
    return False


def webp(data: bytes, *, compact=False, exact=False) -> tuple[bytes, tuple[int, int]]:
    """Preserve existing encodes. Only compact lossless artwork for smaller downloads."""
    with Image.open(BytesIO(data)) as image:
        if getattr(image, "is_animated", False):
            raise ValueError("Number animation frames separately")
        if image.format == "WEBP":
            lossless = _lossless(data)
            if exact and not lossless:
                raise ValueError("Biome fields and masks require lossless WebP")
            if exact or not compact or not lossless:
                return data, image.size
        stream = BytesIO()
        if compact and not exact:
            image.save(stream, "WEBP", quality=PLAYER_WEBP_QUALITY, method=4, alpha_quality=100)
        else:
            # RGB under transparent pixels can also carry data.
            image.convert("RGBA").save(stream, "WEBP", lossless=True, exact=True, method=4, quality=70)
        return stream.getvalue(), image.size


def rewrite_images(index, rename):
    """Update only image references, including nested variants and masks."""
    for row in [*index["sprites"], *(sheet["art"] for sheet in index.get("tilesets", ()))]:
        for art in (row, *row.get("fighters", {}).values()):
            for key in ("image", "grid", "occlusion"):
                if key in art:
                    art[key] = rename(art[key])
        for key, path in row.get("portraits", {}).items():
            row["portraits"][key] = rename(path)
