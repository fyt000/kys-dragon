# Dragon DOS 1.2 · Lost characters in R names

Dragon displays four reconstructed names by default. You can change each
spelling in UTF-8 without editing a game archive, starting a new game or
converting a save. **The original author’s exact choices remain unconfirmed.**

## What was lost

The DOS 1.2 release and the clzr distribution contain the same two literal
ASCII question marks (`3F 3F`) in each affected name. All ten copies of R
checked across the two distributions agree. No decoder can recover which
character those bytes replaced. The installed 589-role table has four names
containing question marks.

Each proposed spelling contains one character outside Big5 and CP950.
Replacing that character with two question marks and encoding the rest as
CP950 reproduces all ten bytes in the corresponding row, including padding.
The rows below are the entire allowlist. IDs are **zero-based array indices**.

| R ID | Stored name | Default display | Missing character | Exact ten-byte signature |
| --- | --- | --- | --- | --- |
| 502 | 加藤段?? | 加藤段蔵 | 蔵 U+8535 | `A5 5B C3 C3 AC 71 3F 3F 00 00` |
| 506 | 柘植清?? | 柘植清広 | 広 U+5E83 | `CF 43 B4 D3 B2 4D 3F 3F 00 00` |
| 515 | ??珍 | 円珍 | 円 U+5186 | `3F 3F AC C3 00 00 00 00 00 00` |
| 519 | ??本龍馬 | 坂本龍馬 | 坂 U+5742 | `3F 3F A5 BB C0 73 B0 A8 00 00` |

### Evidence for the readings

- **R502** has strong support. The [2003 Chinese ninja roster](https://tenka.hyqinglan.net/122.html)
  places 加藤段蔵 between 果心 and 唐泽玄蕃, matching R501–503.
  [Japan’s National Diet Library](https://www.ndl.go.jp/kaleido/entry/33/1.html)
  discusses the origins of this spelling.
- **R506** has strong support. The [same roster](https://tenka.hyqinglan.net/122.html)
  uses 柘植清広. [Iga City’s catalogue](https://adeac.jp/iga-city/catalog/mp000170-100020)
  gives the longer form 柘植三之丞清広.
- **R515** is the least certain. Only 珍 survives. The [2003 roster](https://tenka.hyqinglan.net/122.html)
  and its [2005 reproduction](https://games.sina.com.cn/o/z/cross/2005-05-27/1002230821.shtml)
  list a night raider called 円珍 among many of the same names, in a different
  position. These two articles represent one line of evidence.
- **R519** has strong support. The remaining 本龍馬 and the swordsman group
  fit the spelling and sword training documented by the
  [Kōchi Prefectural Sakamoto Ryōma Memorial Museum](https://ryoma-kinenkan.jp/feat/).

These sources support the readings. They do not establish what source the
mod author used. A shared costume, portrait or title cannot identify a role.

## Change the display names

Add or edit this section in the active game's `kysmod.ini`, save as UTF-8 and
restart Dragon. The values shown are the built-in defaults.

```ini
[dragon_role_names]
R502=加藤段蔵
R506=柘植清広
R515=円珍
R519=坂本龍馬
```

Set any one key to `original` to show its packed name, including the two
question marks. For example, `R515=original` disables only the most tentative
reading. Removing a key restores its compiled default. Unknown IDs are ignored.
Choose names that fit the original menus, usually four CJK characters.
The normal simplified-Chinese display preference still applies.

## Storage and compatibility

- A [packed role](../src/kys_records.h) is 182 bytes. The name occupies bytes
  8–17 and the title occupies bytes 18–27. Four ordinary CJK characters take
  12 UTF-8 bytes. Writing them into that name field would overwrite the title.
  Even the shorter 円珍 cannot be encoded as CP950. The on-disk format,
  `ranger.idx`, script word offsets and the three `rN.grp`, `sN.grp`, `dN.grp`
  files per slot are unchanged.
- [Dragon’s table](../src/mods/dragon.cpp) fixes which IDs and byte patterns
  qualify. [Configuration](../src/mods/mod.cpp) can only change the displayed
  spelling or opt out. The [name lookup](../src/kys_text.cpp) checks the
  actual live or captured role on each read. Changing even one padding byte
  bypasses the override. All four roles share `ListNum=290`.
- Menus, status panels, rosters, battle snapshots, role-based script notices,
  CLI and MCP use the display name. Explicit name editing, instruction 50
  word and string operations, and the offline fighter matcher use the stored
  bytes. Arbitrary dialogue strings containing `??` are left alone.
- CLI and MCP `search` match both names. An ID lookup returns `name` and, if
  different, `stored_name`. The original 91 words remain in `data`.
  Replays compare command results as well as simulation state. Use the same
  spellings when verifying a recording that includes these names. For a
  recording made before this change that reports the damaged names, set
  all four keys to `original`.
- The 227 installed `war.sta` enemy lists never select these four IDs.
  A mod or edited save can still use them. R516–536 share the title 日本忍者
  despite battle 129 being 日本劍客. That title, shortened names, the
  日本戰犯 roster, [shared portraits](dragon-r-portraits.md) and [fighter mappings](../tools/hd/COMBAT.md)
  are outside this repair.

## Verify

Send these JSON lines to `kys_cli --mod work/game` to inspect the original
bytes and both search paths. No save is written.

```jsonl
{"tool":"new_game","arguments":{"seed":9173}}
{"tool":"search","arguments":{"kind":"role","id":519}}
{"tool":"search","arguments":{"kind":"role","query":"坂本龍馬"}}
{"tool":"search","arguments":{"kind":"role","query":"??本龍馬"}}
```

After a native build, run
`python -B -X utf8 -m unittest discover -s tests -p test_role_names.py`.
The [tests](../tests/test_role_names.py) use synthetic records, temporary
save slots and a small script. They require no original game files.
