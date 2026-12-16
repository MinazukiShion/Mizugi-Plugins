# 导出体积分析：为什么“平滑组 FBX”越来越大（2026-12-16）

结论先说：**平滑组/ByEdge 层本身不是主因。** 现有导出体积大、且越加越大的三个确定放大因素是：

1. **我们的写出器完全不压缩 FBX 数组**（数组 encoding=0，raw）；Max / Blender 的导出都用了 FBX 的 zlib 数组压缩（encoding=1）。同一批数组，我们 raw 写入，别人压缩后写入。
2. **UV 是逐角 1:1 写入，没有去重**（`UVIndex` 是 0..N-1 的恒等索引）。实际唯一 UV 只占 1–3%。1test2 的 UV 数组 10.88MB，唯一值只有 0.14MB。
3. **通道越加越多 + 逐角法线**：通用预设写 ByEdge + ByPolygon；Locked / MaxSG 无 SG 回退写逐角 Normals（24B/角）；全通道还要三通道全写；而且 `Edges` 等数组始终写。未压缩时，每加一层都是实打实的 MB。

---

## 1. 压缩：最直接的原因

FBX 7.4 二进制数组头：`count, encoding, compressed_len`；encoding=0 raw，1=zlib。

| 文件 | 大小 | 数组占用 | 数组压缩情况 | 若 zlib（估算） |
|---|---|---|---|---|
| 1test2.fbx（我们 v2.7 通用） | 25.07 MB | 24.77 MB | **0 个压缩数组** | **3.93 MB** |
| 5Cockpit2.fbx（我们 v2.7 通用） | 26.51 MB | 26.21 MB | **0** | **4.45 MB** |
| roundtrip v2.8 universal | 10.28 MB | 9.98 MB | **0** | **1.57 MB** |
| roundtrip v2.8 maxsg / locked | 11.87 MB | 11.57 MB | **0** | **2.26 MB** |
| 轮子5.fbx | 5.02 MB | 4.98 MB | **0** | **0.79 MB** |
| 轮子另一种2.fbx | 1.58 MB | 1.56 MB | **0** | **0.20 MB** |
| Max 12.fbx（3ds Max 2023） | 3.26 MB | 2.79 MB | d 316/349、i 184/983 已压缩 | — |
| Max Flak2.fbx | 0.16 MB | 0.10 MB | d 28/36、i 15/36 已压缩 | — |
| Blender UCtank.fbx | 2.34 MB | 2.12 MB | d 310/321、i 411/535 已压缩 | — |

- 同一模型 UCtank：Blender 原生 **2.34 MB**；我们 v2.8 universal **10.28 MB**、locked **11.87 MB**（4–5 倍）。
- 代码位置：`ExportFBXNative.cpp` `PropI32Array`（约 L109）、`PropF64Array`（约 L114）都写 `WU32(0)` 作为 encoding，然后直接 `WU32`/`WU64` 原样写；没有压缩。
- 读侧没问题：`validate_fbx.py` 和 `fbx_audit.py` 都支持 encoding=1；`ufbx.c` 自带 DEFLATE 解压；Blender/Max 都读压缩数组。**只差写侧实现**（需要一个 zlib/miniz 压缩器；ufbx 里只有解压实现）。
- 注意：zlib 估算用 Python level 6，实际写入会有少量头开销；1test2 预计 **4–6 MB** 量级（仍是 4–6 倍缩小）。

## 2. 逐项数组：谁在占体积

| 文件 | 最大项（raw MB） |
|---|---|
| 1test2（25.07MB） | UV 10.88、Vertices 4.27、PVI 2.72、UVIndex 2.72、Smoothing 1.82、Edges 1.53、Materials 0.83 |
| 5Cockpit2（26.51MB） | UV 10.88、Vertices 4.27、PVI 2.72、UVIndex 2.72、Smoothing 1.89、Edges 1.53、Materials 0.83、Normals 0.77 + NormalsIndex 0.59 |
| roundtrip universal（10.28MB） | UV 4.53、Vertices 1.71、PVI 1.13、UVIndex 1.13、Edges 0.59、Smoothing 0.59、Materials 0.30 |
| roundtrip maxsg/locked（11.87MB） | UV 4.53、Vertices 1.71、PVI 1.13、UVIndex 1.13、NormalsIndex 1.13、Normals 1.04、Edges 0.59、Materials 0.30 |
| Max 12.fbx（3.26MB） |（解压后）Normals 7.82、Vertices 1.92、PVI 1.30、Edges 0.68 —— **它也是逐角法线，只是压缩了** |
| Blender UCtank（2.34MB） |（解压后）Vertices 1.71、UV 1.68、PVI 1.13、NormalsIndex 1.13、UVIndex 1.13、Normals 1.06、Edges 0.59 |

