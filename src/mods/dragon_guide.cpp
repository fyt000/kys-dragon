#include "dragon_guide.h"
#include "kys_content.h"
#include "kys_content_io.h"
#include "kys_event.h"
#include "kys_observation.h"
#include "kys_packed_save.h"
#include "kys_queries.h"
#include "kys_text.h"
#include "kys_view.h"

#include <glaze/glaze.hpp>
#include <algorithm>
#include <format>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>

namespace kysppc::mods
{
namespace
{
std::string sceneName(const TScene& scene) { return cp950toutf8(scene.Name, sizeof(scene.Name)); }

bool bound(const CampaignData& state, int scene, int slot)
{
    const auto& event = state.sceneEvents[scene][slot];
    const int x = event[scene::EventX], y = event[scene::EventY];
    return scene::valid(x, y) && state.sceneTiles[scene][scene::Event][x][y] == slot;
}

// Some item handlers check possession instead of the selected item. Only
// suggest the item when the success path immediately consumes it and the
// failure jump skips that removal. K203–206 update the sockets in between.
int consumedAtEntry(const ScriptObservation& code)
{
    if (code.instructions.empty()) return -1;
    const auto& first = code.instructions.front();
    if ((first.opcode != event::IfHasItem && first.opcode != event::IfCarrying) || first.args[1] != 0
        || first.args[2] <= 0)
        return -1;
    const int failure = event::width(first.opcode) + first.args[2];
    for (const auto& op : code.instructions)
    {
        if (op.pc >= failure) break;
        if (op.pc == 0 || op.opcode == event::Refresh || op.opcode == event::EditEvent
            || op.opcode == event::OffsetScripts)
            continue;
        if (op.opcode == event::ChangeInventory && op.args[0] == first.args[0] && op.args[1] == -1) return op.args[0];
        break;
    }
    return -1;
}

// Read only plain conversation scripts. Never run an event to test a hint.
void readRumour(const GameView& game, const BookEvidence& book, GuideEntry& entry)
{
    const auto& state = game.state.campaign;
    if (book.rumourScene < 0 || book.rumourScene >= state.sceneAmount) return;
    const auto& events = state.sceneEvents[book.rumourScene];
    const int script = events[book.rumourSlots.front()][scene::EventTalkScript];
    if (script <= 0 || script >= int(game.content.scriptOffsets.size())) return;
    if (std::ranges::none_of(book.rumourSlots,
            [&](int slot)
            {
                return bound(state, book.rumourScene, slot);
            }))
        return;
    for (int slot : book.rumourSlots)
        if (events[slot][scene::EventTalkScript] != script) return;

    const auto code = inspectScript(game, script, 0, inspection::maxPageSize);
    if (code.total > int(code.instructions.size())) return;
    std::string text;
    for (const auto& op : code.instructions)
    {
        if (op.opcode < 0 || op.opcode == event::Return) break;
        if (op.opcode == event::Refresh) continue;
        if (op.opcode != event::Dialogue || op.args[0] < 0 || op.args[0] >= int(game.content.talkOffsets.size()))
            return;
        if (!text.empty()) text += " ";
        text += readTalk(game.content, op.args[0]);
    }
    if (text.empty()) return;
    std::erase(text, '*');    // line breaks for the original dialogue box
    // Two damaged Big5 fragments in the DOS rumours. Limit these display
    // repairs to the affected script and exact spelling, leaving TALK intact.
    if (script == 635 && text.contains("雪??s飛狐")) text.replace(text.find("??s"), 3, "山");
    if (script == 649 && text.contains("??H彼之道")) text.replace(text.find("??H"), 3, "以");
    entry.rumourScript = script;
    entry.source = sceneName(state.scenes[book.rumourScene]);
    entry.rumour = std::move(text);
}

// Use the same entrance gate and D/S event binding as exploration. An open
// world entrance doesn't imply that every interior door is passable.
std::map<int, std::string> openPlaces(const GameView& game)
{
    const auto& state = game.state.campaign;
    std::map<int, std::string> places;
    for (int id = 0; id < state.sceneAmount; ++id)
    {
        // An interior such as 高昌迷宮 is entered through a linked scene.
        const auto& target = state.scenes[id];
        int entrance = id;
        if (!target.MainEntranceY1 && !target.MainEntranceX1)
        {
            entrance = -1;
            for (int from = 0; from < state.sceneAmount; ++from)
                if (state.scenes[from].JumpScene == id && checkCanEnter(game, from))
                {
                    entrance = from;
                    break;
                }
        }
        if (entrance < 0 || !checkCanEnter(game, entrance)) continue;
        const auto& map = state.scenes[entrance];
        auto where = std::format("{} ({}, {})", sceneName(map), map.MainEntranceY1, map.MainEntranceX1);
        if (entrance != id) where += " → " + sceneName(target);
        places.emplace(id, std::move(where));
    }
    return places;
}

// A leading test is a necessary condition only when its failure arm is
// a plain refusal ending in return. Stop at the first other operation.
// This deliberately excludes alternate paths to a reward (e.g. K348).
std::string requirements(const GameView& game, BookEvidence::Grant grant, int channel)
{
    const auto& state = game.state.campaign;
    const auto code = inspectScript(game, grant.script, 0, 24).instructions;
    std::string result;
    for (auto it = code.begin(); it != code.end() && it->pc < grant.pc;)
    {
        const int op = it->opcode;
        const auto& a = it->args;
        if (op != event::IfInParty && op != event::IfEthics && op != event::IfAttack
            && !(op == event::IfUsingItem && channel == scene::EventItemScript))
            break;
        const int jump = a[a.size() - 2];
        if (jump <= 0 || a.back() != 0) break;
        const int pass = it->pc + event::width(op) + jump;
        const auto next = std::find_if(it + 1, code.end(),
            [pass](const auto& i)
            {
                return i.pc >= pass;
            });
        if (next == code.end() || next->pc != pass || pass > grant.pc) break;
        const auto stop = std::find_if(it + 1, next,
            [](const auto& i)
            {
                return i.opcode != event::Refresh && i.opcode != event::Dialogue;
            });
        if (stop == next || stop->opcode != event::Return) break;
        if (op == event::IfUsingItem && a[0] >= 0 && a[0] < state.itemCount)
        {
            const auto& item = state.items[a[0]];
            result += "需使用" + cp950toutf8(item.Name, sizeof(item.Name)) + "。";
        }
        else if (op == event::IfInParty && a[0] >= 0 && a[0] < state.roleCount)
            result += roleDisplayName(game, a[0])
                + (game.state.campaign.isPartyMember(a[0]) ? "已在隊中。" : "需在隊中。");
        else if ((op == event::IfEthics || op == event::IfAttack) && a[0] == 0)
            result += std::format("主角{}需為 {} 至 {}，目前 {}。", op == event::IfEthics ? "品德" : "本身攻擊", a[1],
                a[2], op == event::IfEthics ? state.roles[0].Ethics : state.roles[0].Attack);
        else
            break;
        it = next;
    }
    return result;
}
}    // namespace

DragonGuide::DragonGuide(const GameView& game, const std::string& file)
{
    const auto& content = game.content;
    const auto layout = readPackedRecordLayout(content);
    const int roles = layout.roles, items = layout.items, scenes = layout.scenes;
    const int first = content.novelBook, scripts = int(content.scriptOffsets.size());
    if (first <= 0 || first > items - int(books_.size()))
        throw std::runtime_error("Guide needs the Dragon novel item range");
    const auto isBook = [&](int id)
    {
        return id >= first && id < first + int(books_.size());
    };
    if (!file.empty())
    {
        std::string json;
        if (const auto error = glz::read_file_json(hints_, file, json))
            throw std::runtime_error("Cannot load guide " + file + " " + glz::format_error(error, json));
        for (size_t i = 0; i < hints_.size(); ++i)
        {
            const auto& h = hints_[i];
            const auto valid = [](int id, int count)
            {
                return id >= -1 && id < count;
            };
            const auto trigger = [&](int id)
            {
                return id == -1 || (id > 0 && id < scripts);
            };
            const auto primary = std::max({ h.talk, h.use, h.step });
            const bool conditional = h.after || h.side
                || std::max({ primary, h.also, h.unless, h.scene, h.slot, h.to, h.have, h.missing, h.party, h.absent,
                       h.attackBelow, h.ethicsBelow, h.heldBooks })
                    >= 0;
            const bool validContent = h.page.empty() ? !h.text.empty() && h.steps.empty() :
                                                       !conditional
                    && (h.book == 0 || (h.passable.empty() && !h.picture)) && h.text.empty() && !h.steps.empty()
                    && std::ranges::none_of(h.steps,
                        [](const auto& step)
                        {
                            return step.empty();
                        });
            if ((h.book != 0 && !isBook(h.book)) || !validContent || (h.after && h.book == 0)
                || (h.side && (h.book != 0 || h.to >= 0))
                || std::ranges::any_of(h.passable,
                    [scenes](const auto& tile)
                    {
                        return tile.scene < 0 || tile.scene >= scenes || !scene::valid(tile.x, tile.y);
                    })
                || (h.picture
                    && (h.picture->scene < 0 || h.picture->scene >= scenes || h.picture->slot < 0
                        || h.picture->slot >= scene::eventSlots || h.picture->id < 0
                        || !std::in_range<int16_t>(h.picture->id)))
                || !trigger(h.talk) || !trigger(h.use) || !trigger(h.step) || !trigger(h.also) || !trigger(h.unless)
                || (h.unless > 0 && (h.unless == h.also || h.unless == primary))
                || (h.talk > 0) + (h.use > 0) + (h.step > 0) > 1 || !valid(h.scene, scenes)
                || !valid(h.slot, scene::eventSlots) || !valid(h.to, scenes)
                || (h.slot >= 0 && (h.scene < 0 || primary < 0)) || !valid(h.have, items) || !valid(h.missing, items)
                || !valid(h.party, roles) || !valid(h.absent, roles) || (h.have >= 0 && h.have == h.missing)
                || (h.party >= 0 && h.party == h.absent) || h.attackBelow < -1 || h.ethicsBelow < -1
                || !valid(h.heldBooks, int(books_.size()) + 1))
                throw std::runtime_error(std::format("Invalid guide rule {} in {}", i + 1, file));
        }
    }

    // The initial D table identifies patrons who began on the same dialogue
    // and the book stands whose item handlers disappear after placement.
    const auto initial = readBinaryVector<scene::EventRecord>(content.appPath + "save/alldef.grp");
    if (initial.size() != size_t(scenes) * scene::eventSlots)
        throw std::runtime_error("Guide needs the initial Dragon event table");
    itemChecks_.assign(scripts, -1);
    using Patrons = std::pair<int, std::set<int>>;
    std::map<int, std::set<Patrons>> candidates;
    std::map<int, std::vector<std::pair<int, int>>> stands;
    for (int id = 0; id < scripts; ++id)
    {
        std::map<std::pair<int, int>, std::set<int>> writes;
        std::set<int> rewards;
        int used = -1, consumed = -1, picture = -1;
        for (int offset = 0;; offset += inspection::maxPageSize)
        {
            const auto page = inspectScript(game, id, offset, inspection::maxPageSize);
            if (offset == 0) itemChecks_[id] = consumedAtEntry(page);
            for (const auto& op : page.instructions)
            {
                const auto& a = op.args;
                if ((op.opcode == event::GiveItem || op.opcode == event::ChangeInventory) && a[1] > 0 && isBook(a[0]))
                {
                    books_[a[0] - first].grants.push_back({ id, op.pc });
                    rewards.insert(a[0]);
                }
                if (op.pc == 0 && op.opcode == event::IfUsingItem) itemChecks_[id] = used = a[0];
                if (op.opcode == event::ChangeInventory && a[1] == -1) consumed = a[0];
                // Track absolute talk replacements and relative script advances.
                if (op.opcode == event::EditEvent)
                {
                    const auto fields = event::editFields(a);
                    const int frame = fields[scene::EventPicture];
                    if (a[0] == event::currentTarget && a[1] == event::currentTarget
                        && fields[scene::EventItemScript] == 0 && frame > 0 && frame == fields[scene::EventLastFrame]
                        && frame == fields[scene::EventFirstFrame])
                        picture = frame;
                    if (fields[scene::EventTalkScript] <= 0) continue;
                }
                else if (op.opcode != event::OffsetScripts || a[2] <= 0)
                    continue;
                if (a[0] < 0 || a[0] >= scenes || a[1] < 0 || a[1] >= scene::eventSlots) continue;
                const int talk = initial[a[0] * scene::eventSlots + a[1]][scene::EventTalkScript];
                if (talk > 0) writes[{ a[0], talk }].insert(a[1]);
            }
            if (offset + inspection::maxPageSize >= page.total) break;
        }
        if (isBook(used) && used == consumed && picture > 0)
            for (int i = 0; i < int(initial.size()); ++i)
                if (initial[i][scene::EventItemScript] == id) stands[used].emplace_back(i, picture);
        for (int reward : rewards)
            for (const auto& [group, slots] : writes)
                if (slots.size() >= 2) candidates[reward].emplace(group.first, slots);
    }
    for (const auto& [item, locations] : stands)
    {
        if (locations.size() != 1) continue;
        const auto& [index, picture] = locations.front();
        auto& book = books_[item - first];
        book.standScene = index / scene::eventSlots;
        book.standSlot = index % scene::eventSlots;
        book.placedPicture = picture;
    }
    for (const auto& [reward, groups] : candidates)
    {
        if (groups.size() != 1) continue;
        const auto& [scene, slots] = *groups.begin();
        auto& book = books_[reward - first];
        book.rumourScene = scene;
        book.rumourSlots.assign(slots.begin(), slots.end());
    }
}

std::vector<GuideEntry> DragonGuide::entries(const GameView& game) const
{
    const auto& state = game.state.campaign;
    const auto places = openPlaces(game);
    int heldBooks = 0;
    for (int i = 0; i < int(books_.size()); ++i)
        if (game.state.campaign.itemQuantity(game.content.novelBook + i) > 0) ++heldBooks;
    std::vector<GuideEntry> entries;

    // Record only mapped triggers, not stray D records. A script can be
    // installed at several locations, e.g. the three treasure caves.
    struct Trigger
    {
        int scene, slot, channel, script;
    };

    std::vector<Trigger> triggers;
    GuideEntry general{ 0, "江湖行記" };
    std::string standLocation;
    for (const auto& [scene, where] : places)
        for (int slot = 0; slot < scene::eventSlots; ++slot)
        {
            const auto& event = state.sceneEvents[scene][slot];
            if (!bound(state, scene, slot)) continue;
            for (int channel = scene::EventTalkScript; channel <= scene::EventStepScript; ++channel)
                if (event[channel] > 0) triggers.push_back({ scene, slot, channel, event[channel] });
            const int script = event[scene::EventItemScript];
            if (script <= 0 || script >= int(itemChecks_.size())) continue;
            const int id = itemChecks_[script];
            if (id < 0 || id >= state.itemCount || id == game.content.moneyId
                || game.state.campaign.itemQuantity(id) <= 0)
                continue;
            const auto& item = state.items[id];
            if (item.ItemType != ItemCategory::Story || item.Unknown7 > 0) continue;
            const int book = id - game.content.novelBook;
            if (book >= 0 && book < int(books_.size()) && books_[book].standScene == scene
                && books_[book].standSlot == slot)
            {
                standLocation = where;
                continue;
            }
            general.itemUses.push_back({ cp950toutf8(item.Name, sizeof(item.Name)), where });
        }
    const auto active = [&](int script)
    {
        return std::ranges::contains(triggers, script, &Trigger::script);
    };
    auto advise = [&](GuideEntry& entry)
    {
        for (const auto& h : hints_)
        {
            if (h.book != entry.book) continue;
            // A mapped event can sit behind both scenery and a blocking event.
            // Use the movement query for doors and the script's own picture test for flags.
            if (std::ranges::any_of(h.passable,
                    [&](const auto& tile)
                    {
                        return !places.contains(tile.scene) || !sceneTilePassable(game, tile.scene, tile.x, tile.y);
                    }))
                continue;
            if (h.picture && !eventShowsPicture(game.state, h.picture->scene, h.picture->slot, h.picture->id)) continue;
            // Book routes are always browsable. Only shared discoveries can have gated pages.
            if (!h.page.empty())
            {
                entry.pages.push_back({ h.page, h.steps });
                continue;
            }
            const auto& current = h.side ? entry.sideHint : entry.hint;
            if ((!current.empty() && !h.after) || h.after != (entry.held || entry.placed)
                || (h.also > 0 && !active(h.also)) || (h.unless > 0 && active(h.unless))
                || (h.heldBooks >= 0 && heldBooks != h.heldBooks)
                || (h.have >= 0 && game.state.campaign.itemQuantity(h.have) <= 0)
                || (h.missing >= 0 && game.state.campaign.itemQuantity(h.missing) > 0)
                || (h.party >= 0 && !game.state.campaign.isPartyMember(h.party))
                || (h.absent >= 0 && game.state.campaign.isPartyMember(h.absent))
                || (h.attackBelow >= 0 && state.roles[0].Attack >= h.attackBelow)
                || (h.ethicsBelow >= 0 && state.roles[0].Ethics >= h.ethicsBelow))
                continue;
            int scene = h.scene;
            const int script = std::max({ h.talk, h.use, h.step });
            if (script > 0)
            {
                const int channel = h.talk > 0 ? 2 : h.use > 0 ? 3 : 4;
                const auto it = std::ranges::find_if(triggers,
                    [&](const Trigger& t)
                    {
                        return t.channel == channel && t.script == script && (scene < 0 || t.scene == scene)
                            && (h.slot < 0 || t.slot == h.slot);
                    });
                if (it == triggers.end()) continue;
                scene = it->scene;
            }
            if (scene >= 0 && !places.contains(scene)) continue;
            const int to = h.to >= 0 ? h.to : scene;
            if (to >= 0 && !places.contains(to)) continue;
            if (h.side)
            {
                entry.sideHint = h.text;
                continue;
            }
            // Independent optional rewards can remain available together.
            if (!entry.hint.empty())
            {
                entry.pages.push_back({ to < 0 ? "後續提示" : "後續  ·  " + places.at(to), { h.text } });
                continue;
            }
            if (to >= 0) entry.destination = places.at(to);
            entry.hint = h.text;
        }
    };
    advise(general);
    if (general.hint.empty() && !standLocation.empty())
    {
        general.destination = standLocation;
        general.hint = "把天書放上書架。";
    }
    if (!general.hint.empty() || !general.sideHint.empty() || !general.itemUses.empty() || !general.pages.empty())
        entries.push_back(std::move(general));
    for (int i = 0; i < int(books_.size()); ++i)
    {
        const int id = game.content.novelBook + i;
        if (id >= state.itemCount) break;
        const auto& book = books_[i];
        GuideEntry entry{ id, cp950toutf8(state.items[id].Name, sizeof(state.items[id].Name)) };
        entry.held = game.state.campaign.itemQuantity(id) > 0;
        if (book.standScene >= 0 && book.standScene < state.sceneAmount)
        {
            const auto& stand = state.sceneEvents[book.standScene][book.standSlot];
            entry.placed = stand[scene::EventItemScript] == 0 && stand[scene::EventPicture] == book.placedPicture
                && stand[scene::EventLastFrame] == book.placedPicture
                && stand[scene::EventFirstFrame] == book.placedPicture;
        }
        advise(entry);
        if (!entry.held && !entry.placed)
        {
            readRumour(game, book, entry);
            if (entry.hint.empty())
                for (const auto& grant : book.grants)
                {
                    const auto t = std::ranges::find(triggers, grant.script, &Trigger::script);
                    if (t == triggers.end()) continue;
                    entry.hint = requirements(game, grant, t->channel);
                    if (entry.hint.empty()) continue;
                    entry.inferred = true;
                    entry.destination = places.at(t->scene);
                    break;
                }
        }
        entries.push_back(std::move(entry));
    }
    return entries;
}
}    // namespace kysppc::mods
