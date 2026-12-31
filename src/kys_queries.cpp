#include "kys_queries.h"
#include "kys_campaign.h"
#include "kys_rule_execution.h"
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

void seekMovement(BattleStateView state, BattleSelection& result, int x, int y, int step, int myteam)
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

std::vector<int> inventorySlots(const GameStateView& state, int itemType)
{
    std::vector<int> result;
    for (int slot = 0; slot < static_cast<int>(state.campaign.inventory.size()); ++slot)
    {
        const auto& entry = state.campaign.inventory[slot];
        if (entry.Number >= 0 && entry.Number < state.campaign.itemCount && entry.Amount > 0
            && (itemType == 100 || state.campaign.items[entry.Number].ItemType == itemType))
            result.push_back(slot);
    }
    return result;
}

std::vector<BattleAutoMode> battleAutoModeChoices(BattleStateView state)
{
    std::vector<BattleAutoMode> result;
    for (int actor = 0; actor < state.battle.battleRoleCount; ++actor)
        if (state.battle.battleRoles[actor].Team == 0 && !state.battle.battleRoles[actor].Dead)
            result.push_back({ actor, state.battle.battleRoles[actor].AutoMode });
    return result;
}

std::vector<int> learnedMagicSlots(const GameStateView& state, int role)
{
    std::vector<int> result;
    if (role < 0 || role >= state.campaign.roleCount) return result;
    for (int slot = 0; slot < 10; ++slot)
        if (state.campaign.roles[role].Magic[slot] > 0
            && state.campaign.roles[role].Magic[slot] < state.campaign.magicCount)
            result.push_back(slot);
    return result;
}

WorldStepEvaluation evaluateWorldStep(const ExplorationView& game, int x, int y)
{
    if (x <= 0 || x >= 479 || y <= 0 || y >= 479) { return { false, game.state.exploration.inShip }; }
    int16_t inShip = game.state.exploration.inShip;
    bool result = (game.content.buildX[x][y] == 0);
    if (game.content.earth[x][y] == 838 || (game.content.earth[x][y] >= 612 && game.content.earth[x][y] <= 670))
    {
        result = false;
    }
    if ((game.content.earth[x][y] >= 358 && game.content.earth[x][y] <= 362)
        || (game.content.earth[x][y] >= 506 && game.content.earth[x][y] <= 670)
        || (game.content.earth[x][y] >= 1016 && game.content.earth[x][y] <= 1022))
    {
        inShip = 1;
    }
    else
    {
        inShip = 0;
    }
    return { mods::active(game).worldStepPassable(result, inShip), inShip };
}

bool worldPathTilePassable(const ExplorationView& game, int x, int y)
{
    if (x <= 0 || x >= 479 || y <= 0 || y >= 479) return false;
    const auto& c = game.content;
    if (game.derived.entrance[x][y] >= 0) return false;
    int terrain = 0;
    if (c.buildX[x][y] > 0 || (c.surface[x][y] >= 1692 && c.surface[x][y] <= 1700) || c.earth[x][y] == 838
        || (c.earth[x][y] >= 612 && c.earth[x][y] <= 670))
        terrain = 1;
    else if ((c.earth[x][y] >= 358 && c.earth[x][y] <= 362) || (c.earth[x][y] >= 506 && c.earth[x][y] <= 670)
        || (c.earth[x][y] >= 1016 && c.earth[x][y] <= 1022))
    {
        // Preserve native path planning's ship-coordinate convention.
        if (x == game.state.exploration.shipY && y == game.state.exploration.shipX)
            terrain = 4;
        else
        {
            const int surface = c.surface[x][y] / 2;
            terrain = (surface >= 863 && surface <= 872) || (surface >= 852 && surface <= 854)
                    || (surface >= 858 && surface <= 860) ?
                0 :
                5;
        }
    }
    return mods::active(game).worldPathTilePassable(terrain, game.state.exploration.inShip == 1);
}