→ **顶点/UV/索引/法线才是大头；ByEdge+ByPolygon 在 1test2 合计约 2.6MB raw（压缩后很小）**。

## 3. UV 没有去重（第二大原因）

`ExportFBXNative.cpp` L503：
```cpp
u.uv.push_back(uv.u); u.uv.push_back(uv.v);
u.indices.push_back((int32_t)u.indices.size());
```
`UV` 数组按角逐个 push，`UVIndex` 是恒等索引；虽然写的是 `IndexToDirect`，实际上没有去重。实测：

| 文件 | UV 条目 | 唯一 UV | 唯一率 | UV raw | 唯一后 raw |
|---|---|---|---|---|---|
| 1test2 | 713,258 | 9,490 | 1.3% | 10.88 MB | 0.14 MB |
| roundtrip universal | 297,041 | 9,286 | 3.1% | 4.53 MB | 0.14 MB |
| 轮子另一种2 | 50,672 | 612 | 1.2% | 0.77 MB | 0.01 MB |

- 法线已经做了去重（`Normals` 1.04MB + `NormalsIndex` 1.13MB，唯一法线约 43k）；UV 没做，对比 Blender UCtank 的 UV 1.68MB（约 105k 唯一）+ UVIndex 1.13MB。
- 去重后 raw 直接省 10.7MB（1test2）/ 4.4MB（UCtank）；对压缩后的最终文件节省会小一些（重复值本来就好压），但内存/解析/未压缩回退都受益。两项都值得做。

## 4. 为什么会有“越来越大”的感觉

1. **通道在变多**：v2.5 前后开始写 ByEdge+ByPolygon；MaxSG 无 SG、Locked 等情况写逐角 Normals；全通道（三通道）会再加一层法线。未压缩时，逐角法线是 24B/角（1test2 的 713k 角 → 17MB raw！只是目前通用预设不写；Locked/MaxSG 回退才会写）。
2. **法线/UV 是逐角数据**：面数一多，代价按角数线性增长；UV 又没去重，等于双倍。
3. **重复往返/换预设**：每次从“轻量层”（ByEdge/ByPolygon）切到“法线层”（Locked/MaxSG 回退/作者法线）或增加 UV 通道，文件都会明显变大；因为没有压缩，这种增长特别显眼。若同一文件反复往返后还在变大，需要检查是否有重复层/重复 UV 通道（给我前后两个文件，我用 `fbx_channels.py` 逐字段 diff 可确认）。
4. 具体到 `轮子5`（5.02MB，9 geoms）vs `轮子6`（0.89MB，3 geoms）：主要是几何量/UV 量不同（UV 2.35MB vs ~0.7MB），不是平滑组层本身。

## 5. 修复建议（按收益/风险）

| 优先级 | 改动 | 预计效果 | 风险 |
|---|---|---|---|
| **P0** | 数组写入加 zlib/miniz 压缩（encoding=1；压缩后不更小则回退 raw） | 1test2 25→~4–6MB；5Cockpit2 26.5→~4.5–6MB；roundtrip 10.3→~1.6–2.5MB；最大 4–6 倍 | 低；读侧（ufbx/Blender/Max/我们的校验器）都支持；需引入 zlib/miniz 单文件 |
| **P1** | UV 去重（(u,v)→index hash map），写唯一 UV + 真实 UVIndex | raw：1test2 UV 10.88→0.14MB；UCtank 4.53→0.14MB；压缩后额外节省 | 低；需回归 Blender/Max/UV 一致性 |
| **P1** | 按 profile 精简层：可编辑/通用不写 Normals；Max 不写 ByEdge；无 ByEdge 时可考虑不写 Edges；全通道才三通道 | 减少 raw 体积与解析负担 | 低；需与 D1/D3 一致 |
| **P2** | 法线已有去重；可评估 float32 法线/UV（`f` 类型） | raw 再约减半 | 兼容性需测；压缩已能解决大部分，不优先 |
| **P2** | 增加体积/幂等回归：export→import→export 对比层数、数组计数、文件大小；validator 报告压缩率 | 防止以后再次“越滚越大” | 低 |

