"""Copy reviewed environment metadata and its referenced textures into a numbered release."""
from __future__ import annotations

import json
from io import BytesIO
from pathlib import Path

from PIL import Image

from .delivery import webp, webp_name
from .pack import checked_path, read_index, write_changed, write_json

# The numeric order is part of the public mask format. Only mixed-material
# pictures need masks. All other pictures carry a single type in the index.
KINDS = ("none", "grass", "sand", "snow", "water", "soil", "paving", "floor",
         "cave", "wall", "tree", "object", "person", "rock", "road", "lily")
FIELDS = ("meadow", "dunes", "powder", "waves")
LIGHT = ("canopy", "cloud", "glints", "mist")
WEATHER = ("ridges", "frost", "foam", "puddles")
CAVERN = ("embers", "slate", "ochre", "crag")
GUIDES = ("BIOMES.md", "PORTING.md", "AGENTS.md")
MAP_BANKS = ("scene", "battle", "world")


def write_guides(destination):
    docs = Path(__file__).resolve().parents[2] / "docs/artwork"
    for name in GUIDES:
        source = "BIOME-AGENTS.md" if name == "AGENTS.md" else name
        write_changed(destination / name, (docs / source).read_bytes())


def write_surfaces(path, surfaces):
    # One line per sprite keeps long contact arrays compact and easy to diff.
    lines = ['{"version":1,"density":2']
    for bank in MAP_BANKS:
        if bank in surfaces:
            entries = (json.dumps(row, separators=(",", ":")) for row in surfaces[bank])
            lines.append(f',"{bank}":[\n' + ",\n".join(entries) + "\n]")
    write_changed(path, ("".join(lines) + "}\n").encode())


def biome_indices(root):
    indices = {"biome.json": read_index(root, "biome.json")}
    for name in ("interiors.json", "surfaces.json"):
        if (root / name).is_file():
            indices[name] = read_index(root, name)
    if (any(index["version"] != 1 for index in indices.values())
            or indices["biome.json"]["tile"] != [36, 18]
            or indices["biome.json"]["materials"] != list(KINDS)
            or indices.get("surfaces.json", {}).get("density", 2) != 2):
        raise ValueError("Unsupported biome kit")
    return indices


def biome_images(indices):
    """Only known runtime textures, even if other files live in the same folder."""
    names = [*FIELDS, *LIGHT, *WEATHER, "accents", "rims", "lotus", "masks"]
    if "interiors.json" in indices:
        names.extend(CAVERN)
        if indices["interiors.json"].get("basalt"):
            names.append("basalt")
    if any("relief" in row for row in indices["biome.json"].get("world", [])):
        names.append("relief")
    if any("pane" in row for bank in ("scene", "battle")
           for row in indices.get("surfaces.json", {}).get(bank, [])):
        names.append("panes")
    return [name + ".png" for name in names]


def numbered_biomes(root, dest, tile_ids, *, webp_output=False):
    indices = biome_indices(root)
    materials = indices["biome.json"]
    shared = not materials.get("battle")

    def rows(index, bank):
        return index.get("scene" if bank == "battle" and shared else bank, [])

    # Filter all sidecars against the same surviving material bindings.
    matches = {
        bank: {r["id"] for r in rows(materials, bank) if r["id"] in ids}
        for bank, ids in tile_ids.items()
    }
    counts = {bank: len(ids) for bank, ids in matches.items()}
    if not sum(counts.values()):
        raise ValueError("No matching HD map IDs in biome kit")
    # WMP can borrow SMP only when all the borrowed rows survived the export.
    if shared and "battle" in matches and matches["battle"] <= matches.get("scene", set()):
        del matches["battle"]
    for name, index in indices.items():
        # Resolve shared WMP rows before pruning SMP.
        selected = {
            bank: [r for r in rows(index, bank) if r["id"] in ids]
            for bank, ids in matches.items()
        }
        for bank in MAP_BANKS:
            if bank in index or selected.get(bank):
                index[bank] = selected.get(bank, [])
        write = write_surfaces if name == "surfaces.json" else write_json
        write(dest / name, index)
    for name in biome_images(indices):
        source = checked_path(root, webp_name(name))
        if not source.is_file():
            source = checked_path(root, name)
        data = source.read_bytes()
        if webp_output:
            name = webp_name(name)
            data, _ = webp(data, exact=True)
        elif source.suffix == ".webp":
            # The standalone Python example intentionally remains an all-PNG export.
            stream = BytesIO()
            with Image.open(BytesIO(data)) as image:
                image.save(stream, "PNG")
            data = stream.getvalue()
        write_changed(dest / name, data)
    write_guides(dest)
    return counts