bool canSteerOnWorld(const ExplorationView& game, int x, int y)
{
    if (x <= 0 || x >= 479 || y <= 0 || y >= 479) return false;
    const int entrance = game.derived.entrance[x][y];
    if (entrance < 0) return worldPathTilePassable(game, x, y);
    // A locked doorway on ordinary walkable ground is still a legal step.
    return checkCanEnter(game, entrance) || evaluateWorldStep(game, x, y).passable;
}

bool checkCanEnter(const ExplorationView& game, int snum)
{
    if (snum < 0 || snum >= game.state.campaign.sceneAmount) { return false; }
    if (game.state.campaign.scenes[snum].EnCondition == 0) { return true; }
    if (game.state.campaign.scenes[snum].EnCondition == 2)
    {
        for (int role : game.state.campaign.teamList)
        {
            if (role >= 0 && game.state.campaign.roles[role].Speed > 70) { return true; }
        }
    }
    return false;
}

bool sceneTilePassable(const ExplorationView& game, int id, int x, int y)
{
    if (id < 0 || id >= game.state.campaign.sceneAmount || !scene::valid(x, y)) return false;
    const auto& tiles = game.state.campaign.sceneTiles[id];
    const auto& objects = game.state.campaign.sceneEvents[id];
    const int building = tiles[scene::Building][x][y], event = tiles[scene::Event][x][y];
    bool result = !building && (size_t(event) >= std::size(objects) || objects[event][scene::EventBlocking] != 1);
    // 地面类型检查
    const int ground = tiles[scene::Ground][x][y];
    if ((ground >= 358 && ground <= 362) || ground == 522 || ground == 1022 || (ground >= 1324 && ground <= 1330)
        || ground == 1348)
    {
        result = false;
    }
    return mods::active(game).sceneTilePassable(building, result);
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
    BattleStateView state, int bx1, int by1, int ax1, int ay1, int mode, int step, int range)
{
    BattleEffectMask result;
    if (!scene::valid(bx1, by1) || !scene::valid(ax1, ay1)) return result;
    switch (mode)
    {
    case 0:    // 单点
        result.cells[ax1][ay1] = 1;
        break;
    case 3:    // 范围 (以Ax,Ay为中心, range为半径)
        // The delay words are script-visible. Derive their visual variation
        // without depending on frontend playback or advancing gameplay RNG.
        for (int i1 = std::max(ax1 - range, 0); i1 <= std::min(ax1 + range, scene::last); i1++)
        {
            for (int i2 = std::max(ay1 - range, 0); i2 <= std::min(ay1 + range, scene::last); i2++)
            {
                result.cells[i1][i2] = (abs(i1 - bx1) + abs(i2 - by1))
                    + static_cast<int>((static_cast<uint32_t>(i1 * 73856093u) ^ static_cast<uint32_t>(i2 * 19349663u)
                                           ^ static_cast<uint32_t>(bx1 * 83492791u)
                                           ^ static_cast<uint32_t>(by1 * 2654435761u) ^ state.random)
                        % 24)
                    + 1;
            }
        }
        break;
    case 1:
    {    // 线
        int i = 1;
        int i1 = (ax1 > bx1) ? 1 : (ax1 < bx1) ? -1 : 0;
        int i2 = (ay1 > by1) ? 1 : (ay1 < by1) ? -1 : 0;
        if (i1 > 0) { step = std::min(scene::last - bx1, step); }
        if (i2 > 0) { step = std::min(scene::last - by1, step); }
        if (i1 < 0) { step = std::min(bx1, step); }
        if (i2 < 0) { step = std::min(by1, step); }
        if (i1 == 0 && i2 == 0) { step = 0; }
        while (i <= step)
        {
            result.cells[bx1 + i1 * i][by1 + i2 * i] = i * 2;
            i++;
        }
    }
    break;
    case 2:    // 十字 (以Bx,By为中心)
        for (int i1 = std::max(bx1 - step, 0); i1 <= std::min(bx1 + step, scene::last); i1++)
        {
            result.cells[i1][by1] = abs(i1 - bx1) * 2;
        }
        for (int i2 = std::max(by1 - step, 0); i2 <= std::min(by1 + step, scene::last); i2++)
        {
            result.cells[bx1][i2] = abs(i2 - by1) * 2;
        }
        break;
    }
    return result;
}

