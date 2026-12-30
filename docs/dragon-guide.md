# Dragon 1.2 in-game guide

The [editable guide](../examples/dragon-guide.json) covers all fourteen books,
branch choices, optional rewards and the ending. It combines hand-written
directions with live event checks. The engine can identify the
fourteen books, recover changing clues from inn patrons, and connect some
items in the bag to live events. The scripts provide no general link from a
book to its first conversation, no ordering of unrelated activities, and no
indication of which optional rewards a player cares about.

## Try it

After the [native build](../README.md#run-locally), run the full guide.

```powershell
./build/Release/kys-dragon.exe --mod work/game --guide examples/dragon-guide.json
```

During exploration choose **Esc → 攻略**. Select a row with **↑ ↓** or the
pointer. A book opens on the current rumour. A rumour can appear before you
visit its inn. Press **Enter** or click the book to show or hide a hint.
**得** means carried and **置** means placed on its stand. Both count toward
the total. A collected book may still have a hint about a remaining reward.
The header shows the three text colors. Jade marks locations, lavender
marks people, and muted copper marks items. The guide recognizes names
from the installed game and common spellings in the notes. A longer match
takes precedence, so 胡斐居 is a place and 胡斐 is a person.

* **← →** or the bottom corner buttons browse the walkthrough in either
  direction. These pages contain spoilers for both branches. **Enter** on a
  page returns to current progress. **Esc** goes back one menu.
* **江湖行記** lists possible uses of carried quest items. **Enter** cycles
  through long item lists. Its walkthrough pages cover the opening schools,
  shared side quests, tournament, book stands and final island battles. A
  short line below the main objective can point to a discovery or the next
  item for sale. Press **→** to read the unlocked pages first.
* Pass `--guide` alone to inspect the automatically derived clues. Omit the
  flag for the usual seven-entry menu and no guide indexing.

The desktop guide reads the installed data at startup and checks the live
game each time the menu opens. It never runs an event to see what would
happen, writes a quest log, or adds fields to saves. No network is required.

## How the guide follows 正線 and 邪線

The labels describe story choices. There is no global alignment flag in the
guide. Each time it opens, it checks which conversations, item uses and
step events are active for each book. A rule can also check companions,
inventory, an open entrance or a stat requirement. 品德 only enters a rule
when that step depends on it. A player can choose 正線 in one story and
邪線 in another.

* **Before a choice**, the current hint describes the consequences. At
  福威鏢局, K883 explains what is at stake in believing 令狐沖. The
  reference pages remain available to compare both routes.
* **After a choice**, the new events decide which directions appear. K884
  points to 莫大 at 河洛客棧. K912 points to 任我行 at 少室山下.
* **At a second fork**, the guide reevaluates the same way. On 射鵰英雄傳's
  邪線, K507 asks whether to spare 一燈. Both outcomes have rumour K664.
  At 重陽宮, K510 leads to four fights and K511 leads to 王重陽's test.
* **When paths merge**, the hint can use their shared next event. A choice
  that left no distinct current event or reward cannot reliably be recovered
  from the save. The guide does not assign a permanent route badge.

## Route coverage

Each row includes directions through the book award. The right column gives
examples of optional rewards and decisions covered in the walkthrough.
Some stories have a single ending or two orders for the same tasks.

| ID and book | Routes and decisions | Optional rewards and related quests |
| --- | --- | --- |
| 144 飛狐外傳 | Cure 苗人鳳 or help 田歸農 ambush him | 程靈素, 閻基, 胡斐's improvement, 胡家刀法 or 苗家劍法 |
| 145 雪山飛狐 | Both preceding routes open one of three treasure caves | 鴛刀, 金絲背心, silver and ginseng |
| 146 連城訣 | Recruit or fight 狄雲, then choose sides on 雪山 | 神照經, 烏蠶衣, 花鐵干 and 血刀 |
| 147 天龍八部 | Protect 喬峰 or help 慕容復 | 段譽, 王語嫣, 虛竹, 閃電貂, timed side quests and the stolen staff |
| 148 射鵰英雄傳 | Choose sides at the inn, then decide 一燈's fate | Island puzzle, four guardians, 王重陽's manuals, 程英 and recruiting 馮默風 |
| 149 白馬嘯西風 | Save 李文秀 or take the map, then open the linked maze | 白馬, 黑血神針, 玄虛刀法 and the other chests |
| 150 鹿鼎記 | Collect the two halves in either order and burn the sutra | 韋小寶's family, 玄冥神掌 and silver |
| 151 笑傲江湖 | Believe 令狐沖 or side with 岳不群 | 梅莊 challenges, 藍鳳凰, school manuals, 獨孤九劍, 葵花寶典 and 辟邪劍譜 |
| 152 書劍恩仇錄 | Help the tribe or the officials | 霍青桐, 陳家洛, 張召重, the prison chest and 李沅芷 |
| 153 神鵰俠侶 | Protect the couple or seize the book | 玄鐵劍, 古墓, 霍都, 打狗棒, 黑龍潭 and 左右互搏 |
| 154 俠客行 | Refuse or accept 貝海石's proposal | The four groups of scholars, 太玄經, 十八泥偶 and 雪山劍譜 |
| 155 倚天屠龍記 | Warn 張無忌 or join 朱九真 | 九陽真經 on both routes, 倚天劍, 屠龍刀 and 武當 training |
| 156 碧血劍 | Protect 焦公禮 or take revenge, with three doctor checks and alternatives if 溫青青 dies | 金蛇劍, 金龍鞭, 何鐵手, the cellar entrance and four silver chests |
| 157 鴛鴦刀 | Recruit or fight 蕭中慧, insert the blades in either order | 夫妻刀法 or the fight, and the second chest |

### Discoveries in 江湖行記

The book pages explain how to recruit 馮默風 and how to enter the cellar
on either 碧血劍 route. Fishing at 大功坊 stays in 射鵰英雄傳 because
金娃娃 can get you past the fisherman at 一燈居. Shared rewards appear
in 江湖行記 as the corresponding parts of the world open up.

* **The shop** appears when K845 moves 馮默風 to 小村. The seven item
  handlers K848–860 determine the next item and price. The seven purchases
  cost 3,000 silver in total.
* **The passage** requires both the kitchen stairs in scene 95 at (48, 12)
  and the passage in scene 83 at (37, 39) to be walkable. K343 clears the
  firewood. Teaching the children in 西部農村 (K879) clears the blocking
  event in the passage. Reporting all fourteen books to 南賢 (K693) clears
  the wall on the same tile. K882 is already mapped in a new game. Its
  presence alone would reveal the secret too soon. Once the player learns
  the skill, the tip goes away and the page remains available.
* **The special order** uses the same picture check as K861. Three paths
  through K882 set picture 2286 on 小村 slot 60. 野球拳 leaves it unset.
  Learning the skill and buying the seven items can happen in either order.
  After both, talk to 馮默風 again. K863, K865 or K867 sells the matching
  weapon for 2,000 silver. K868 ends the offer.

## What the local data supports

The scan used this checkout's Dragon DOS 1.2 snapshot. The [quest corrections](苍龙逐日.md#钓鱼岛与其他剧情修复)
add eleven instructions, including one item test at the start of K285. K numbers are script
IDs. PCs in the scan are offsets in 16-bit words. Counts include instructions
in alternate arms and terminators, so a grant site does not guarantee a
successful route.

| Observation | What the automatic guide does with it |
| --- | --- |
| 1,095 scripts, 22,429 decoded instructions (22,440 with corrections), 106 scenes | Uses the engine's paginated `inspectScript` decoder. Reads whole records even when a return occurs in one branch. |
| 29 positive grants in 26 scripts for items 144–157 | Indexes opcodes 2 and 32 by book. K693 independently checks those fourteen items to unlock the tournament. |
| 12 groups of inn patrons associated with 13 books | Looks for a grant script that replaces or advances the dialogue of multiple patrons with the same initial scene and conversation. Reads their current, matching talk IDs from the save. Only plain conversations are displayed. |
| 60 tests of the item being used (61 with corrections) and 4 more handlers that check and consume a carried item | Matches opcode 4 and a narrow possession-and-removal pattern against owned quest items and mapped item triggers behind open world entrances. Omits money and items that invoke their own script. The four destinations for the introduction letter are a useful first test. |
| 5 of the 26 reward scripts have a simple mandatory opening check (6 with corrections) | K15, K33, K303, K416, K908 and the corrected K285 start with a stat, party or item test whose failure goes straight to a refusal or return. K33 needs both 閻基 and 田歸農. K348 also offers another way to get the book, so its ethics test is insufficient evidence for a mandatory requirement. |
| 14 item handlers K929–942 remove a book and change a stand | Derives the stand and placed picture from the handlers. In this data they are scene 25, slots 79–92. An empty bag alone cannot distinguish a placed book from a missing one. |

The rumour link is a heuristic. 飛狐外傳 and 雪山飛狐 share one group.
碧血劍 has none. Eight of the 26 reward scripts have no matching group
update. A rumour may be vague, out of date, or simply a patron offering a
drink. The guide skips conflicting group matches. It repairs two damaged
character sequences for display in K635 and K649, leaving the original
dialogue files untouched.

### One complete route in normal play

I recorded and verified a 373-action CLI replay from a new game (seed 9173,
青城 opening) to collecting 白馬嘯西風. Both guide modes read the same
state at each pause. This run used ordinary travel, decisions, combat and
interaction with no debug positioning or save edits. It included detours
for training and other quests. The action numbers identify this run, not
a minimum route length.

| After action | Inn script | What the configured guide showed |
| --- | --- | --- |
| 8 | K666 | Start at 破廟 (18, 181). |
| 361 | K667 | The open ruins were at (80, 212), even though the player took a route without a map. |
| 369 | K668 | Investigate the secret passage after the guard fight. |
| 370 | K668 | Enter 高昌迷宮 through those ruins. The stone door requires a suitable weapon. This run had 玄鐵劍 and base Attack 109. |
| 372 | K668 | The door is open. Search the chest. |
| 373 | — | The book is in the bag. |

The same inn clue covered three different tasks. The mapped triggers K54,
K59 and K55 were already present together before the passage opened.
Putting the three rules in that order let the guide advance as each event
disabled itself. No quest flag had to be added to the save.

### Where the engine needs help

* After refusing 田歸農 at the inn, K4 still permits a change of mind until
  K5 advances the rescue. Accepting instead installs K32 at 閻基居 and K33
  at 苗人鳳居. Later, both K13 on the rescue path and K32 on the ambush path
  set the same rumour, K639. One route now needs a duel and the other needs
  two companions. The live talk and step triggers distinguish them.
* 闖王軍刀 comes from 胡斐's personal inventory on recruitment. A search
  for a direct item grant misses it. K18 checks which item was **used**
  on the door. The 鴛鴦刀 sockets K203–206 check possession inside an item
  event. For these the guide follows the successful branch past event writes
  to the removal of the same blade. It skips a possession test on its own.
* The chest in scene 65 already has K38 when 狄雲 blocks the way to it.
  Approaching 蕭中慧 at 河洛客棧 can start K740 from a different book.
  An active script on a tile plus an open entrance establishes a possible
  destination. It cannot prove the path is clear, the battle is winnable,
  or the event is the best next step. The configured hints put blockers first.
* K318 is attached to a guard at 黑木崖 from the start, then becomes the
  relevant conversation at 金蛇山洞. A script ID alone can point to the
  wrong map. A scene and, when needed, a slot disambiguate the event.

### Cross-checks against public walkthroughs

The broad routes agree with the [鐵血丹心 1.2 walkthrough](https://tiexuedanxin.net/thread-150731-1-1.html),
[巴哈姆特's 蒼龍逐日攻略](https://forum.gamer.com.tw/C.php?bsn=10859&snA=456)
and a [1.2 playthrough](https://zhidao.baidu.com/question/63499596/answer/217029107.html).
The local scripts settle several details that matter to a player at the threshold.

| Walkthrough advice | Result in this build |
| --- | --- |
| The [1.2 guide](https://tiexuedanxin.net/thread-150731-1-1.html) describes base Attack above 100 for the 苗人鳳 duel and ethics above 70 for 狄雲. | K15 accepts the hero's base Attack **100–999 inclusive**. K39 and K40 accept ethics **70–100**. Equipment bonuses do not enter the K15 test. |
| The [巴哈姆特 guide](https://forum.gamer.com.tw/G2.php?bsn=10859&sn=193) gives (45, 34) for 闖王寶藏. | K16 and K33 use money **at the time the cave opens**. Below 5,000 opens (45, 34), 5,000–9,999 opens (24, 16), and 10,000 or more opens (64, 51). The guide follows the saved open cave even if the player has since spent the money. |
| The [same walkthrough](https://forum.gamer.com.tw/G2.php?bsn=10859&sn=193) recommends bringing 狄雲 and exceeding 80 ethics for 神照經. | K49 grants 連城訣 first and disables the event. With 狄雲 present, ethics **80–100** also grants 神照經. This is an optional reward at that event, so the warning belongs before taking the book. |
| A [1.2 walkthrough](https://zhidao.baidu.com/question/79776847.html) lists five weapons for 白馬嘯西風 and suggests looking around the desert. | K52 uses the same money bands to open one of three ruins. K59 checks for any of items 36, 37, 43, 55 or 56 **and** base Attack 100–999. |

## Write a hint

Make a UTF-8 JSON array and pass its path after `--guide`. Group the rows
by book for readability. Every condition on one row must hold. Repeat a row
with different conditions for alternatives.

1. Before the book is taken, the **first matching hint** for that book wins.
   Put thresholds and prerequisites above general instructions. Without a
   match, automatic clues and recognized requirements remain available.
2. For a held or placed book, **only `after` hints** are considered. The first
   match is the current hint. Other matches appear as individual pages so the
   player can follow up on several rewards at once. Put these rows before
   the reference pages to show remaining rewards first.
3. A **`page` row** is a reference section. Book sections always appear in
   file order, including the other branch and completed quests. Write one
   action per element in `steps`. Aim for at most eight bullets of 26
   full-width characters each. Longer custom sections continue onto another
   screen, keeping a step together when possible.
4. **江湖行記** can show one short `side` hint alongside its primary hint.
   The first match in each group wins independently. Its pages can use
   `passable` or `picture` to reveal discoveries. Put those pages before
   general reference material to make them easy to find.

```json
[
  {"book":144, "talk":15, "attackBelow":100, "text":"主角本身的攻擊要到 100，兵器加成不算。"},
  {"book":144, "talk":15, "text":"和苗人鳳談話，接受單挑。"},
  {"book":144, "talk":16, "after":true, "text":"再找胡斐拿胡家刀法和藏寶圖。"},
  {"book":144, "page":"有間客棧", "steps":[
    "帶胡斐到有間客棧（78，140）見田歸農",
    "拒絕走正線，答應走邪線"
  ]},
  {"book":156, "scene":46, "talk":318, "text":"帶溫青青進洞，調查遺骨。"},
  {"book":153, "use":217, "missing":201, "to":22, "text":"先去絕情谷找斷腸草。"}
]
```

| Field | Meaning |
| --- | --- |
| `book` | Required on every row. A book item ID, or 0 for 江湖行記. |
| `text` | Required for live hints. A Chinese full stop (。) separates bullets. A book has five lines and a general hint beside item uses has three. |
| `talk`, `use`, `step` | Optional. Specify at most one **script ID** currently bound to conversation, item use or stepping on a tile. `use` alone does not require owning the item. |
| `also`, `unless` | Require a second script to be active, or absent, anywhere among mapped triggers in open scenes. These checks cover all three event channels. |
| `scene`, `slot` | Limit a trigger to a particular scene and optionally its event slot. A slot needs both a scene and a trigger. A scene alone checks whether the entrance is open. |
| `passable` | Array of tiles such as `[{"scene":83,"x":37,"y":39}]`. Each needs an open scene entrance and a walkable tile under the engine's movement rules. Use the native navigation coordinates. This checks the named tiles only. |
| `picture` | A record such as `{"scene":70,"slot":60,"id":2286}`. Matches any of the three event pictures, just like opcode 60. A script may use a picture as a flag even on a tile without an interaction. |
| `to` | Override the suggested destination when a trigger indicates that the player must fetch something elsewhere. Otherwise the matching scene supplies the name and compass coordinates. |
| `have`, `missing` | Item ID in or absent from the bag. |
| `party`, `absent` | Role ID in or absent from the party. |
| `attackBelow`, `ethicsBelow` | Strict upper bound on the hero's base stat. Place the advice for passing that threshold on the next, less restrictive row. |
| `heldBooks` | Exact number of distinct books in the bag, from 0 to 14. Useful for the tournament. |
| `after` | Set to `true` for conditional hints about an already held or placed book. Requires a book other than 0. |
| `side` | Set to `true` for a one-line tip in 江湖行記. Include the location in the text and keep it within 26 full-width characters. |
| `page`, `steps` | A one-line heading and a nonempty list of bullet strings. A book reference contains just these two fields and `book`. A shared page with `book` 0 may also include `picture` or `passable`. |

Reopen the game after editing the [guide](../examples/dragon-guide.json).
Invalid JSON, unknown fields, conflicting conditions and out-of-range IDs
produce a startup error. IDs refer to the local data, so recheck rules when
changing mods. A mapped event can sit behind a locked passage or depend on
another script's picture check. For that reason, the reference pages include
prerequisites and other routes even when the live hint is inconclusive.

### Find and verify IDs

The existing CLI can inspect a scene and an event. Start a game or load a
private checkpoint to see the corresponding live scene records. For example,
the following PowerShell session inspects the board after the Qingcheng opening.

```powershell
$opening = Get-Content examples/qingcheng.jsonl -TotalCount 8
$queries = @(
    '{"tool":"inspect_scene","arguments":{"scene":3}}'
    '{"tool":"inspect_script","arguments":{"id":3,"limit":100}}'
    '{"tool":"inspect_script","arguments":{"id":15}}'
)
$opening + $queries | ./build/Release/kys_cli.exe --mod work/game --save-dir build/guide-probes
```

In a scene, `talk`, `item` and `step` map to the rule fields `talk`, `use`
and `step`. Check the event's `tiles`, then follow the script's event writes
and test the route with `travel`, `navigate` and `interact`. In the script
listing, `offset` pages by instruction count and `pc` counts words.

Run the [native test](../src/tests/guide_tests.cpp) to print all book grants,
rumour groups, stands and opening hints. An optional final argument names a
new directory for offscreen menu captures.

```powershell
./build/Release/kys_guide_tests.exe work/game examples/dragon-guide.json
ctest --test-dir build/Release --output-on-failure
```

CTest skips this integration check when the Dragon directory is absent.
`KYS_GAME` overrides the default directory. The check uses normal play for
the opening, both inn choices, changing sides, the blocked chest and the
金蛇山洞 lead. It uses isolated test records and debug positioning for the
final hints leading to all 26 reward scripts, stat and money boundaries,
all three linked desert mazes, both blade orders, optional rewards and the
book stands. It walks from the kitchen through the passage on all four
school paths, checks each blocker separately, and buys every item offered
by 馮默風. It checks keyboard and pointer navigation and verifies that
each shipped section fits a single screen. It compares the three packed
save files and gameplay RNG before and after menu interaction.

In a separate exploratory run, 34 scenarios reached the intended book using
the installed scripts. These included the three doctors at K346, both ways
through K348, both blade orders, both orders for the halves of the sutra,
and the second decision at 一燈居. Another run followed the tournament,
all fourteen stands and the four island battles. These checks selected
bound events directly, supplied some prerequisites and simulated battle
victories. Only the 白馬嘯西風 replay above used ordinary play from start
to book award. The exploratory runs are outside CTest.