**建议顺序**：先做 P0 压缩 + P1 UV 去重（不改任何语义、不改变层内容，只改编码），再推进 D1 的全通道/外观优先（否则逐角法线 + 未压缩会让文件再翻倍）。两项完成后，再谈是否给 SG 预览加权重模式、按对象接管等语义改动。

需要的话我现在就可以开 `fbx-roundtrip` 分支做这两项（带回归：1test2/5Cockpit2/UCtank roundtrip/轮子另一种2 → 大小、层、Blender 导入、validator）。

---

## 6. 已实现（2026-12-16，ExportFBXNative v2.10）

按上述 P0（zlib 压缩）+ P1（UV 去重）实现（未改语义；内置 miniz，`third_party/miniz`）：

| 文件 | 改前 | 改后 | 备注 |
|---|---|---|---|
| 轮子另一种2 universal | 1.66 MB | **0.15 MB** | 11×；maxsg 1.59→0.15；locked 2.11→0.41 |
| UCtank universal | 10.28 MB | **1.49 MB** | 6.9×；数组 747 压缩 / 2 raw；raw 5.59→1.13MB |
| UCtank maxsg/locked | 11.87 MB | **2.22 MB** | 5.3×；852 压缩 / 4 raw；raw 7.18→1.82MB |
| 1test2（预期） | 25.07 MB | ~4–6 MB（zlib 估算 3.93；未重导出实测） | 待重导出确认 |

验证：
- 数组编码：新文件 `d`/`i` 全为 encoding=1；`fbx_channels`/validator/ufbx/Blender 均能读。
- UV：`轮子另一种2` 3 个网格逐角 UV 对比**完全一致**（mismatch=0，maxdiff=0）；`UVIndex` 现在是真实去重索引。
- Blender 5.3：universal sharp=121,504（与改前一致）/ 轮子 sharp=12,757；无 custom 属性；可编辑路径不变。
- UCtank 往返：`failures=0`（74,713 顶点 / 297,041 角，locked max 8.56e-8）。
- validator：新文件 PASS（仅原有非流形警告）。
- 未做：1test2/5Cockpit2 实测重导出；`Edges`/层按 profile 精简；`Locked` 的 SG 预览干扰（见下）。

**顺带确认的另一个问题（已由 SG v3.16 修复）**：`轮子另一种2` 的 Locked 往返 normals 不一致（13,088/50,672）不是导入/导出法线错误——**关掉 SmoothingGroup 插件后同一测试 0 failures**；原因是 SG 预览在原始 import（有 mask）时激活，宿主清空文档再导入 Locked（无 mask、作者法线）时预览仍处于激活状态并重算，覆盖了 FIX。SG v3.16 加守卫：自动接管的预览在当前文档无真实 mask 或有作者法线时跳过；现在三预设往返全部 **0 failures**（locked max 1.33e-7），行为矩阵不变。


## 实测（2026-12-16，Export v2.15）

用真实文件导入→导出（zlib 压缩、默认单 FBX 目标、无界面）：

| 文件 | 输入大小 | 对象/顶点/面 | 导入耗时 | universal | maxsg | locked |
|---|---|---|---|---|---|---|
| `1test2.fbx` | 26.3 MB | 99 / 186,414 / 218,575 | 6.72 s | 9,772,476 B / 1.73 s | 9,704,620 B / 1.67 s | 9,664,108 B / 1.66 s |
| `5Cockpit2.fbx` | 27.8 MB | 98 / 186,414 / 218,575 | 5.92–7.66 s | 7,635,692 B / 1.70 s（Face 0/1 后；前 7,642,204） | 7,550,636 B / 1.52 s | 7,518,060 B / 1.83 s |

- 结论：真实大文件导出 **7.5–9.8 MB**、每个预设 1.4–1.8 s；之前 4–6 MB 的估算偏低（Normals + 层数据占大头）。1test2 与 5Cockpit2 顶点/面数相同但层数据不同，所以 1test2 更大。
- 实测日志：`D:\Mizuhoudit\size_probe\*_audit.txt` 与 `*.fbx.log`（FBX 本体已清理以省磁盘）。
