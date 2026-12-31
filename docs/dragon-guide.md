# 攻略数据格式

```powershell
./build/Release/kys-dragon.exe --mod game-data --guide examples/dragon-guide.json
```

单用 `--guide` 启用自动索引，附加 [UTF-8 JSON 规则](../examples/dragon-guide.json)补充路线和奖励。省略选项时不建索引。修改后重启，未知字段、条件冲突或编号越界会报错。

## 匹配顺序

每次打开攻略时读取当前状态。同一条规则的条件全部满足才匹配，备选条件分行写。先写门槛，再写通用提示。

- 取书前每本书取首条匹配。持有或放置后只匹配 `after`，首条作提示，其余分页。
- 江湖行记的主提示和 `side` 分别取首条匹配。参考页按文件顺序展示，建议每页最多 8 步，每步不超过 26 个全角字符。

```json
[
  {"book":144, "talk":15, "attackBelow":100, "text":"主角基础攻击需达到 100。"},
  {"book":144, "talk":15, "text":"和苗人凤交谈，接受单挑。"},
  {"book":144, "talk":16, "after":true, "text":"再找胡斐拿胡家刀法和藏宝图。"}
]
```

| 字段 | 约束与含义 |
| --- | --- |
| `book` | 必填。天书物品编号，0 表示江湖行记。 |
| `text` | 动态提示必填。按中文句号“。”分条。天书提示可占五行，物品用途旁的通用提示可占三行。 |
| `talk`、`use`、`step` | 最多指定一项，值为交谈、使用物品或踏入地块当前绑定的**脚本编号**。仅指定 `use` 不检查是否持有物品。 |
| `also`、`unless` | 在所有已开放场景的三类地图触发器中，要求另一脚本存在或不存在。 |
| `scene`、`slot` | 限定场景及可选的事件槽。指定槽位时须同时指定场景和触发器。单独指定场景只检查入口是否开放。 |
| `passable` | 地块数组，如 `[{"scene":83,"x":37,"y":39}]`。按原生寻路坐标检查每个给定地块的场景入口和可通行性，不验证整条路线。 |
| `picture` | 如 `{"scene":70,"slot":60,"id":2286}`。与指令 60 一样匹配三张事件图中的任一张。无交互地块上的图片也可能是脚本标记。 |
| `to` | 需要去其他地点取物时覆盖建议目的地。默认使用匹配场景的名称和罗盘坐标。 |
| `have`、`missing` | 背包中有或没有指定物品。 |
| `party`、`absent` | 指定角色在队或不在队。 |
| `attackBelow`、`ethicsBelow` | 主角基础属性必须严格小于给定值。达标后的提示写在下一条限制较少的规则中。 |
| `heldBooks` | 背包内不同天书的准确数量，取值 0 至 14，适用于大会判断。 |
| `after` | 设为 `true` 时匹配已取得或已放置的天书，`book` 不能为 0。 |
| `side` | 设为 `true` 时作为江湖行记的单行提示。正文需带地点，限 26 个全角字符。 |
| `page`、`steps` | 单行标题和非空步骤列表。天书参考页只含这两项和 `book`。`book` 为 0 的共用页还可加 `picture` 或 `passable`。 |

## 自动索引

- 指令 2、32 发放物品 144–157。指令 4 和持有、扣除模式关联物品触发器。K693 检查十四本书，K929–942 对应场景 25 的书架槽 79–92。
- 分支按事件判断，合流后可能无法追溯。K507 两条线都有 K664，须用 K510、K511 区分。K348 可绕过品德检查。事件已绑定也不保证路线可达。
- 客栈传闻冲突时跳过。《飞狐外传》和《雪山飞狐》共用一组，《碧血剑》无对应组。K635、K649 只修正显示乱码。

## 查询编号与验证

```powershell
$opening = Get-Content examples/qingcheng.jsonl -TotalCount 8
$queries = @(
    '{"tool":"inspect_scene","arguments":{"scene":3}}'
    '{"tool":"inspect_script","arguments":{"id":3,"limit":100}}'
    '{"tool":"inspect_script","arguments":{"id":15}}'
)
$opening + $queries | ./build/Release/kys_cli.exe --mod game-data --save-dir build/guide-probes
```

场景字段 `talk/item/step` 对应规则的 `talk/use/step`。脚本 `offset` 按指令分页，`pc` 按 16 位字计数。

[规则测试](../src/tests/guide_rules_tests.cpp)用临时生成的数据检查字段和编号，在默认测试中运行。[攻略集成测试](../src/tests/guide_tests.cpp)读取已初始化的游戏副本，核对发书点、传闻、书架和开局提示。可追加新目录保存截图。

```powershell
./build.ps1 -IntegrationTests
./build/Release/kys_guide_tests.exe game-data examples/dragon-guide.json
```
