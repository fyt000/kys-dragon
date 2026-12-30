# DOS 1.2 角色缺字

四个姓名的缺字已存为 `3F 3F`。以下显示名是推定值，只在 R 下标和十字节姓名（含补零）完全匹配时生效。

| R 编号 | 存储姓名 | 默认显示 | 缺字 | 完整十字节特征 |
| --- | --- | --- | --- | --- |
| 502 | 加藤段?? | 加藤段蔵 | 蔵 U+8535 | `A5 5B C3 C3 AC 71 3F 3F 00 00` |
| 506 | 柘植清?? | 柘植清広 | 広 U+5E83 | `CF 43 B4 D3 B2 4D 3F 3F 00 00` |
| 515 | ??珍 | 円珍 | 円 U+5186 | `3F 3F AC C3 00 00 00 00 00 00` |
| 519 | ??本龍馬 | 坂本龍馬 | 坂 U+5742 | `3F 3F A5 BB C0 73 B0 A8 00 00` |

R502、R506、R515 参考[忍者名录](https://tenka.hyqinglan.net/122.html)，其中 R515 只留下“珍”，把握最低。R519 参考[坂本龙马纪念馆](https://ryoma-kinenkan.jp/feat/)。

## 配置

在 `kysmod.ini` 中用 UTF-8 覆盖以下默认值，重启生效。设为 `original` 显示原名，删除键恢复默认。

```ini
[dragon_role_names]
R502=加藤段蔵
R506=柘植清広
R515=円珍
R519=坂本龍馬
```

## 兼容性

- [角色记录](../src/kys_records.h)长 182 字节，姓名占偏移 8–17。只改[显示名](../src/kys_text.cpp)。脚本、改名、[头像](dragon-r-portraits.md)和战斗图匹配仍用原始字节。
- CLI 和 MCP 的 `search` 支持两种姓名。`name` 与原名不同时返回 `stored_name`，`data` 保留原始 91 个字。回放须沿用录制时的配置。

[测试](../tests/test_role_names.py)使用合成记录，无需游戏数据。

```powershell
python -B -X utf8 -m unittest discover -s tests -p test_role_names.py
```
