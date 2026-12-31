#include "kys_content.h"
#include "kys_item_fields.h"
#include "kys_queries.h"
#include "kys_save_slots.h"
#include "kys_view.h"
#include "kys_observation.h"
#include "kys_text.h"
#include "kys_event.h"
#include "kys_rules.h"
#include "kys_presentation_events.h"
#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace kysppc
{

namespace
{
void require(bool condition, const char* reason)
{
    if (!condition) throw std::runtime_error(reason);
}

void validatePage(int offset, int limit)
{
    if (offset < 0 || limit < 1 || limit > inspection::maxPageSize)
        throw std::runtime_error("Use offset >= 0 and limit 1.." + std::to_string(inspection::maxPageSize));
}

template <size_t Size> std::string recordName(const char (&field)[Size])
{ return cp950toutf8(field, static_cast<int>(std::find(field, field + Size, '\0') - field)); }

template <class Range> std::vector<int> fields(const Range& values) { return { std::begin(values), std::end(values) }; }

struct AreaDescription
{
    const char* shape;
    const char* targeting;
};

AreaDescription describeArea(AttackArea area)
{
    switch (area)
    {
    case AttackArea::Point: return { "point", "Point: aim a tile within Manhattan move_distance." };
    case AttackArea::Line:
        return { "cardinal_line", "Cardinal line: aim an adjacent direction tile; line length is move_distance." };
    case AttackArea::Cross:
        return { "self_cross",
            "Self-centered cross: four cardinal arms of length move_distance; diagonal tiles excluded. Omit x/y." };
    case AttackArea::Square:
        return { "target_square",
            "Square: aim within Manhattan move_distance; square radius is attack_distance around the aim tile." };
    }
    return { "unknown", "Unknown native attack area." };
}
}    // namespace

RoleObservation inspectRole(const GameView& game, int id, bool raw)
{
    require(id >= 0 && id < game.state.campaign.roleCount, "Invalid role ID");
    return inspectRole(game, id, game.state.campaign.roles[id], raw);
}

RoleObservation inspectRole(const GameView& game, int id, const TRole& role, bool raw)
{
    RoleObservation result{ id, roleDisplayName(game, id, role), role.Level, { role.CurrentHP, role.MaxHP },
        { role.CurrentMP, role.MaxMP }, role.MPType, role.PhyPower, role.Hurt, role.Poison, role.Attack, role.Defence,
        role.Speed, role.Ethics, role.Repute, role.Aptitude, role.Exp,
        { role.Equip[equipment::Weapon], role.Equip[equipment::Armor] }, role.PracticeBook, role.ExpForBook,
        { role.Medicine, role.MedPoi, role.UsePoi, role.DefPoi, role.Fist, role.Sword, role.Knife, role.Unusual,
            role.HidWeapon, role.Knowledge } };
    for (int slot = 0; slot < magicSlots; ++slot)
        if (role.Magic[slot] > 0 && role.Magic[slot] < game.state.campaign.magicCount)
            result.magic.push_back(
                { slot, role.Magic[slot], recordName(game.state.campaign.magics[role.Magic[slot]].Name),
                    magicLevel(role.MagLevel[slot]), role.MagLevel[slot] });
    if (raw)
    {
        result.data = fields(role.Data);
        const auto stored = recordName(role.Name);
        if (stored != result.name) result.stored_name = stored;
    }
    return result;
}

ActiveRulesObservation inspectActiveRules(const GameView& game)
{
    auto info = describeGameRules(game);
    return { info.profile, info.progression, info.combat, info.growthMode };
}

RulesObservation inspectRules(const GameView& game)
{
    auto info = describeGameRules(game);
    RulesObservation result{ info.profile, info.progression, info.combat, hasConfigurableGrowth(game) ? 3 : 2,
        game.content.maxLevel, game.content.maxHp, game.content.maxMp, game.content.maxPhysicalPower,
        info.cumulativeExperience ? "cumulative" : "deduct_per_level",
        info.batchGrowth ? "once_per_level_batch" : "once_per_level", game.content.minKnowledge, game.content.lifeHurt,
        game.content.poisonHurt };
    if (info.growth)
    {
        result.growth_mode = info.growthMode;
        result.xp_thresholds = fields(info.xpThresholds);
        result.hp_growth_factor = info.growth->hp;
        result.mp_growth_factor = info.growth->mp;
        result.attack_growth_factor = info.growth->attack;
        result.speed_growth_factor = info.growth->speed;
        result.defence_growth_factor = info.growth->defence;
    }
    result.level_stat_caps = info.levelStatCaps ? decltype(result.level_stat_caps)(*info.levelStatCaps) :
                                                  decltype(result.level_stat_caps)(fields(game.content.maxProList));
    result.scope = "Dragon DOS 1.2 character creation, progression and combat with documented fixes.";
    return result;
}

std::vector<InventoryEntry> inspectInventory(const GameView& game)
{
    std::vector<InventoryEntry> result;
    for (const auto& entry : game.state.campaign.inventory)
        if (entry.Number >= 0 && entry.Amount > 0)
            result.push_back({ entry.Number, recordName(game.state.campaign.items[entry.Number].Name), entry.Amount });
    return result;
}

BattleObservation inspectBattleState(const GameView& game)
{
    BattleObservation result{ game.state.battle.currentBattle, recordName(game.state.battle.battleRecord.Name),
        game.state.battle.battleRound, int(game.state.battle.battleResult), game.state.battle.battleRecord.ExpGot };
    for (int index = 0; index < game.state.battle.battleRoleCount; ++index)
    {
        const auto& actor = game.state.battle.battleRoles[index];
        const auto& role = game.state.campaign.roles[actor.rnum];
        result.actors.push_back({ index, actor.rnum, roleDisplayName(game, actor.rnum, role), int(actor.Team),
            { actor.X, actor.Y }, actor.Face, actor.Dead, role.CurrentHP, role.CurrentMP, role.PhyPower, role.Hurt,
            role.Poison, actor.Step });
    }
    return result;
}

BattleInspection inspectBattle(const GameView& game, int actor, int x, int y, int radius)
{
    require(game.state.control.location == GameLocation::Battle, "Battle inspection requires an active battle");
    require(actor >= 0 && actor < game.state.battle.battleRoleCount && !game.state.battle.battleRoles[actor].Dead,
        "Choose a living battle actor index");
    if (x == -1) x = game.state.battle.battleRoles[actor].X;
    if (y == -1) y = game.state.battle.battleRoles[actor].Y;
    require(scene::valid(x, y) && radius >= 0 && radius <= inspection::maxBattleRadius,
        "Battle coordinates/radius out of range");
    BattleInspection result{ };
    result.battle = inspectBattleState(game);
    result.actor = actor;
    result.role = inspectRole(game, game.state.battle.battleRoles[actor].rnum);
    result.center = { x, y };
    result.radius = radius;
    for (const auto& tile : reachableBattleTiles(game, actor))
        result.reachable.push_back({ tile.x, tile.y, tile.cost });
    for (int nx = std::max(0, x - radius); nx <= std::min(scene::last, x + radius); ++nx)
        for (int ny = std::max(0, y - radius); ny <= std::min(scene::last, y + radius); ++ny)
            result.tiles.push_back({ nx, ny, game.state.battle.battleField[scene::Ground][nx][ny],
                game.state.battle.battleField[scene::Building][nx][ny], game.state.battle.actorAt(nx, ny) });
    const auto& role = game.state.campaign.roles[game.state.battle.battleRoles[actor].rnum];
    for (int slot : learnedMagicSlots(game.state.campaign, game.state.battle.battleRoles[actor].rnum))
    {
        const auto& magic = game.state.campaign.magics[role.Magic[slot]];
        int level = magicLevel(role.MagLevel[slot]);
        auto rule = battleRules(game).inspectMagic(&role, magic, level);
        auto action = evaluateBattleAction(game, actor, { BattleAction::Attack, -1, -1, slot }, false);
        const auto area = describeArea(magic.AttAreaType);
        MagicActionObservation entry{ slot, role.Magic[slot], recordName(magic.Name), level, int(magic.AttAreaType),
            action.range, action.radius, action.mpCost, action.minimumStamina, action.available, action.reason,
            area.shape, area.targeting };
        if (rule.reportsEffectiveLevel)
        {
            entry.effective_level = rule.effectiveLevel;
            entry.mp_cost_uses_cached_hp_tier = rule.usesCachedTier;
        }
        result.magic.push_back(std::move(entry));
    }
    return result;
}

SceneObservation inspectScene(const GameView& game, int id, bool inactive, int x, int y)
{
    if (id == -1) id = game.state.exploration.currentScene;
    require(id >= 0 && id < game.state.campaign.sceneAmount, "Invalid scene ID");
    const auto& scene = game.state.campaign.scenes[id];
    SceneObservation result{ id, recordName(scene.Name), int(scene.EnCondition), checkCanEnter(game, id),
        { scene.EntranceX, scene.EntranceY }, { scene.MainEntranceY1, scene.MainEntranceX1 }, { }, scene.JumpScene,
        { scene.JumpX1, scene.JumpY1 }, { scene.JumpX2, scene.JumpY2 } };
    for (int index = 0; index < std::ssize(result.exits); ++index)
        result.exits[index] = { scene.ExitX[index], scene.ExitY[index] };
    for (int slot = 0; slot < scene::eventSlots; ++slot)
    {
        const auto& event = game.state.campaign.sceneEvents[id][slot];
        SceneEventObservation entry{ slot, { event[scene::EventX], event[scene::EventY] }, { },
            event[scene::EventBlocking], event[scene::EventTalkScript], event[scene::EventItemScript],
            event[scene::EventStepScript], event[scene::EventPicture] };
        if (!inactive && entry.talk <= 0 && entry.item <= 0 && entry.step <= 0 && entry.sprite <= 0) continue;
        for (int nx = 0; nx < scene::side; ++nx)
            for (int ny = 0; ny < scene::side; ++ny)
                if (game.state.campaign.sceneTiles[id][scene::Event][nx][ny] == slot) entry.tiles.push_back({ nx, ny });
        if (inactive) entry.raw = fields(event);
        result.events.push_back(std::move(entry));
    }
    if (x != -1 || y != -1)
    {
        require(scene::valid(x, y), "Tile coordinates must be 0..63");
        SceneTileObservation tile{ };
        tile.xy = { x, y };
        tile.data_xy = { y, x };
        tile.keyboard_passable = sceneTilePassable(game, id, x, y);
        for (int layer = 0; layer < scene::PlaneCount; ++layer)
            tile.layers[layer] = game.state.campaign.sceneTiles[id][layer][x][y];
        result.tile = std::move(tile);
    }
    return result;
}

WorldObservation inspectWorld(const GameView& game, int x, int y, int radius)
{
    if (x == -1) x = game.state.exploration.worldX;
    if (y == -1) y = game.state.exploration.worldY;
    require(world::valid(x, y) && radius >= 0 && radius <= inspection::maxWorldRadius,
        "World coordinates/radius out of range");
    WorldObservation result{ { x, y }, { y, x } };
    for (int nx = std::max(0, x - radius); nx <= std::min(world::last, x + radius); ++nx)
        for (int ny = std::max(0, y - radius); ny <= std::min(world::last, y + radius); ++ny)
            result.tiles.push_back({ { nx, ny }, { ny, nx }, game.content.earth[nx][ny], game.content.building[nx][ny],
                { game.content.buildX[nx][ny], game.content.buildY[nx][ny] }, game.state.exploration.entrance[nx][ny],
                worldTilePassable(game, nx, ny) });
    return result;
}

SearchObservation searchRecords(const GameView& game, const RecordQuery& query)
{
    validatePage(query.offset, query.limit);
    SearchObservation result{ { }, 0, query.offset, query.limit };
    int count = query.kind == RecordKind::Scene ? game.state.campaign.sceneAmount :
        query.kind == RecordKind::Item          ? game.state.campaign.itemCount :
        query.kind == RecordKind::Role          ? game.state.campaign.roleCount :
                                                  game.state.campaign.magicCount;
    for (int id = 0; id < count; ++id)
    {
        if (query.id >= 0 && id != query.id) continue;
        std::string name = query.kind == RecordKind::Scene ? recordName(game.state.campaign.scenes[id].Name) :
            query.kind == RecordKind::Item                 ? recordName(game.state.campaign.items[id].Name) :
            query.kind == RecordKind::Role                 ? roleDisplayName(game, id) :
                                                             recordName(game.state.campaign.magics[id].Name);
        if (!query.query.empty() && !name.contains(query.query)
            && (query.kind != RecordKind::Role
                || !recordName(game.state.campaign.roles[id].Name).contains(query.query)))
            continue;
        if (result.total++ < query.offset || result.results.size() >= query.limit) continue;
        if (query.id < 0)
        {
            result.results.emplace_back(RecordSummary{ id, name });
            continue;
        }
        if (query.kind == RecordKind::Role)
        {
            result.results.emplace_back(inspectRole(game, id, true));
            continue;
        }
        if (query.kind == RecordKind::Scene)
        {
            result.results.emplace_back(inspectScene(game, id));
            continue;
        }
        if (query.kind == RecordKind::Item)
        {
            const auto& item = game.state.campaign.items[id];
            ItemObservation entry{ id, name, recordName(item.Introduction), recordName(item.Name1), int(item.ItemType),
                game.state.campaign.itemQuantity(id), item.Magic, item.User, fields(item.Data) };
            for (unsigned char character : item.Name) entry.name_bytes.push_back(character);
            for (int role : game.state.campaign.teamList)
                if (role >= 0) entry.eligibility.push_back({ role, game.state.campaign.canEquip(role, id) });
            entry.requirements = { item.OnlyPracRole, item.NeedMPType, item.NeedMP, item.NeedAttack, item.NeedSpeed,
                item.NeedUsePoi, item.NeedMedicine, item.NeedMedPoi, item.NeedFist, item.NeedSword, item.NeedKnife,
                item.NeedUnusual, item.NeedHidWeapon, item.NeedAptitude };
            entry.practice = { item.NeedExp, item.NeedExpForItem, item.NeedMaterial, fields(item.GetItem),
                fields(item.NeedMatAmount) };
            for (const auto& effect : itemEffects)
                if (effect.item && item.*effect.item) entry.effects[effect.name] = item.*effect.item;
            result.results.emplace_back(std::move(entry));
        }
        else
        {
            const auto& magic = game.state.campaign.magics[id];
            const auto area = describeArea(magic.AttAreaType);
            MagicObservation entry{ id, name, fields(magic.Data), magic.MagicType, int(magic.HurtType),
                int(magic.AttAreaType), area.shape, area.targeting, magic.NeedMP, battle::attackStamina, magic.Poison };
            auto info = battleRules(game).inspectMagic(nullptr, magic, 1);
            if (info.staminaPerStrike) entry.stamina_cost_per_strike = info.staminaPerStrike;
            if (info.staminaPerAction) entry.stamina_cost_per_action = info.staminaPerAction;
            if (info.reportsEffectiveLevel) entry.mp_cost_uses_cached_hp_tier = info.usesCachedTier;
            for (int level = 0; level < magicLevels; ++level)
                entry.levels.push_back({ level + 1, magic.Attack[level], magic.MoveDistance[level],
                    magic.AttDistance[level], battleRules(game).inspectMagic(nullptr, magic, level + 1).mpCost,
                    magic.AddMP[level], magic.HurtMP[level] });
            result.results.emplace_back(std::move(entry));
        }
    }
    return result;
}

AuditObservation auditGameData(const GameView& game)
{
    AuditObservation result;
    for (int id = 0; id < game.state.campaign.itemCount; ++id)
    {
        auto name = recordName(game.state.campaign.items[id].Name);
        if (name.find_first_of("\r\n\t") != std::string::npos)
            result.item_name_control_characters.push_back({ id, name });
    }
    for (int scene = 0; scene < game.state.campaign.sceneAmount; ++scene)
    {
        int x = game.state.campaign.scenes[scene].EntranceX, y = game.state.campaign.scenes[scene].EntranceY;
        if (!scene::valid(x, y))
            result.entry_candidates.push_back(
                { scene, recordName(game.state.campaign.scenes[scene].Name), { x, y }, "out of bounds" });
        else if (!sceneTilePassable(game, scene, x, y))
            result.entry_candidates.push_back({ scene, recordName(game.state.campaign.scenes[scene].Name), { x, y },
                "entry tile blocked; investigate triggers and exits before classifying",
                game.state.campaign.sceneTiles[scene][scene::Building][x][y],
                game.state.campaign.sceneTiles[scene][scene::Event][x][y] });
        for (int slot = 0; slot < scene::eventSlots; ++slot)
            for (int trigger = scene::EventTalkScript; trigger <= scene::EventStepScript; ++trigger)
                if (game.state.campaign.sceneEvents[scene][slot][trigger]
                    >= static_cast<int>(game.content.scriptOffsets.size()))
                    result.invalid_script_references.push_back(
                        { scene, slot, trigger, game.state.campaign.sceneEvents[scene][slot][trigger] });
    }
    return result;
}

ScriptObservation inspectScript(const GameView& game, int id, int offset, int limit, bool includeText)
{
    require(id >= 0 && id < static_cast<int>(game.content.scriptOffsets.size()), "Invalid script ID");
    validatePage(offset, limit);
    const auto words = game.content.scriptWords(id);
    ScriptObservation result{ id, offset };
    for (int pc = 0; pc < static_cast<int>(words.size());)
    {
        const int opcode = words[pc], width = event::width(opcode);
        require(width > 0 && pc + width <= static_cast<int>(words.size()), "Malformed script instruction");
        if (result.total++ >= offset && result.instructions.size() < limit)
        {
            ScriptInstruction instruction{ pc, opcode, { words.begin() + pc + 1, words.begin() + pc + width } };
            if (opcode == event::Dialogue && includeText) instruction.text = readTalk(game.content, words[pc + 1]);
            result.instructions.push_back(std::move(instruction));
        }
        pc += width;
    }
    return result;
}

BattleTurnDecision inspectBattleTurn(const GameView& game, int actor)
{
    BattleTurnDecision result{ };
    result.actor = actor;
    result.title = "Battle " + std::to_string(game.state.battle.currentBattle) + " "
        + recordName(game.state.battle.battleRecord.Name) + " round " + std::to_string(game.state.battle.battleRound)
        + " actor " + roleDisplayName(game, game.state.battle.battleRoles[actor].rnum);
    for (auto [name, kind] :
        std::initializer_list<std::pair<const char*, BattleAction>>{ { "move", BattleAction::Move },
            { "attack", BattleAction::Attack }, { "poison", BattleAction::Poison }, { "detox", BattleAction::Detox },
            { "medicine", BattleAction::Medicine }, { "consume", BattleAction::Item }, { "wait", BattleAction::Wait },
            { "rest", BattleAction::Rest }, { "cancel", BattleAction::Cancel }, { "special", BattleAction::Special } })
    {
        auto info = evaluateBattleAction(game, actor, { kind }, false);
        result.actions.push_back({ name, info.available, info.reason, info.range, info.minimumStamina });
    }
    return result;
}

StateObservation observeGame(const GameView& game, bool loaded, bool debug)
{
    StateObservation result;
    result.loaded = loaded;
    result.save_availability = evaluateGameSave(game.state);
    result.debug_enabled = debug;
    if (!result.loaded) return result;
    result.where = int(game.state.control.location);
    result.scene = game.state.exploration.currentScene;
    result.scene_name = game.state.exploration.currentScene >= 0 ?
        cp950toutf8(game.state.campaign.scenes[game.state.exploration.currentScene].Name,
            sizeof(game.state.campaign.scenes[game.state.exploration.currentScene].Name)) :
        "";
    result.xy = game.state.control.location == GameLocation::World ?
        Coordinates{ game.state.exploration.worldX, game.state.exploration.worldY } :
        Coordinates{ game.state.exploration.sceneX, game.state.exploration.sceneY };
    result.data_xy = { result.xy[1], result.xy[0] };
    result.face = game.state.control.location == GameLocation::World ? game.state.exploration.worldFacing :
                                                                       game.state.exploration.sceneFacing;
    result.world_xy = { game.state.exploration.worldX, game.state.exploration.worldY };
    result.world_face = game.state.exploration.worldFacing;
    result.in_ship = game.state.exploration.inShip;
    result.ship_xy = { game.state.exploration.shipY, game.state.exploration.shipX };
    for (int role : game.state.campaign.teamList)
        if (role >= 0)
        {
            auto member = inspectRole(game, role);
            member.next_level_exp = nextLevelExperience(game, game.state.campaign.roles[role]);
            result.party.push_back(std::move(member));
        }
    result.inventory = inspectInventory(game);
    result.rng_state = game.state.random;
    result.active_rules = inspectActiveRules(game);
    if (game.state.control.location == GameLocation::Battle) result.battle = inspectBattleState(game);
    return result;
}

ChangeBaseline observeChangeBaseline(const GameView& game)
{
    ChangeBaseline result;
    for (int id = 0; id < game.state.campaign.roleCount; ++id)
        result.roles.emplace_back(
            std::begin(game.state.campaign.roles[id].Data), std::end(game.state.campaign.roles[id].Data));
    for (int id = 0; id < game.state.campaign.itemCount; ++id)
        result.quantities.push_back(game.state.campaign.itemQuantity(id));
    result.events.reserve(game.state.campaign.sceneAmount * scene::eventSlots);
    for (int id = 0; id < game.state.campaign.sceneAmount; ++id)
    {
        const auto& events = game.state.campaign.sceneEvents[id];
        result.events.insert(result.events.end(), std::begin(events), std::end(events));
    }
    return result;
}

StateChanges inspectChanges(const GameView& game, const ChangeBaseline& before)
{
    StateChanges result;
    for (int id = 0; id < game.state.campaign.itemCount && id < static_cast<int>(before.quantities.size()); ++id)
        if (game.state.campaign.itemQuantity(id) != before.quantities[id])
            result.items.push_back({ id, recordName(game.state.campaign.items[id].Name), before.quantities[id],
                game.state.campaign.itemQuantity(id), game.state.campaign.itemQuantity(id) - before.quantities[id] });
    for (int id = 0; id < game.state.campaign.roleCount && id < static_cast<int>(before.roles.size()); ++id)
    {
        RoleChange change{ id };
        for (int field = 0; field < static_cast<int>(std::size(game.state.campaign.roles[id].Data)); ++field)
            if (game.state.campaign.roles[id].Data[field] != before.roles[id][field])
                change.fields.push_back({ field, before.roles[id][field], game.state.campaign.roles[id].Data[field] });
        if (!change.fields.empty())
        {
            change.name = roleDisplayName(game, id);
            result.roles.push_back(std::move(change));
        }
    }
    for (int scene = 0; scene < game.state.campaign.sceneAmount; ++scene)
        for (int slot = 0; slot < scene::eventSlots; ++slot)
        {
            const auto& current = game.state.campaign.sceneEvents[scene][slot];
            const size_t index = scene * scene::eventSlots + slot;
            if (index < before.events.size() && before.events[index] != current)
                result.events.push_back({ scene, slot, fields(current) });
        }
    return result;
}

BattleEffect inspectBattleEffect(const GameView& game, const BattleCommandResolvedEvent& event)
{
    require(event.actor >= 0 && event.actor < static_cast<int>(event.before.size()), "Invalid resolved battle actor");
    const auto& beforeActor = event.before[event.actor];
    const auto afterActor = std::find_if(event.after.begin(), event.after.end(),
        [&](const auto& image)
        {
            return image.actor.rnum == beforeActor.actor.rnum;
        });
    require(afterActor != event.after.end(), "Resolved battle lost its actor");
    static constexpr const char* actions[]{ "move", "attack", "poison", "detox", "medicine", "item", "wait", "status",
        "rest", "auto", "cancel", "ai_turn", "ai_battle", "special", "none" };
    const auto& command = event.command;
    BattleEffect effect{ actions[static_cast<int>(command.action)], command.item, beforeActor.actor.rnum,
        inspectRole(game, beforeActor.actor.rnum, beforeActor.role),
        inspectRole(game, afterActor->actor.rnum, afterActor->role) };
    if (command.action == BattleAction::Item) effect.action = event.consumable ? "consume" : "hidden_weapon";
    const auto target = std::find_if(event.before.begin(), event.before.end(),
        [&](const auto& image)
        {
            return !image.actor.Dead && image.actor.X == command.x && image.actor.Y == command.y;
        });
    if (target != event.before.end())
    {
        effect.target_before = inspectRole(game, target->actor.rnum, target->role);
        const auto afterTarget = std::find_if(event.after.begin(), event.after.end(),
            [&](const auto& image)
            {
                return image.actor.rnum == target->actor.rnum;
            });
        if (afterTarget != event.after.end())
            effect.target_after = inspectRole(game, afterTarget->actor.rnum, afterTarget->role);
    }
    for (int index = 0; index < static_cast<int>(event.after.size()); ++index)
    {
        const auto& image = event.after[index];
        const auto old = std::find_if(event.before.begin(), event.before.end(),
            [&](const auto& previous)
            {
                return previous.actor.rnum == image.actor.rnum;
            });
        if (old != event.before.end() && std::memcmp(old->role.Data, image.role.Data, sizeof(TRole)) != 0)
            effect.affected.push_back({ index, image.actor.rnum, inspectRole(game, old->actor.rnum, old->role),
                inspectRole(game, image.actor.rnum, image.role) });
    }
    return effect;
}

}    // namespace kysppc
