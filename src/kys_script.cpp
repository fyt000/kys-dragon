#include "kys_script.h"
#include "kys_battle.h"
#include "kys_campaign.h"
#include "kys_content.h"
#include "kys_event.h"
#include "kys_exploration.h"
#include "kys_presentation.h"
#include "kys_random.h"
#include "kys_script_campaign.h"
#include "kys_text.h"
#include "mods/mod.h"
#include "filefunc.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <stdexcept>
#include <utility>

namespace kysppc
{

namespace
{
namespace merchant
{
// Only the first five shops participate in the DOS random shop event.
constexpr int shopCount = 5, portrait = 0x6F;
constexpr int greeting = 0xB9E, insufficientFunds = 0xB9F, purchase = 0xBA0;
}

namespace contest
{
constexpr int opponentsPerRound = 2, restInterval = 3;
constexpr int heads[][opponentsPerRound] = { { 8, 21 }, { 23, 31 }, { 32, 43 }, { 7, 11 }, { 14, 20 }, { 33, 34 },
    { 10, 12 }, { 19, 22 }, { 56, 68 }, { 13, 55 }, { 62, 67 }, { 70, 71 }, { 26, 57 }, { 60, 64 }, { 3, 69 } };
constexpr int firstBattle = 102, firstChallenge = 2854;
constexpr int restTalk = 2891, restPortrait = 70;
constexpr int firstReward = 2884, rewardLines = 6, rewardItem = 0x8F;
}
}

ScriptAdvanceResult ScriptMachine::advanceTournament(ScriptFrame& frame)
{
    auto& tournament = *frame.tournament;
    switch (tournament.stage)
    {
    case TournamentStage::Challenge:
    {
        const int opponent = random_.next() % contest::opponentsPerRound;
        const int index = tournament.round * contest::opponentsPerRound + opponent;
        // Preserve both independent draws and their original ordering.
        constexpr DialogueMode placements[][2]{ { DialogueMode::TopLeft, DialogueMode::BottomRight },
            { DialogueMode::TopRight, DialogueMode::BottomLeft } };
        const auto& pair = placements[random_.next() % std::size(placements)];
        const auto mode = pair[random_.next() % std::size(pair)];
        showDialogue(contest::firstChallenge + index, contest::heads[tournament.round][opponent], mode);
        tournament.stage = TournamentStage::Result;
        return { true, ScriptBattleRequest{ contest::firstBattle + index, 0 } };
    }
    case TournamentStage::Result:
        if (view_.state.battle.battleResult != BattleResult::Win)
        {
            gameOver();
            tournament.stage = TournamentStage::Reward;
        }
        else
            tournament.stage = TournamentStage::Recover;
        return { true, { } };
    case TournamentStage::Recover:
        events_.emplace_back(ScreenFadeEvent{ true });
        events_.emplace_back(ScreenFadeEvent{ false });
        if ((tournament.round + 1) % contest::restInterval == 0)
        {
            showDialogue(contest::restTalk, contest::restPortrait, DialogueMode::TopRight);
            restParty();
            events_.emplace_back(ScreenFadeEvent{ true });
            events_.emplace_back(ScreenFadeEvent{ false });
        }
        tournament.stage
            = ++tournament.round < std::ssize(contest::heads) ? TournamentStage::Challenge : TournamentStage::Reward;
        return { true, { } };
    case TournamentStage::Reward:
        // Preserve the original Where != 3 check, including defeat's Where=4.
        if (view_.state.control.location != GameLocation::Title && tournament.rewardLine < contest::rewardLines)
        {
            const int line = tournament.rewardLine++;
            showDialogue(contest::firstReward + line, 0,
                line == contest::rewardLines - 1 ? DialogueMode::BottomRight : DialogueMode::BottomText);
        }
        else
        {
            if (view_.state.control.location != GameLocation::Title) giveItem(contest::rewardItem, 1);
            frame.tournament.reset();
            frame.pc += event::width(event::Tournament);
        }
        return { true, { } };
    }
    return { };
}

void ScriptMachine::beginScriptShop()
{
    const int shop = random_.next() % merchant::shopCount;
    const auto& campaign = view_.state.campaign;
    const auto& stock = campaign.shops[shop];
    auto& continuation = data_.scriptContinuation;
    ScriptChoiceDecision decision;
    decision.id = continuation.nextDecision++;
    decision.title = "選購物品";
    decision.effect = ScriptChoiceEffect::Shop;
    decision.destination = shop;
    for (int slot = 0; slot < std::ssize(stock.Item); ++slot)
    {
        if (stock.Amount[slot] <= 0) continue;
        const int item = stock.Item[slot];
        if (item < 0 || item >= campaign.itemCount) throw std::runtime_error("Invalid shop item");
        const auto& name = campaign.items[item].Name;
        decision.options.push_back(std::format("{:<20s}{:5d}", cp950toutf8(name, sizeof(name)), stock.Price[slot]));
        decision.values.push_back(slot);
    }
    showDialogue(merchant::greeting, merchant::portrait, DialogueMode::TopLeft);
    if (!decision.options.empty()) continuation.decision = std::move(decision);
}

ScriptReturned ScriptMachine::finishScriptFrame()
{
    const auto& frame = data_.scriptContinuation.frames.back();
    ScriptReturned result{ frame.returnEvent, frame.checkSceneTransition };
    data_.scriptContinuation.frames.pop_back();
    return result;
}

void ScriptMachine::invoke(ScriptInvocation request)
{
    const int num = request.script;
    ScriptFrame frame{ num, 0, view_.content.scriptWords(num) };
    frame.returnEvent = request.returnEvent;
    frame.checkSceneTransition = request.checkSceneTransition;
    data_.scriptContinuation.frames.push_back(std::move(frame));
}

ActionResult ScriptMachine::validate(const AnswerScriptChoice& reply) const
{
    const auto* decision = std::get_if<ScriptChoiceDecision>(&data_.scriptContinuation.decision);
    if (!decision || decision->id != reply.decision) return rejectAction("No matching pending script decision");
    if (reply.index == -1 && decision->cancelAllowed) return { };
    if (reply.index < 0 || reply.index >= static_cast<int>(decision->options.size()))
        return rejectAction("Choice is outside the available options");
    return { };
}

void ScriptMachine::finishInput(int jump)
{
    auto& continuation = data_.scriptContinuation;
    auto& frame = continuation.frames.back();
    frame.pc += event::width(frame.words[frame.pc]) + jump;
    continuation.decision = std::monostate{ };
}

ActionResult ScriptMachine::answer(const AnswerScriptChoice& reply)
{
    auto validation = validate(reply);
    if (!validation.accepted) return validation;
    auto& continuation = data_.scriptContinuation;
    const auto& decision = std::get<ScriptChoiceDecision>(continuation.decision);
    int jump = 0;
    switch (decision.effect)
    {
    case ScriptChoiceEffect::Branch:
    {
        const auto& frame = continuation.frames.back();
        const auto operands = std::span(frame.words).subspan(frame.pc + 1, event::branchWords);
        jump = event::branchOffset(operands, reply.index == 1);
        break;
    }
    case ScriptChoiceEffect::StoreIndex: data_.x50[decision.destination] = reply.index + 1; break;
    case ScriptChoiceEffect::YesNoFlag: data_.x50[decision.destination] = reply.index == 1 ? 0 : 1; break;
    case ScriptChoiceEffect::StoreKey:
        data_.x50[decision.destination] = reply.index < 0 ? int(ScriptKey::Escape) : decision.values[reply.index];
        break;
    case ScriptChoiceEffect::Shop:
        if (reply.index >= 0)
        {
            const int shop = decision.destination, slot = decision.values[reply.index];
            switch (campaign_.buyFromShop(shop, slot))
            {
            case PurchaseResult::Bought:
                announceItem(view_.state.campaign.shops[shop].Item[slot], 1);
                showDialogue(merchant::purchase, merchant::portrait, DialogueMode::TopLeft);
                break;
            case PurchaseResult::InsufficientFunds:
                showDialogue(merchant::insufficientFunds, merchant::portrait, DialogueMode::TopLeft);
                break;
            case PurchaseResult::InventoryFull: events_.emplace_back(ScriptNoticeEvent{ { }, "物品欄已滿" }); break;
            }
        }
        break;
    }
    finishInput(jump);
    return { };
}

ActionResult ScriptMachine::validate(const AnswerScriptNumber& reply) const
{
    const auto* decision = std::get_if<ScriptNumberDecision>(&data_.scriptContinuation.decision);
    if (!decision || decision->id != reply.decision) return rejectAction("No matching script number decision");
    if (reply.value < decision->minimum || reply.value > decision->maximum)
        return rejectAction("Number is outside the allowed range");
    return { };
}

ActionResult ScriptMachine::validate(const AnswerScriptKey& reply) const
{
    const auto* decision = std::get_if<ScriptChoiceDecision>(&data_.scriptContinuation.decision);
    if (!decision || decision->id != reply.decision || decision->effect != ScriptChoiceEffect::StoreKey)
        return rejectAction("No matching script key decision");
    if (!std::in_range<int16_t>(reply.value)) return rejectAction("Script key is outside the signed 16-bit range");
    return { };
}

ActionResult ScriptMachine::validate(const AnswerScriptText& reply) const
{
    const auto* decision = std::get_if<ScriptTextDecision>(&data_.scriptContinuation.decision);
    if (!decision || decision->id != reply.decision) return rejectAction("No matching script text decision");
    if (reply.text.size() > maxTextReplyBytes) return rejectAction("Script text exceeds the input limit");
    return { };
}

ActionResult ScriptMachine::answer(const AnswerScriptNumber& reply)
{
    auto validation = validate(reply);
    if (!validation.accepted) return validation;
    const auto decision = std::get<ScriptNumberDecision>(data_.scriptContinuation.decision);
    data_.x50[decision.destination] = reply.value;
    if (decision.clearResultFlag) data_.x50[scriptWord::result] = 0;
    finishInput();
    return { };
}

ActionResult ScriptMachine::answer(const AnswerScriptKey& reply)
{
    auto validation = validate(reply);
    if (!validation.accepted) return validation;
    const auto& decision = std::get<ScriptChoiceDecision>(data_.scriptContinuation.decision);
    data_.x50[decision.destination] = reply.value;
    finishInput();
    return { };
}

bool validScriptAimTarget(const ExplorationView& game, const ScriptAimDecision& decision, int x, int y)
{
    return scene::valid(x, y) && std::abs(x - decision.originX) + std::abs(y - decision.originY) <= decision.range
        && game.state.battle.battleField[battle::Selection][x][y] >= 0;
}

ActionResult ScriptMachine::validate(const AnswerScriptAim& reply) const
{
    const auto* decision = std::get_if<ScriptAimDecision>(&data_.scriptContinuation.decision);
    if (!decision || decision->id != reply.decision) return rejectAction("No matching script aim decision");
    if (reply.cancel
        && ((reply.x == -1 && reply.y == -1) || (reply.x == decision->originX && reply.y == decision->originY)))
        return { };
    return validScriptAimTarget(view_, *decision, reply.x, reply.y) ? ActionResult{ } :
                                                                      rejectAction("Invalid script aim target");
}

ActionResult ScriptMachine::answer(const AnswerScriptAim& reply)
{
    const auto validation = validate(reply);
    if (!validation.accepted) return validation;
    const auto decision = std::get<ScriptAimDecision>(data_.scriptContinuation.decision);
    battle_.setAim(reply.x < 0 ? decision.originX : reply.x, reply.y < 0 ? decision.originY : reply.y);
    data_.x50[scriptWord::aimAccepted] = reply.cancel ? 0 : 1;
    battle_.setEffectMask(AttackArea::Point, decision.range);
    data_.x50[decision.destination]
        = view_.state.battle.actorAt(view_.state.battle.battleAimX, view_.state.battle.battleAimY);
    finishInput();
    return { true, reply.cancel ? ActionStatus::Canceled : ActionStatus::Completed, { } };
}

ScriptAdvanceResult ScriptMachine::advance()
{
    auto& continuation = data_.scriptContinuation;
    if (continuation.frames.empty() || !std::holds_alternative<std::monostate>(continuation.decision)) return { };
    auto& frame = continuation.frames.back();
    if (frame.tournament) return advanceTournament(frame);
    const auto words = std::span<const int16_t>(frame.words);
    const int pc = frame.pc;
    if (pc < 0 || size_t(pc) >= words.size() || words[pc] < 0) return { true, finishScriptFrame() };
    const int opcode = words[pc], width = event::width(opcode);
    if (!width || width > words.size() - pc)
        throw std::runtime_error(std::format("Invalid/truncated event opcode at script {} pc {}", frame.script, pc));

    events_.emplace_back(ScriptInstructionEvent{ frame.script, pc, opcode });
    const auto args = words.subspan(pc + 1, width - 1);
    const auto& state = view_.state;
    const auto& records = state.campaign;
    int next = pc + width;
    // Every conditional ends with two relative jumps, measured from the
    // following instruction. A pending decision keeps the original pc.
    auto branch = [&](bool pass)
    {
        next += event::branchOffset(args, pass);
    };
    auto ask = [&](std::string title, std::string no, std::string yes)
    {
        continuation.decision
            = ScriptChoiceDecision{ continuation.nextDecision++, std::move(title), { std::move(no), std::move(yes) } };
    };
    auto hasItem = [&](int item)
    {
        // DOS checks the presence of a slot, including zero-quantity script records.
        return std::ranges::find(records.inventory, item, &TItemList::Number) != records.inventory.end();
    };
    switch (static_cast<event::Opcode>(opcode))
    {
    case event::Refresh: events_.emplace_back(SceneRefreshEvent{ }); break;
    case event::Dialogue:
        events_.emplace_back(DialogueEvent{
            readTalk(view_.content, args[0]), args[1], static_cast<DialogueMode>(args[2]), frame.script, args[0] });
        break;
    case event::GiveItem: giveItem(args[0], args[1]); break;
    case event::EditEvent: editEvent(args[0], args[1], event::editFields(args)); break;
    case event::IfUsingItem: branch(state.control.currentItem == args[0]); break;
    case event::AskBattle: ask("是否與之戰鬥？", "取消", "戰鬥"); break;
    case event::Battle:
        frame.pc = next;
        return { true, ScriptBattleRequest{ args[0], args[3], true, args[1], args[2] } };
    case event::Return: return { true, finishScriptFrame() };
    case event::SetExitMusic: exploration_.setExitMusic(args[0]); break;
    case event::AskJoin: ask("是否要求加入？", "取消", "要求"); break;
    case event::Join: joinParty(args[0]); break;
    case event::Confirm: ask(mods::active(view_).confirmationPrompt(), " 否", " 是"); break;
    case event::Rest: restParty(); break;
    case event::FadeIn: events_.emplace_back(ScreenFadeEvent{ false }); break;
    case event::FadeOut: events_.emplace_back(ScreenFadeEvent{ true }); break;
    case event::GameOver: gameOver(); return { true, finishScriptFrame() };
    case event::IfInParty: branch(records.isPartyMember(args[0])); break;
    case event::SetTile:
    {
        const int sceneId = args[0] == event::currentTarget ? state.exploration.currentScene : args[0];
        const auto plane = args[1], y = args[2], x = args[3];
        ScriptCampaignAccess(campaign_).sceneTile(sceneId, plane, x, y) = args[4];
        break;
    }
    case event::IfHasItem:
    case event::IfCarrying: branch(hasItem(args[0])); break;
    case event::SetPosition:
        exploration_.setScenePosition(args[1], args[0]);
        exploration_.setCamera(args[1], args[0]);
        events_.emplace_back(SceneRefreshEvent{ });
        break;
    case event::IfPartyFull:
        branch(std::ranges::all_of(records.teamList,
            [](int role)
            {
                return role >= 0;
            }));
        break;
    case event::Leave: campaign_.removePartyMember(args[0]); break;
    case event::DrainPartyMP:
        for (int role : records.teamList)
            if (role >= 0) campaign_.setRoleStat(role, &TRole::CurrentMP, 0);
        break;
    case event::SetPoisonSkill: campaign_.setRoleStat(args[0], &TRole::UsePoi, args[1]); break;
    case event::Reserved:
    case event::Nop: break;
    case event::PanCamera:
        events_.emplace_back(SceneAnimationEvent{ std::make_unique<SceneImage>(captureSceneImage(state)),
            SceneAnimationKind::Camera, args[1], args[0], args[3], args[2] });
        exploration_.setCamera(args[3], args[2]);
        break;
    case event::OffsetScripts: offsetScripts(args[0], args[1], args[2], args[3], args[4]); break;
    case event::Animate: animatePictures(args[2], { { args[0], args[1], true } }); break;
    case event::IfEthics:
    {
        const auto ethics = records.roles[args[0]].Ethics;
        branch(ethics >= args[1] && ethics <= args[2]);
        break;
    }
    case event::IfAttack:
        branch(mods::active(view_).attackRequirementMet(records.roles[args[0]].Attack, args[1], args[2]));
        break;
    case event::Walk: walkPlayer(args[0], args[1], args[2], args[3]); break;
    case event::IfMoney: branch(campaign_.canPay(args[0])); break;
    case event::ChangeInventory: campaign_.changeItemQuantity(args[0], args[1]); break;
    case event::LearnMagic: learnMagic(args[0], args[1], args[2]); break;
    case event::AddAptitude: addAptitude(args[0], args[1]); break;
    case event::SetMagic: setMagic(args[0], args[1], args[2], args[3]); break;
    case event::IfSexOrResult:
        // Operands larger than a byte select the previous comparison's result.
        branch(args[0] > std::numeric_limits<uint8_t>::max() ? data_.x50[scriptWord::result] == 0 :
                                                               records.roles[0].Sexual == args[0]);
        break;
    case event::AddEthics: addEthics(args[0]); break;
    case event::ReplaceTile: replaceTile(args[0], args[1], args[2], args[3]); break;
    case event::OpenScene: campaign_.setSceneEntryCondition(args[0], SceneAccess::Open); break;
    case event::Face:
        exploration_.setFacing(args[0]);
        exploration_.setPicture(walk::picture(state.exploration.sceneFacing));
        events_.emplace_back(SceneRefreshEvent{ });
        break;
    case event::ChangePersonalItem: campaign_.changePersonalItemQuantity(args[0], args[1], args[2]); break;
    case event::IfWomanInParty:
        branch(std::ranges::any_of(records.teamList,
            [&](int role)
            {
                return role >= 0 && records.roles[role].Sexual == roleSex::female;
            }));
        break;
    case event::AnimatePair: animatePair(args); break;
    case event::AddSpeed: increaseStat(args[0], &TRole::Speed, args[1], "輕功增加"); break;
    case event::AddMP: increaseStat(args[0], &TRole::MaxMP, args[1], "內力增加"); break;
    case event::AddAttack: increaseStat(args[0], &TRole::Attack, args[1], "武力增加"); break;
    case event::AddHP: increaseStat(args[0], &TRole::MaxHP, args[1], "生命增加"); break;
    case event::SetMPType: campaign_.setRoleStat(args[0], &TRole::MPType, args[1]); break;
    case event::Extended:
        if (args[0] > event::lastExtension)
            branch(std::ranges::all_of(args.first<event::requiredItems>(), hasItem));
        else
            executeExtended(args, next);
        break;
    case event::RandomDialogue:
    {
        constexpr int softstarPortrait = 0x72;
        showDialogue(view_.content.softstarBeginTalk + random_.next() % view_.content.softstarNumTalk, softstarPortrait,
            DialogueMode::TopLeft);
        break;
    }
    case event::ShowEthics:
        events_.emplace_back(ScriptNoticeEvent{ { }, "你的品德指數為：", { }, records.roles[0].Ethics });
        break;
    case event::ShowRepute:
        events_.emplace_back(ScriptNoticeEvent{ { }, "你的聲望指數為：", { }, records.roles[0].Repute });
        break;
    case event::OpenScenes: openScenes(); break;
    case event::IfTalkScript:
        branch(
            ScriptCampaignAccess(campaign_).sceneEvent(state.exploration.currentScene, args[0])[scene::EventTalkScript]
            == args[1]);
        break;
    case event::AddRepute: addRepute(args[0]); break;
    case event::AnimateGate: animateGate(); break;
    case event::Tournament: frame.tournament = TournamentContinuation{ }; return { true, { } };
    case event::ClearParty:
        for (int slot = 1; slot < partyCapacity; ++slot) campaign_.clearPartySlot(slot);
        break;
    case event::IfPicture: branch(eventShowsPicture(state, args[0], args[1], args[2])); break;
    case event::IfBooksPlaced:
    {
        const auto& objects = ScriptCampaignAccess(campaign_).sceneEvents(state.exploration.currentScene);
        constexpr int firstBook = 11, bookCount = 14, placedPicture = mapPicture::encode(2332);
        branch(std::ranges::all_of(std::span(objects).subspan<firstBook, bookCount>(),
            [](const auto& record)
            {
                return record[scene::EventPicture] == placedPicture;
            }));
        break;
    }
    case event::Ending:
        exploration_.setPicture(-1);
        animatePair(args);
        transfer_.location = GameLocation::Title;
        events_.emplace_back(ScreenFadeEvent{ true });
        events_.emplace_back(EndingEvent{ filefunc::readFileToString(view_.content.appPath + "list/end.txt") });
        return { true, finishScriptFrame() };
    case event::SetSex: campaign_.setRoleStat(args[0], &TRole::Sexual, args[1]); break;
    case event::Shop: beginScriptShop(); break;
    case event::Music: events_.emplace_back(MusicEvent{ args[0] }); break;
    case event::Sound: events_.emplace_back(SoundEvent{ args[0] }); break;
    }
    if (std::holds_alternative<std::monostate>(continuation.decision)) frame.pc = next;
    return { true, { } };
}

ScriptMachine::ScriptMachine(ScriptData& data, ExplorationView view, Campaign& campaign, GameplayRandom& random,
    std::vector<PresentationEvent>& events, Exploration& exploration, BattleSystem& battle, GameplayInputs& inputs) :
    data_(data),
    view_(view),
    campaign_(campaign),
    random_(random),
    events_(events),
    exploration_(exploration),
    battle_(battle),
    external_(inputs)
{
}

void ScriptMachine::reset()
{
    data_ = { };
    transfer_ = { };
}

void ScriptMachine::resumeBattle(size_t depth, bool victory, int winJump, int lossJump)
{
    if (!depth || data_.scriptContinuation.frames.size() != depth)
        throw std::runtime_error("Battle lost its waiting script frame");
    data_.scriptContinuation.frames.back().pc += victory ? winJump : lossJump;
}

void ScriptMachine::setBattleActor(int actor) { data_.x50[scriptWord::battleActor] = actor; }

void ScriptMachine::showDialogue(int talknum, int headnum, DialogueMode mode)
{ events_.emplace_back(DialogueEvent{ readTalk(view_.content, talknum), headnum, mode }); }

void ScriptMachine::giveItem(int inum, int amount)
{
    campaign_.changeItemQuantity(inum, amount);
    announceItem(inum, amount);
}

void ScriptMachine::announceItem(int inum, int amount)
{
    events_.emplace_back(ItemChangeEvent{ inum, amount,
        cp950toutf8(view_.state.campaign.items[inum].Name, sizeof(view_.state.campaign.items[inum].Name)),
        view_.state.control.location == GameLocation::Battle });
}

void ScriptMachine::editEvent(int targetScene, int targetSlot, std::span<const int16_t, scene::EventFieldCount> fields)
{
    const ScriptCampaignAccess records(campaign_);
    const int current = view_.state.exploration.currentScene;
    const int id = targetScene == event::currentTarget ? current : targetScene;
    const int slot = targetSlot == event::currentTarget ? view_.state.control.currentEvent : targetSlot;
    // Directly invoked scripts can run without a map event to update.
    if ((targetScene == event::currentTarget && id < 0) || (targetSlot == event::currentTarget && slot < 0)) return;
    auto& event = records.sceneEvent(id, slot);
    auto& tiles = records.scenePlane(id, scene::Event);
    if (mods::active(view_).clearPreviousEventTile(id, current)
        && scene::valid(event[scene::EventX], event[scene::EventY]))
        tiles[event[scene::EventX]][event[scene::EventY]] = -1;
    for (size_t i = 0; i < event.size(); ++i)
        if (fields[i] != event::keepField) event[i] = fields[i];
    if (scene::valid(event[scene::EventX], event[scene::EventY]))
        tiles[event[scene::EventX]][event[scene::EventY]] = slot;
}

void ScriptMachine::joinParty(int role)
{
    for (const auto& item : campaign_.addPartyMember(role)) announceItem(item.Number, item.Amount);
}

void ScriptMachine::restParty()
{
    for (int member : campaign_.view().teamList)
    {
        if (member < 0) continue;
        const auto& role = campaign_.view().roles[member];
        if (role.Hurt > ailment::mildLimit || role.Poison > 0) continue;
        campaign_.setRoleStat(member, &TRole::CurrentHP, role.MaxHP);
        campaign_.setRoleStat(member, &TRole::CurrentMP, role.MaxMP);
        campaign_.setRoleStat(member, &TRole::PhyPower, view_.content.maxPhysicalPower);
        campaign_.setRoleStat(member, &TRole::Hurt, 0);
        campaign_.setRoleStat(member, &TRole::Poison, 0);
    }
}

void ScriptMachine::gameOver()
{
    transfer_.location = GameLocation::GameOver;
    events_.emplace_back(GameOverEvent{ });
}

void ScriptMachine::offsetScripts(int snum, int en, int add1, int add2, int add3)
{
    const ScriptCampaignAccess records(campaign_);
    if (snum == event::currentTarget) { snum = view_.state.exploration.currentScene; }
    auto& event = records.sceneEvent(snum, en);
    event[scene::EventTalkScript] += add1;
    event[scene::EventItemScript] += add2;
    event[scene::EventStepScript] += add3;
    if (snum == view_.state.exploration.currentScene) { events_.emplace_back(SceneRefreshEvent{ }); }
}

void ScriptMachine::walkPlayer(int y1, int x1, int y2, int x2)
{
    events_.emplace_back(SceneAnimationEvent{
        std::make_unique<SceneImage>(captureSceneImage(view_.state)), SceneAnimationKind::Walk, x1, y1, x2, y2 });
    if (x2 != x1)
        exploration_.setFacing(x2 > x1 ? facing::PositiveX : facing::NegativeX);
    else if (y2 != y1)
        exploration_.setFacing(y2 > y1 ? facing::PositiveY : facing::NegativeY);
    exploration_.setScenePosition(x2, y2);
    exploration_.resetStep();
    exploration_.setCamera(x2, y2);
    exploration_.setPicture(walk::picture(view_.state.exploration.sceneFacing));
}

void ScriptMachine::learnMagic(int rnum, int magicnum, int dismode)
{
    campaign_.learnMagic(rnum, magicnum);
    if (dismode == 0)
        events_.emplace_back(ScriptNoticeEvent{ roleDisplayName(view_, rnum), "學會",
            cp950toutf8(campaign_.view().magics[magicnum].Name, sizeof(campaign_.view().magics[magicnum].Name)), { } });
}

void ScriptMachine::addAptitude(int rnum, int iq)
{
    constexpr int maxAptitude = 100;
    iq = std::min(iq, maxAptitude - campaign_.view().roles[rnum].Aptitude);
    campaign_.changeRoleStat(rnum, &TRole::Aptitude, iq);
    if (iq > 0) events_.emplace_back(ScriptNoticeEvent{ roleDisplayName(view_, rnum), "資質增加", { }, iq });
}

void ScriptMachine::setMagic(int rnum, int magiclistnum, int magicnum, int exp)
{
    if (magiclistnum < 0 || magiclistnum >= magicSlots)
    {
        for (int i = 0; i < magicSlots; i++)
        {
            if (campaign_.view().roles[rnum].Magic[i] <= 0)
            {
                campaign_.setMagicSlot(rnum, i, magicnum, exp);
                break;
            }
        }
    }
    else
    {
        campaign_.setMagicSlot(rnum, magiclistnum, magicnum, exp);
    }
}

void ScriptMachine::addEthics(int ethics)
{
    campaign_.changeRoleStat(0, &TRole::Ethics, ethics);
    constexpr int maxEthics = 100;
    campaign_.setRoleStat(0, &TRole::Ethics, std::clamp<int>(campaign_.view().roles[0].Ethics, 0, maxEthics));
}

void ScriptMachine::replaceTile(int snum, int layernum, int oldpic, int newpic)
{
    const ScriptCampaignAccess records(campaign_);
    if (snum == event::currentTarget) { snum = view_.state.exploration.currentScene; }
    for (auto& row : records.scenePlane(snum, layernum))
        for (auto& tile : row)
            if (tile == oldpic) tile = newpic;
    if (snum == view_.state.exploration.currentScene) { events_.emplace_back(SceneRefreshEvent{ }); }
}

void ScriptMachine::animatePair(std::span<const int16_t> args)
{
    const auto resolve = [&](int slot)
    {
        return slot == -1 ? view_.state.control.currentEvent : slot;
    };
    // Both sprites run for the first sprite's duration.
    animatePictures(args[2], { { resolve(args[0]), args[1] }, { resolve(args[3]), args[4] } });
}

void ScriptMachine::animatePictures(int end, std::vector<SceneSpriteAnimation> sprites)
{
    const ScriptCampaignAccess records(campaign_);
    const int id = view_.state.exploration.currentScene;
    // Synchronized events are bound to their map cells before the snapshot.
    // The first sprite sets the duration, including the original final step.
    if (sprites.size() > 1)
    {
        auto& tiles = records.sceneTiles(id)[scene::Event];
        for (const auto& sprite : sprites)
        {
            if (unsigned(sprite.event) >= scene::eventSlots) continue;
            const auto& event = records.sceneEvents(id)[sprite.event];
            const int x = event[scene::EventX], y = event[scene::EventY];
            if (scene::valid(x, y)) tiles[x][y] = sprite.event;
        }
    }
    const int lastStep = std::max(0, end - sprites.front().begin + 1);
    auto image = std::make_unique<SceneImage>(captureSceneImage(view_.state));
    for (const auto& sprite : sprites)
    {
        if (sprite.event == SceneSpriteAnimation::player)
            exploration_.setPicture(sprite.playerPicture(lastStep));
        else if (unsigned(sprite.event) < scene::eventSlots)
            sprite.apply(records.sceneEvents(id)[sprite.event], lastStep);
    }
    events_.emplace_back(SceneAnimationEvent{
        std::move(image), SceneAnimationKind::Pictures, 0, 0, 0, 0, std::move(sprites), lastStep });
}

void ScriptMachine::increaseStat(int role, int16_t TRole::* stat, int amount, const char* label)
{
    campaign_.changeRoleStat(role, stat, amount);
    const auto& updated = campaign_.view().roles[role];
    if (stat == &TRole::MaxHP) campaign_.setRoleStat(role, &TRole::CurrentHP, updated.MaxHP);
    if (stat == &TRole::MaxMP) campaign_.setRoleStat(role, &TRole::CurrentMP, updated.MaxMP);
    events_.emplace_back(ScriptNoticeEvent{ roleDisplayName(view_, role), label, { }, amount });
}

void ScriptMachine::openScenes()
{
    // Instruction 54 only changes the original scene range, even on larger maps.
    constexpr int lastScene = 100;
    constexpr int speedGates[]{ 2, 38 }, locked[]{ 75, 80 };
    for (int i = 0; i <= lastScene; ++i) campaign_.setSceneEntryCondition(i, SceneAccess::Open);
    for (int i : speedGates) campaign_.setSceneEntryCondition(i, SceneAccess::SpeedGate);
    for (int i : locked) campaign_.setSceneEntryCondition(i, SceneAccess::Locked);
}

void ScriptMachine::addRepute(int repute)
{
    constexpr int threshold = 200;
    const int previous = campaign_.view().roles[0].Repute;
    campaign_.changeRoleStat(0, &TRole::Repute, repute);
    if (repute <= 0 || previous > threshold || campaign_.view().roles[0].Repute <= threshold) return;

    // Instruction 56 installs a fixed event only on crossing the threshold.
    constexpr int targetScene = 70, targetSlot = 11;
    scene::EventRecord fields{ };
    fields[scene::EventUnknown] = targetSlot;
    fields[scene::EventTalkScript] = 932;
    fields[scene::EventItemScript] = fields[scene::EventStepScript] = -1;
    fields[scene::EventPicture] = fields[scene::EventLastFrame] = fields[scene::EventFirstFrame]
        = mapPicture::encode(3984);
    fields[scene::EventX] = 21;
    fields[scene::EventY] = 18;
    editEvent(targetScene, targetSlot, fields);
}

void ScriptMachine::animateGate()
{
    constexpr int swingStart = 3832, swingEnd = 3844;
    constexpr int firstPanel = 3845, panelFrames = 29, firstSlot = 2, panelCount = 3;
    animatePictures(
        mapPicture::encode(swingEnd), { { SceneSpriteAnimation::player, mapPicture::encode(swingStart), true } });
    // Three consecutive event slots play adjacent strips of the same length.
    std::vector<SceneSpriteAnimation> panels;
    panels.reserve(panelCount);
    for (int panel = 0; panel < panelCount; ++panel)
        panels.push_back({ firstSlot + panel, mapPicture::encode(firstPanel + panel * panelFrames) });
    animatePictures(mapPicture::encode(firstPanel + panelFrames - 1), std::move(panels));
}

}    // namespace kysppc
