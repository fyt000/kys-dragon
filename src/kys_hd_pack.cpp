#include "kys_hd_pack.h"
#include "kys_environment.h"
#include "kys_assets.h"
#include <glaze/glaze.hpp>
#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace kysppc
{
struct HdManifest
{
    int version{};
    std::array<int, 2> logicalTile{};
    std::map<std::string, int> banks;
};
struct HdBank
{
    int version{};
    std::string bank;
    std::vector<HdRecord> sprites;
    std::vector<HdTileset> tilesets;
};

namespace
{
template<class T> bool readIndex(const std::string& file, T& output)
{
    std::ifstream data(file, std::ios::binary | std::ios::ate);
    if (!data) return false;
    const auto size = data.tellg();
    if (size <= 0 || size > 16 * 1024 * 1024) return false;
    std::string json(static_cast<size_t>(size), '\0');
    if (!data.seekg(0).read(json.data(), size)) return false;
    // Additional animation metadata can be ignored by a basic image reader.
    return !glz::read<glz::opts{.error_on_unknown_keys = false}>(output, json);
}

bool imagePath(std::string_view path)
{
    if (!path.starts_with("art/") || path.size() > 256 ||
        !(path.ends_with(".webp") || path.ends_with(".png"))) return false;
    const auto slash = path.find('/', 4);
    if (slash == path.npos || slash == 4 || slash + 1 >= path.size()) return false;
    if (path.substr(4, slash - 4).find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") != path.npos) return false;
    const auto name = path.substr(slash + 1);
    return name.size() > (name.ends_with(".png") ? 4u : 5u)
        && name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") == name.npos;
}

bool validArt(const HdRecord& r)
{
    return r.x >= -8192 && r.x <= 8192 && r.y >= -8192 && r.y <= 8192
        && (r.scale == 1 || r.scale == 2 || r.scale == 4 || r.scale == 8)
        && ((r.width == 0 && r.height == 0) || (r.width > 0 && r.width <= 8192 && r.height > 0
            && r.height <= 8192 && r.width % r.scale == 0 && r.height % r.scale == 0))
        && imagePath(r.image) && (r.occlusion.empty() || imagePath(r.occlusion))
        && ((r.grid.empty() && r.period == 1) || (imagePath(r.grid) && (r.period == 2 || r.period == 4 || r.period == 8 || r.period == 16 || r.period == 32)));
}
}

bool CombatArtwork::parse(int& i, int argc, char** argv)
{
    const std::string_view option(argv[i]);
    if (option == "--vfx-extras" && !extras) { extras = true; return true; }
    if (option != "--fighters" && option != "--vfx" && option != "--portraits") return false;
    auto& dir = option == "--fighters" ? fighters : option == "--portraits" ? portraits : vfx;
    if (!dir.empty() || i+1 >= argc || !*argv[i+1] || std::string_view(argv[i+1]).starts_with("--"))
        throw std::runtime_error(std::string(option) + " requires one pack directory");
    dir = argv[++i];
    return true;
}

void CombatArtwork::validate(const std::optional<std::string>& base) const
{
    if (base && base->empty() && (!fighters.empty() || !vfx.empty() || !portraits.empty() || extras))
        throw std::runtime_error("--classic cannot be combined with combat artwork");
}

void HdPack::open(const std::string& mod, const std::optional<std::string>& path,
                  const CombatArtwork& combat, int begin, int end)
{
    combat.validate(path);
    if (enabled() || (path && path->empty())) return;
    firstStance = begin;
    stanceEnd = end;
    auto mount = [&](Slot slot, std::string dir, bool required) {
        if (!dir.ends_with('/') && !dir.ends_with('\\')) dir += '/';
        HdManifest manifest;
        if (!readIndex(dir + "pack.json", manifest) || manifest.version != 1
            || manifest.logicalTile != std::array{36, 18} || manifest.banks.empty())
        {
            if (required) throw std::runtime_error("Missing or unsupported HD pack: " + dir);
            return;
        }
        if (slot == Fighters && std::ranges::none_of(manifest.banks, [](const auto& entry) {
                return entry.first.starts_with("fight/") && entry.second > 0; }))
        {
            // A mod can use a standing pose pack before any attack is ready.
            // Reject a terrain-only WMP pack passed to the wrong switch.
            HdBank wmp;
            if (!manifest.banks.contains("battle") || !readIndex(dir + "battle/index.json", wmp)
                || wmp.version!=1 || wmp.bank!="battle" || int(wmp.sprites.size())!=manifest.banks.at("battle")
                || std::ranges::none_of(wmp.sprites,[&](const auto& r) {
                    return r.id>=firstStance && r.id<stanceEnd && validArt(r); }))
                throw std::runtime_error("No fighter poses in " + dir);
        }
        if (slot == Vfx && !manifest.banks.contains("eft"))
            throw std::runtime_error("No EFT bank in " + dir);
        if (slot == Portraits && (!manifest.banks.contains("head") || manifest.banks.at("head") <= 0))
        {
            if (required) throw std::runtime_error("No portrait bank in " + dir);
            return;
        }
        packs[slot].root = std::move(dir);
        packs[slot].counts = std::move(manifest.banks);
    };
    mount(Base, path.value_or(mod + "hd"), path.has_value());
    if (!combat.fighters.empty()) mount(Fighters, combat.fighters, true);
    if (!combat.vfx.empty()) mount(Vfx, combat.vfx, true);
    if (!combat.portraits.empty()) mount(Portraits, combat.portraits, true);
    else if (!path && !packs[Base].counts.contains("head")) mount(Portraits, mod + "portraits", false);
    if (combat.extras && !packs[Vfx].counts.contains("eft") && !packs[Base].counts.contains("eft"))
        throw std::runtime_error("--vfx-extras requires an EFT pack");
}

void HdPack::bind(const std::string& name, const std::vector<int>& ends, const std::vector<uint8_t>& bytes, SpriteGroup& group)
{
    if (ends.size() != group.size()) return;
    auto attach = [&](Slot slot) {
        auto& pack = packs[slot];
        if (!pack.counts.contains(name)) return;
        auto [it, fresh] = pack.indexes.try_emplace(name);
        if (fresh)
        {
            HdBank index;
            if (!readIndex(pack.root + name + "/index.json", index) || index.version != 1
                || index.bank != name || int(index.sprites.size()) != pack.counts.at(name)) return;
            std::ranges::sort(index.sprites, {}, &HdRecord::id);
            if (std::ranges::adjacent_find(index.sprites, {}, &HdRecord::id) != index.sprites.end()) return;
            for (auto& record : index.sprites) record.packIndex = slot;
            it->second = std::move(index.sprites);
            if (slot == Base)
            {
                for (auto& sheet : index.tilesets) sheet.art.packIndex = Base;
                sheets[name] = std::move(index.tilesets);
            }
        }
        for (const auto& record : it->second)
        {
            if (slot == Fighters && name == "battle" && (record.id < firstStance || record.id >= stanceEnd)) continue;
            if (record.id < 0 || record.source > UINT32_MAX || !validArt(record) || size_t(record.id) >= ends.size()) continue;
            const auto start = record.id ? ends[record.id - 1] : 0;
            const auto finish = ends[record.id];
            if (start >= 0 && finish > start && size_t(finish) <= bytes.size()
                && SDL_crc32(0, bytes.data() + start, finish - start) == record.source)
                group[record.id].hd = &record;
        }
    };
    attach(Base);
    if (name == "battle" || name.starts_with("fight/")) attach(Fighters);
    if (name == "eft") attach(Vfx);
    if (name == "head") attach(Portraits);
}

std::shared_ptr<SDL_Surface> HdPack::load(unsigned slot, const std::string& relative, int divisor)
{
    if (slot >= packs.size()) return {};
    // A mod may use the same relative filename in independent packs.
    auto [it, fresh] = slot == Base ? pages.try_emplace(relative)
                                    : pages.try_emplace(std::to_string(slot) + "/" + relative);
    auto& page = it->second;
    page.access = ++tick;
    if (fresh || page.divisor != divisor)
    {
        if (page.image) resident -= size_t(page.image->pitch) * page.image->h;
        page.image.reset();
        page.divisor = divisor;
        SurfaceHandle input;
        input = loadSurfaceFromFile(packs[slot].root + relative);
        if (input && input->w <= 8192 && input->h <= 8192)
        {
            page.image.reset(SDL_ConvertSurface(input, SDL_PIXELFORMAT_ARGB8888), SDL_DestroySurface);
            // Filter every 2x2 footprint before applying a fractional scale.
            // Do it once per page, including mask and atlas pages. Mip levels
            // always end on whole tile boundaries.
            for (int n = 1; n < divisor && page.image; n *= 2)
                page.image = halfSizeArgb(page.image.get());
            if (page.image) resident += size_t(page.image->pitch) * page.image->h;
        }
    }
    return page.image;
}

HdSample HdPack::sample(const CachedSprite& sprite, int mapX, int mapY, bool variants)
{
    return sprite.hd ? sample(*sprite.hd, mapX, mapY, variants) : HdSample{};
}

std::span<const HdTileset> HdPack::tilesets(const std::string& bank) const
{
    auto it = sheets.find(bank);
    if (it == sheets.end()) return {};
    return it->second;
}

HdSample HdPack::sample(const HdRecord& r, int mapX, int mapY, bool variants, std::string_view portrait)
{
    const std::string* path = &r.image;
    if (!portrait.empty())
    {
        if (!r.portraits) return {};
        const auto it = r.portraits->find(portrait);
        if (it == r.portraits->end() || !imagePath(it->second)) return {};
        path = &it->second;
    }
    int divisor = 1;
    while (r.scale / (2 * divisor) >= outputDensity) divisor *= 2;
    const int scale = r.scale / divisor;
    auto image = load(r.packIndex, *path, divisor);
    if (!image || image->w % scale || image->h % scale ||
        (r.width && (image->w * divisor != r.width || image->h * divisor != r.height))) return {};
    SDL_Rect rect{0, 0, image->w, image->h};
    if (variants && !r.grid.empty())
    {
        auto grid = load(r.packIndex, r.grid, divisor);
        if (grid && grid->w == rect.w * r.period && grid->h == rect.h * r.period)
        {
            rect.x = (mapX & (r.period - 1)) * rect.w;
            rect.y = (mapY & (r.period - 1)) * rect.h;
            image = std::move(grid);
        }
    }
    auto mask = r.occlusion.empty() ? nullptr : load(r.packIndex, r.occlusion, divisor);
    if (mask && (mask->w != rect.w || mask->h != rect.h)) mask.reset();
    return {std::move(image), std::move(mask), rect, r.x, r.y, scale};
}

void HdPack::trim()
{
    // Draw commands borrow shared pages until the presenter finishes the frame.
    constexpr size_t budget = 96 * 1024 * 1024;
    if (resident <= budget) return;
    std::vector<decltype(pages)::iterator> order;
    for (auto it = pages.begin(); it != pages.end(); ++it)
        if (it->second.image.use_count() == 1) order.push_back(it);
    std::ranges::sort(order, {}, [](auto it) { return it->second.access; });
    for (auto it : order)
    {
        const auto& image = it->second.image;
        resident -= size_t(image->pitch) * image->h;
        pages.erase(it);
        if (resident <= budget * 3 / 4) break;
    }
}
void HdMapCache::configure(int w, int h, int outputWidth)
{
    density = std::clamp((outputWidth + w - 1) / w, 2, 4);
    width = w + 144;
    height = h + 72;
    viewport = {};
}

void HdMapCache::begin(bool animated)
{
    if (animated) placements.swap(previous);
    else viewport = {};
    placements.clear();
}

void HdMapCache::selectTiles(std::span<const HdTileset> tilesets, const SpriteGroup& group,
                             const int16_t (*tiles)[64][64], int originX, int originY, bool scene)
{
    if (tilesets.empty()) return;
    struct Choice
    {
        const HdTileset* sheet;
        int col, row;
    };
    // Collect choices before mutating any placements. Later matches are more
    // specific, e.g. a complete connected pond can replace a generic shore.
    std::map<std::array<int, 3>, Choice> choices;
    // Each rule starts with a required ID. Index its possible origins once
    // so a shoreline with 46 corner cases doesn't scan the map 46 times.
    std::unordered_map<int, std::vector<std::pair<int, int>>> origins;
    for (int layer = 0; layer < 2; ++layer)
        for (int i = 0; i < 64; ++i)
            for (int j = 0; j < 64; ++j)
            {
                const int word = tiles[layer][i][j];
                if (word >= 0 && (!scene || !tiles[4][i][j]))
                    origins[2 * (word / 2) + layer].emplace_back(i, j);
            }
    for (const auto& set : tilesets)
    {
        const auto& art = set.art;
        if (!validArt(art) || !art.width || !art.occlusion.empty() || !art.grid.empty()
            || set.layer < 0 || set.layer > 1 || set.cols < 1 || set.cols > 128 || set.rows < 1 || set.rows > 128
            || art.width % (set.cols * art.scale) || art.height % (set.rows * art.scale)
            || size_t(set.id) >= group.size() || !group[set.id].hd) continue;
        for (const auto& rule : set.rules)
        {
            if (rule.match.empty() || rule.dx < -63 || rule.dx > 63 || rule.dy < -63 || rule.dy > 63
                || rule.w < 1 || rule.h < 1 || rule.w > 128 || rule.h > 128
                || rule.row < 0 || rule.row > 127 || rule.col < 0 || rule.col > 127
                || (!rule.phaseY && rule.row > set.rows - rule.h)
                || (!rule.phaseX && rule.col > set.cols - rule.w)) continue;
            int x0 = 0, y0 = 0, x1 = 63, y1 = 63;
            for (const auto& r : rule.match)
            {
                if (r.layer < 0 || r.layer > 1 || r.dx < -63 || r.dx > 63 || r.dy < -63 || r.dy > 63
                    || r.w < 1 || r.w > 64 || r.h < 1 || r.h > 64
                    || size_t(r.id) >= group.size() || !group[r.id].hd)
                {
                    x1 = -1;
                    break;
                }
                x0 = std::max(x0, -r.dx);
                x1 = std::min(x1, 64 - r.dx - r.w);
                y0 = std::max(y0, -r.dy);
                y1 = std::min(y1, 64 - r.dy - r.h);
            }
            if (x1 < x0 || y1 < y0) continue;
            const auto& first = rule.match.front();
            const auto candidates = origins.find(2 * first.id + first.layer);
            if (candidates == origins.end()) continue;
            for (auto [cx, cy] : candidates->second)
                {
                    const int i = cx - first.dx, j = cy - first.dy;
                    if (i < x0 || j < y0 || i > x1 || j > y1) continue;
                    if (!std::ranges::all_of(rule.match, [&](const HdRegion& r) {
                        for (int x = i+r.dx; x < i+r.dx+r.w; ++x)
                            for (int y = j+r.dy; y < j+r.dy+r.h; ++y)
                            {
                                const auto word = tiles[r.layer][x][y];
                                if (word < 0 || word/2 != r.id || (scene && tiles[4][x][y])) return false;
                            }
                        return true;
                    })) continue;
                    for (int u = 0; u < rule.w; ++u)
                        for (int v = 0; v < rule.h; ++v)
                        {
                            const int x = i+rule.dx+u, y = j+rule.dy+v;
                            const int a = std::clamp(x, 0, 63), b = std::clamp(y, 0, 63);
                            if (set.layer && (x != a || y != b)) continue;
                            const auto word = tiles[set.layer][a][b];
                            if (word < 0 || word/2 != set.id || (scene && tiles[4][a][b])) continue;
                            const int col = rule.col + (rule.phaseX ? x : u);
                            const int row = rule.row + (rule.phaseY ? y : v);
                            choices[{x,y,set.layer}] = {&set, (col % set.cols + set.cols) % set.cols,
                                                       (row % set.rows + set.rows) % set.rows};
                        }
                }
        }
    }
    if (choices.empty()) return;
    for (auto& p : placements)
    {
        if (p.layer < 0 || !p.sprite->hd) continue;
        const int x = (2 * (p.y - originY) - (p.x - originX)) / 36;
        const int y = (2 * (p.y - originY) + (p.x - originX)) / 36;
        auto it = choices.find({x,y,p.layer});
        if (it == choices.end() || it->second.sheet->id != p.sprite->hd->id) continue;
        const auto& c = it->second;
        p.sheet = c.sheet;
        p.col = c.col;
        p.row = c.row;
    }
}

void HdMapCache::finish()
{
    if (placements != previous) viewport = {};
    previous.clear();
}

SDL_Rect HdMapCache::render(HdPack& hd, SDL_Surface* ground, SDL_Surface* buildings, int16_t* blocks,
    const uint8_t* palette, SDL_Rect view, int originX, int originY, Environment* environment)
{
    // A cached color layer may include the optional aquatic variants even
    // when the original placements and the camera have not changed.
    if (decorated != bool(environment) || (environment && !environment->hasScene())) viewport = {};
    if (!viewport.w || view.x < viewport.x || view.y < viewport.y
        || view.x + view.w > viewport.x + width || view.y + view.h > viewport.y + height)
    {
        viewport = {view.x - (width - view.w) / 2, view.y - (height - view.h) / 2, width, height};
        decorated = environment != nullptr;
        if (environment) environment->beginScene(width,height,viewport.x-originX,viewport.y-originY);
        usesPalette = false;
        SDL_FillSurfaceRect(ground, nullptr, 0xff000000);
        if (buildings) SDL_FillSurfaceRect(buildings, nullptr, 0);
        std::fill_n(blocks, size_t(ground->w) * ground->h, buildings ? -1 : 0);
        SpriteDraw draw;
        draw.terrain = true;
        draw.blockScale = density;
        draw.blockWidth = ground->w;
        draw.blockHeight = ground->h;
        draw.clip = {0, 0, width, height};
        std::memcpy(draw.palette.data(), palette, draw.palette.size());
        const float scale=float(density);
        const auto paint = [&](SDL_Surface* target) {
            if (draw.hd.image)
                batch.add(draw,target,{0,0,target->w,target->h},scale,scale);
            else
            {
                batch.flush(scale,scale);
                executeSprite(draw,target,scale,scale);
            }
        };
        for (const auto& p : placements)
        {
            draw.x = p.x - viewport.x;
            draw.y = p.y - viewport.y;
            const auto* record = p.sprite->hd;
            const auto* base = p.sprite->surface.get();
            const auto visible = [&](int x, int y, int w, int h) {
                return draw.x - x < width && draw.y - y < height && draw.x - x + w > 0 && draw.y - y + h > 0;
            };
            // Include both bounding boxes. A missing replacement still has
            // to show the correctly positioned legacy image at the viewport edge.
            const int adjust = base && base->format == SDL_PIXELFORMAT_INDEX8 ? 1 : 0;
            const bool caster = environment && record && record->height &&
                visible(record->x + record->height / record->scale,record->y,
                        (record->width+2*record->height)/record->scale,3*record->height/record->scale);
            if (!caster && !(base && visible(p.sprite->anchorX - adjust, p.sprite->anchorY - adjust, base->w, base->h))
                && !(record && (!record->width || visible(record->x, record->y,
                    record->width / record->scale, record->height / record->scale)))
                && !(p.sheet && visible(p.sheet->art.x, p.sheet->art.y,
                    p.sheet->art.width / p.sheet->cols / p.sheet->art.scale,
                    p.sheet->art.height / p.sheet->rows / p.sheet->art.scale))) continue;
            const int x = (2 * (p.y - originY) - (p.x - originX)) / 36;
            const int y = (2 * (p.y - originY) + (p.x - originX)) / 36;
            draw.hd = {};
            if (p.sheet)
            {
                draw.hd = hd.sample(p.sheet->art);
                auto& src = draw.hd.source;
                src.w /= p.sheet->cols;
                src.h /= p.sheet->rows;
                src.x = p.col * src.w;
                src.y = p.row * src.h;
            }
            if (!draw.hd.image && record) draw.hd = hd.sample(*record, x, y, true);
            if (!draw.hd.image && adjust && (base->w>1 || base->h>1)) usesPalette = true;
            draw.sprite = p.sprite;
            draw.blocks = p.blocks ? blocks : nullptr;
            draw.depth = p.depth;
            if (environment)
            {
                if (auto replacement = environment->place(draw,x,y,p.layer); replacement.image)
                {
                    if (draw.blocks)
                    {
                        draw.depthOnly = true;
                        paint(ground);
                        draw.depthOnly = false;
                        draw.blocks = nullptr;
                    }
                    draw.hd = std::move(replacement);
                }
            }
            if (draw.hd.image || (base && (!adjust || base->w>1 || base->h>1)))
                paint(p.building ? buildings : ground);
        }
        batch.flush(scale,scale);
    }
    if (environment) environment->beginView(view.x-viewport.x,view.y-viewport.y);
    return {(view.x - viewport.x) * density, (view.y - viewport.y) * density, view.w * density, view.h * density};
}
} // namespace kysppc
