#include "kys_queries.h"
#include "kys_content.h"
#include "kys_item_fields.h"
#include "kys_view.h"
#include "kys_text.h"
#include "mods/mod.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace kysppc
{

bool battleTerrainPassable(BattleStateView state, int x, int y)
{
    if (!scene::valid(x, y) || state.battle.battleField[scene::Building][x][y] > 0) return false;
    const int ground = state.battle.battleField[scene::Ground][x][y] / 2;
    return !((ground >= 179 && ground <= 190) || ground == 261 || ground == 511 || (ground >= 224 && ground <= 232)
        || (ground >= 662 && ground <= 674));
}

namespace
{
int signof(int value) { return (value > 0) - (value < 0); }

void seekMovement(BattleStateView state, BattleSelection& result, int x, int y, int step, BattleTeam myteam)
{
    // Pascal movement rules: water and living actors block movement; entering
    // enemy adjacency ends a route. Subsequent moves retain the first range.
    struct QNode
    {
        int x, y, s;
    };

    std::vector<QNode> queue;
    queue.push_back({ x, y, 0 });
    result.distance[x][y] = 0;
    for (size_t head = 0; head < queue.size(); ++head)
    {
        const auto cur = queue[head];
        if (cur.s >= step) break;
        TPosition reachable[std::size(battle::stepOffsets)];
        int count = 0;
        bool besideEnemy = false;
        for (auto [dx, dy] : battle::stepOffsets)
        {
            const int nx = cur.x + dx, ny = cur.y + dy;
            if (!scene::valid(nx, ny)) continue;
            if (result.distance[nx][ny] < 0 && battleTerrainPassable(state, nx, ny))
            {
                const int id = state.battle.actorAt(nx, ny);
                if (id >= 0 && !state.battle.battleRoles[id].Dead)
                    besideEnemy |= state.battle.battleRoles[id].Team != myteam;
                else if (result.initialRange[nx][ny] >= 0)
                    reachable[count++] = { nx, ny };
            }
            for (auto [ox, oy] : battle::stepOffsets)
            {
                const int ex = nx + ox, ey = ny + oy;
                // Retain Pascal's adjacency-marker bounds while avoiding its
                // possible write outside the field for an invalid neighbor.
                if (unsigned(ex) >= scene::last || unsigned(ey) >= scene::last) continue;
                const int id = state.battle.actorAt(ex, ey);
                if (id >= 0 && !state.battle.battleRoles[id].Dead && state.battle.battleRoles[id].Team != myteam)
                {
                    result.adjacent[nx][ny] = 1;
                    break;
                }
            }
        }
        if (besideEnemy && cur.s != 0) continue;
        for (int i = 0; i < count; ++i)
        {
            const auto [nx, ny] = reachable[i];
            result.distance[nx][ny] = cur.s + 1;
            queue.push_back({ nx, ny, cur.s + 1 });
        }
    }
}
}

BattleSelection buildBattleSelection(BattleStateView state, int actor, BattleSelectionMode mode, int step)
{
    BattleSelection result;
    for (auto& row : result.distance) std::ranges::fill(row, -1);
    if (actor < 0 || actor >= state.battle.battleRoleCount) return result;
    const auto& role = state.battle.battleRoles[actor];
    if (!scene::valid(role.X, role.Y)) return result;
    if (mode == BattleSelectionMode::Movement)
    {
        if (role.Acted != 0)
            std::memcpy(
                result.initialRange, state.battle.battleField[battle::InitialRange], sizeof(result.initialRange));
        seekMovement(state, result, role.X, role.Y, step, role.Team);
        if (role.Acted == 0) std::memcpy(result.initialRange, result.distance, sizeof(result.initialRange));
    }
    else
    {
        for (int x = 0; x < scene::side; ++x)
            for (int y = 0; y < scene::side; ++y)
                if (mode == BattleSelectionMode::TargetInRange ? std::abs(x - role.X) + std::abs(y - role.Y) <= step :
                                                                 state.battle.actorAt(x, y) >= 0)
                    result.distance[x][y] = 0;
    }
    return result;
}

std::vector<int> inventorySlots(const CampaignData& campaign, std::optional<ItemCategory> category)
{
    std::vector<int> result;
    for (int slot = 0; slot < static_cast<int>(campaign.inventory.size()); ++slot)
    {
        const auto& entry = campaign.inventory[slot];
        if (entry.Number >= 0 && entry.Number < campaign.itemCount && entry.Amount > 0
            && (!category || campaign.items[entry.Number].ItemType == *category))
            result.push_back(slot);
    }
    return result;
}

std::vector<BattleAutoMode> battleAutoModeChoices(BattleStateView state)
{
    std::vector<BattleAutoMode> result;
    for (int actor = 0; actor < state.battle.battleRoleCount; ++actor)
        if (state.battle.battleRoles[actor].Team == BattleTeam::Party && !state.battle.battleRoles[actor].Dead)
            result.push_back({ actor, state.battle.battleRoles[actor].AutoMode });
    return result;
}

std::vector<int> learnedMagicSlots(const GameStateView& state, int role)
{
    std::vector<int> result;
    if (role < 0 || role >= state.campaign.roleCount) return result;
    for (int slot = 0; slot < magicSlots; ++slot)
        if (state.campaign.roles[role].Magic[slot] > 0
            && state.campaign.roles[role].Magic[slot] < state.campaign.magicCount)
            result.push_back(slot);
    return result;
}

namespace
{
bool blockedWorldGround(int tile) { return tile == 838 || (tile >= 612 && tile <= 670); }

bool worldWater(int tile)
{ return (tile >= 358 && tile <= 362) || (tile >= 506 && tile <= 670) || (tile >= 1016 && tile <= 1022); }
}

WorldStepEvaluation evaluateWorldStep(const ExplorationView& game, int x, int y)
{
    if (!world::interior(x, y)) return { false, game.state.exploration.inShip };
    const int ground = game.content.earth[x][y];
    return { game.content.buildX[x][y] == 0 && !blockedWorldGround(ground), int16_t(worldWater(ground)) };
}

bool worldTilePassable(const ExplorationView& game, int x, int y) { return evaluateWorldStep(game, x, y).passable; }

bool worldPathTilePassable(const ExplorationView& game, int x, int y)
{
    if (!world::interior(x, y) || game.state.exploration.entrance[x][y] >= 0) return false;
    // Click paths also avoid these surface tiles. Both land and water can be routed over.
    const int surface = game.content.surface[x][y];
    return game.content.buildX[x][y] <= 0 && !blockedWorldGround(game.content.earth[x][y])
        && !(surface >= 1692 && surface <= 1700);
}

std::optional<TPosition> worldWalkTarget(const ExplorationView& game, TPosition tile)
{
    if (!world::valid(tile.x, tile.y)) return std::nullopt;
    const auto& entrances = game.state.exploration.entrance;
    const auto& map = game.content;
    const int bx = map.buildX[tile.x][tile.y], by = map.buildY[tile.x][tile.y];
    if (by <= 0 || entrances[tile.x][tile.y] >= 0) return tile;
    if (!world::valid(bx, by)) return std::nullopt;

    // A click on a building can land up to three tiles behind its anchor.
    // Ignore doors on adjacent buildings even when their footprints overlap.
    constexpr int reach = 3;
    for (int x = std::max(0, bx - reach); x <= bx; ++x)
        for (int y = std::max(0, by - reach); y <= by; ++y)
            if (entrances[x][y] >= 0 && map.buildX[x][y] == bx && map.buildY[x][y] == by) return TPosition{ x, y };
    return TPosition{ bx, by };
}

bool canSteerOnWorld(const ExplorationView& game, int x, int y)
{
    if (!world::interior(x, y)) return false;
    const int entrance = game.state.exploration.entrance[x][y];
    if (entrance < 0) return worldPathTilePassable(game, x, y);
    // A locked doorway on ordinary walkable ground is still a legal step.
    return checkCanEnter(game, entrance) || evaluateWorldStep(game, x, y).passable;
}

bool checkCanEnter(const ExplorationView& game, int snum)
{
    if (snum < 0 || snum >= game.state.campaign.sceneAmount) { return false; }
    const auto& campaign = game.state.campaign;
    const auto access = campaign.scenes[snum].EnCondition;
    if (access != SceneAccess::SpeedGate) return access == SceneAccess::Open;

    constexpr int minimumSpeed = 71;
    return std::ranges::any_of(campaign.teamList,
        [&](int role)
        {
            return role >= 0 && role < campaign.roleCount && campaign.roles[role].Speed >= minimumSpeed;
        });
}

bool sceneTilePassable(const ExplorationView& game, int id, int x, int y)
{
    if (id < 0 || id >= game.state.campaign.sceneAmount || !scene::valid(x, y)) return false;
    const auto& tiles = game.state.campaign.sceneTiles[id];
    const auto& objects = game.state.campaign.sceneEvents[id];
    const int building = tiles[scene::Building][x][y], event = tiles[scene::Event][x][y];
    if (building || (size_t(event) < std::size(objects) && objects[event][scene::EventBlocking] == 1)) return false;
    const int ground = tiles[scene::Ground][x][y];
    return !((ground >= 358 && ground <= 362) || ground == 522 || ground == 1022 || (ground >= 1324 && ground <= 1330)
        || ground == 1348);
}

bool canWalkInScene(const ExplorationView& game, int x, int y)
{ return sceneTilePassable(game, game.state.exploration.currentScene, x, y); }

bool canWalkInScene(const ExplorationView& game, int x1, int y1, int x, int y)
{
    if (!canWalkInScene(game, x, y) || !scene::valid(x1, y1)) return false;
    const auto& elevation = game.state.campaign.sceneTiles[game.state.exploration.currentScene][scene::Elevation];
    return abs(elevation[x][y] - elevation[x1][y1]) <= 10;
}

BattleEffectMask buildBattleEffectMask(
    uint32_t seed, BattlePosition origin, BattlePosition aim, AttackArea area, int range, int radius)
{
    BattleEffectMask result;
    if (!scene::valid(origin.x, origin.y) || !scene::valid(aim.x, aim.y)) return result;
    // Lines and crosses have the same delay per tile and exclude the caster.
    auto trace = [&](int dx, int dy)
    {
        if (!dx && !dy) return;
        for (int step = 1; step <= range; ++step)
        {
            const int x = origin.x + dx * step, y = origin.y + dy * step;
            if (!scene::valid(x, y)) break;
            result.cells[x][y] = step * 2;
        }
    };
    switch (area)
    {
    case AttackArea::Point: result.cells[aim.x][aim.y] = 1; break;
    case AttackArea::Line: trace(std::clamp(aim.x - origin.x, -1, 1), std::clamp(aim.y - origin.y, -1, 1)); break;
    case AttackArea::Cross:
        for (const auto direction : facing::offsets) trace(direction.x, direction.y);
        break;
    case AttackArea::Square:
        // These delay words are visible to scripts. Keep the coordinate hash
        // deterministic without consuming any of the campaign's random stream.
        for (int x = std::max(aim.x - radius, 0); x <= std::min(aim.x + radius, scene::last); ++x)
            for (int y = std::max(aim.y - radius, 0); y <= std::min(aim.y + radius, scene::last); ++y)
            {
                const uint32_t hash
                    = x * 73856093u ^ y * 19349663u ^ origin.x * 83492791u ^ origin.y * 2654435761u ^ seed;
                result.cells[x][y] = std::abs(x - origin.x) + std::abs(y - origin.y) + int(hash % 24) + 1;
            }
        break;
    }
    return result;
}

std::vector<PartyMemberChoice> partyMembers(RuleView game)
{
    std::vector<PartyMemberChoice> result;
    for (int slot = 0; slot < std::ssize(game.campaign.teamList); ++slot)
    {
        const int role = game.campaign.teamList[slot];
        if (role >= 0 && role < game.campaign.roleCount) result.push_back({ slot, role, roleDisplayName(game, role) });
    }
    return result;
}

ItemUseChoices queryItemUse(const ExplorationView& game, int item)
{
    ItemUseChoices result;
    result.item = item;
    result.availability = evaluateExplorationAction(game);
    if (!result.availability.accepted) return result;
    const auto& campaign = game.state.campaign;
    if (item < 0 || item >= campaign.itemCount || campaign.itemQuantity(item) <= 0)
    {
        result.availability = rejectAction("Item is not owned");
        return result;
    }
    const auto& record = campaign.items[item];
    result.type = record.ItemType;
    if (!isItemCategory(result.type))
    {
        result.availability = rejectAction("Unknown item type");
        return result;
    }
    const bool assign = isAssignable(result.type);
    result.needsRecipient = assign || result.type == ItemCategory::Consumable;
    result.requiresReplacement = assign && record.User >= 0;
    if (result.requiresReplacement && record.User >= campaign.roleCount)
    {
        result.availability = rejectAction("Item has an invalid current user");
        return result;
    }
    if (result.needsRecipient)
    {
        for (auto& member : partyMembers(game))
        {
            const auto& role = campaign.roles[member.role];
            ActionResult eligibility;
            if (assign && !campaign.canEquip(member.role, item))
                eligibility = rejectAction("Role does not meet item requirements");
            if (assign && assignedItem(role, record) >= campaign.itemCount)
                eligibility = rejectAction("Role has an invalid assigned item");
            const bool transformation = assign && eligibility.accepted
                && mods::active(game).requiresTransformation(item) && role.Sexual != transformedSex;
            result.recipients.push_back({ std::move(member), std::move(eligibility), transformation });
        }
    }
    if (result.type == ItemCategory::Story)
    {
        if (record.Unknown7 > 0)
            result.script = record.Unknown7;
        else if (game.state.control.location == GameLocation::Scene)
        {
            if (!facing::valid(game.state.exploration.sceneFacing))
            {
                result.availability = rejectAction("Invalid facing");
                return result;
            }
            const int x = game.state.exploration.sceneX + facing::offsets[game.state.exploration.sceneFacing].x,
                      y = game.state.exploration.sceneY + facing::offsets[game.state.exploration.sceneFacing].y;
            if (scene::valid(x, y))
            {
                const int id = game.state.exploration.currentScene;
                const int event = game.state.campaign.sceneTiles[id][scene::Event][x][y];
                const auto& objects = game.state.campaign.sceneEvents[id];
                if (size_t(event) < std::size(objects) && objects[event][scene::EventItemScript] >= 0)
                {
                    result.event = event;
                    result.script = objects[event][scene::EventItemScript];
                }
            }
        }
        if (result.script >= static_cast<int>(game.content.scriptOffsets.size()))
            result.availability = rejectAction("Item script is unavailable");
    }
    return result;
}

const ItemRecipientChoice* ItemUseChoices::recipient(int role) const
{
    for (const auto& choice : recipients)
        if (choice.member.role == role) return &choice;
    return nullptr;
}

ActionResult ItemUseChoices::validate(const UseItemAction& action) const
{
    if (item != action.item) return rejectAction("Item does not match selection");
    if (!availability.accepted) return availability;
    if (!needsRecipient) return { };
    const auto* choice = recipient(action.recipient);
    if (!choice) return rejectAction("Choose a party member as recipient");
    if (!choice->eligibility.accepted) return choice->eligibility;
    if (requiresReplacement && !action.replaceExisting)
        return rejectAction("Confirm replacing the item's current user");
    if (choice->requiresTransformation && !action.acceptTransformation)
        return rejectAction("Confirm the required character transformation");
    return { };
}

ActionResult evaluateItemUse(const ExplorationView& game, const UseItemAction& action)
{ return queryItemUse(game, action.item).validate(action); }

PartySkillChoices queryPartySkill(const ExplorationView& game, PartySkill skill)
{
    PartySkillChoices result{ evaluateExplorationAction(game) };
    if (skill < PartySkill::Medicine || skill > PartySkill::Detox)
        result.availability = rejectAction("Unknown party skill");
    if (result.availability.accepted) result.members = partyMembers(game);
    return result;
}

ActionResult evaluatePartySkill(const ExplorationView& game, const UsePartySkillAction& action)
{
    const auto choices = queryPartySkill(game, action.skill);
    if (!choices.availability.accepted) return choices.availability;
    auto contains = [&](int role)
    {
        return std::any_of(choices.members.begin(), choices.members.end(),
            [&](const auto& member)
            {
                return member.role == role;
            });
    };
    if (!contains(action.actor) || !contains(action.recipient))
        return rejectAction("Choose party members as actor and recipient");
    return { };
}

}    // namespace kysppc