namespace
{
std::vector<PartyMemberChoice> partyMembers(const ExplorationView& game)
{
    std::vector<PartyMemberChoice> result;
    for (int slot = 0; slot < 6; ++slot)
    {
        const int role = game.state.campaign.teamList[slot];
        if (role >= 0 && role < game.state.campaign.roleCount)
            result.push_back({ slot, role, roleDisplayName(game, role) });
    }
    return result;
}
}

ActionResult evaluateItemUse(const ExplorationView& game, int item)
{
    auto availability = evaluateExplorationAction(game);
    if (!availability.accepted) return availability;
    if (item < 0 || item >= game.state.campaign.itemCount || game.campaign.itemQuantity(item) <= 0)
        return rejectAction("Item is not owned");
    return { };
}

ItemUseChoices queryItemUse(const ExplorationView& game, int item)
{
    ItemUseChoices result;
    result.item = item;
    result.availability = evaluateItemUse(game, item);
    if (!result.availability.accepted) return result;
    const auto& s = game.state;
    const auto& record = game.state.campaign.items[item];
    result.type = record.ItemType;
    if (result.type < 0 || result.type > 4)
    {
        result.availability = rejectAction("Unknown item type");
        return result;
    }
    result.needsRecipient = result.type >= 1 && result.type <= 3;
    result.requiresReplacement = (result.type == 1 || result.type == 2) && record.User >= 0;
    if (result.requiresReplacement && record.User >= game.state.campaign.roleCount)
    {
        result.availability = rejectAction("Item has an invalid current user");
        return result;
    }
    for (const auto& member : partyMembers(game))
        if (result.needsRecipient)
        {
            auto eligibility = result.type == 3 || game.campaign.canEquip(member.role, item) ?
                ActionResult{ } :
                rejectAction("Role does not meet item requirements");
            const int slot = record.EquipType == 1 ? 1 : 0;
            if ((result.type == 1
                    && game.state.campaign.roles[member.role].Equip[slot] >= game.state.campaign.itemCount)
                || (result.type == 2
                    && game.state.campaign.roles[member.role].PracticeBook >= game.state.campaign.itemCount))
                eligibility = rejectAction("Role has an invalid assigned item");
            const bool transformation = eligibility.accepted && result.type != 3 && (item == 78 || item == 93)
                && game.state.campaign.roles[member.role].Sexual != 2;
            result.recipients.push_back({ member, std::move(eligibility), transformation });
        }
    if (result.type == 0)
    {
        if (record.Unknown7 > 0)
            result.script = record.Unknown7;
        else if (game.state.control.location == 1)
        {
            constexpr int dx[]{ -1, 0, 0, 1 }, dy[]{ 0, 1, -1, 0 };
            if (game.state.exploration.sceneFacing < 0 || game.state.exploration.sceneFacing > 3)
            {
                result.availability = rejectAction("Invalid facing");
                return result;
            }
            const int x = game.state.exploration.sceneX + dx[game.state.exploration.sceneFacing],
                      y = game.state.exploration.sceneY + dy[game.state.exploration.sceneFacing];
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

ActionResult evaluateItemUse(const ExplorationView& game, const UseItemAction& action)
{
    const auto choices = queryItemUse(game, action.item);
    if (!choices.availability.accepted) return choices.availability;
    if (!choices.needsRecipient) return { };
    const auto recipient = std::find_if(choices.recipients.begin(), choices.recipients.end(),
        [&](const auto& entry)
        {
            return entry.member.role == action.recipient;
        });
    if (recipient == choices.recipients.end()) return rejectAction("Choose a party member as recipient");
    if (!recipient->eligibility.accepted) return recipient->eligibility;
    if (choices.requiresReplacement && !action.replaceExisting)
        return rejectAction("Confirm replacing the item's current user");
    if (recipient->requiresTransformation && !action.acceptTransformation)
        return rejectAction("Confirm the required character transformation");
    return { };
}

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
