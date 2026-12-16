# Phase A 发现（2026-12-16 上午）

工具：
- `D:\Mizuho\audit\tools\fbx_channels.py`：逐 Geometry 通道盘点（G=ByPolygon、S=ByEdge、N=Normals；层序/冲突/分类）。输出 `audit\roundtrip_tmp\channels_20261216.{json,md}`。
- `D:\Mizuho\audit\roundtrip_tmp\bl_roundtrip_matrix.py`：Blender 5.3 headless 参考矩阵（A2）。输出 `audit\roundtrip_tmp\bl_ref\`。
- `D:\Mizuho\audit\tools\normal_classify.py`：把存储法线与“按 SG/边推导的预览”比较，并对比 angle/area 加权（A3）。输出 `audit\roundtrip_tmp\normal_classify_*.{json,txt}`。

---

## A1 通道盘点（重要：现有样本的来源）

| 文件 | Creator | 几何 | 通道组合（通道检查器） |
|---|---|---|---|
| 轮子另一种2.fbx | ExportFBXNative **v2.7** | 3 | G+S(一致)=3；层序 ByEdge[0] ByPolygon[1] |
| 轮子6.fbx | ExportFBXNative **v2.7** | 3 | G-only=3（ByPolygon 位掩码；无 ByEdge/法线） |
| 1test3.fbx | ExportFBXNative **v2.7** | 96 | G+S(一致)=88，G+S(显式冲突)=8 |
| 1test2.fbx | ExportFBXNative **v2.7** | 97 | G+S(一致)=91，G+S(显式)=1，S-only=5 |
| 5Cockpit2.fbx | ExportFBXNative **v2.7** | 97 | G+S(一致)=78，N-only=19 |
| UCtankSmooth.fbx | ExportFBXNative **v2.4** | 107 | G+N：位掩码=73、全零 mask=33、0/1 歧义=1；无 ByEdge |
| uv_texture_output.fbx | ExportFBXNative **v2.5** | 1 | G+S(一致)=1 |
| **UCtank.fbx** | **Blender (stable FBX IO) 5.2.2 LTS** | 107 | **N-only=107**（无 G/S；RA/RO 均缺） |
| **修正版.fbx** | **Blender 5.3** | 97 | **N-only=97** |
| **0001.fbx** | **Blender 5.3** | 96 | **N-only=96** |
| roundtrip_v270_universal/maxsg/locked | ExportFBXNative v2.8 | 107 | universal=S-only；maxsg/locked=N-only；RA=1/RO=3 |

**关键更正**：
1. **当前样本里没有一份 Max 原生导出**。`轮子另一种2`、`轮子6`、`1test3`、`1test2`、`5Cockpit2`、`UCtankSmooth`、`uv_texture_output` 全是我们 ExportFBXNative 的旧版重导出；只有 `UCtank`（Blender 5.2.2）和 `修正版`/`0001`（Blender 5.3）是外部工具原生。此前把 `1test3` 的 166,657 条冲突当成“Max 原生行为”不严谨：它可能来自“原始数据 + 我们的链路”；需要原始 Max 文件或新的 Max 参考文件。
2. **`UCtank.fbx` 是 Blender 的法线文件（N-only），不是 ByEdge**。导入日志里的 `edge_state_explicit=107` 是 ImportFBX 从法线**推断**出来的 edge_state（`inferEdgeState`），不是文件里的 ByEdge。日志字段名容易误读，C1 建议拆成 `edge_state_file` / `edge_state_inferred`。
3. `UCtankSmooth.fbx` 是 v2.4 重导出，33 个网格 mask 全零但仍带平滑法线；它同时具有 G 与 N，是“G 非权威 + N 权威”的典型。
4. Blender 导出文件的 RA/RO 都缺；我们 v2.8 已写 RA=1/RO=3（上一轮修复）。

其他：
- 我们的导出层序固定：ByEdge[0] → ByPolygon[1]；Blender 每个文件只有一个 smoothing 层；Name 为空（我们叫 MQSharpEdges/MaxSmoothingGroups，外部不读）。
- 0/1 歧义：`ByPolygon` 值全在 {0,1} 时，无法区分“Max 组 1 的位掩码”与“Face 0/1 平滑标记”；`UCtankSmooth` 1 个网格、Blender Face 导出属于后者。分类器标为 `0/1-ambiguous`，C1 需注意。
- 冲突：`1test3` 8 个显式网格；`1test2` 1 个；其余 G+S 一致。当前数据里 G 与 S 大冲突只出现在 8 个网格，与之前“大面积”印象不同（大面积 166k 边集中在少量网格；详见 channels md）。

### A1b Max 原生样本（09:45 新发现）

在磁盘上找到了**真正的 Max 2023 导出**，并核对了来源：

- `C:\Users\LENOVO\Documents\3ds Max 2023\export\*.fbx`（40 个，Creator=`FBX SDK/FBX Plugins version 2020.3.1`，即 3ds Max 2023）：可解析的 32 个**全部是 N-only**（无 ByPolygon、无 ByEdge；法线 `ByPolygonVertex/Direct`）；RA 多为 1、**RO 全部缺失**；另外 7 个 0 geometry（只含节点/可能 ASCII）、2 个 ASCII 文件无法用二进制解析器读取（`MogekoMbt.fbx`、`MogekoTankHeavy2.fbx`）。
- `C:\Users\LENOVO\Downloads\12.fbx`、`UCtank_remodel.fbx`（116 geoms）：同为 FBX SDK 2020.3.1 → Max 原生；N-only。
- `C:\Users\LENOVO\Documents\3dsMax\import\MogekoTank279.fbx`、`3dsMax\export\12.FBX`：ASCII 或 0 geom，未解析。

**结论**：**Max 2023 默认导出就是 N-only（只带显式法线）**，与官方文档一致（Smoothing Groups 默认关 → only explicit normals）。`Downloads` 里带 G/S 的 `turret`、`Turret4`、`啊实打实`、`底部1`、`悬挂` 等经 Creator 核对全是我们 ExportFBXNative v2.5/v2.7 的旧导出，不是 Max。

**还没有**：Max 勾选 Smoothing Groups 的导出（ByPolygon 布局 / 层序 / 是否带 ByEdge 仍未知）→ 需要用户提供 M1，或下次用 Max 导出。

对 Max 默认文件跑 `normal_classify`（N-only → 推断边）：
- `Flak2`/`Flak3`：derived=4（误差精确 0）、custom=5（mean 1.2–3.4°，max 24–47°）；
- `Mogeko`：custom（mean 7.3°，>2° 93.8%）；
- `test`（Max export）：custom（mean 0.93°，max 180°，4.6% 角 >2°）；
- `Building`：derived。
→ Max 默认法线不全是“锐边可推导”的；不少与 SG 预览差 1–7°，且 Max 文件里**没有组信息**可供重算。**Max→MQ→Max 默认链路（N-only）必须默认保法线**；若用只写 ByEdge 的“可编辑”预设，Max 端会丢外观。

---

## A2 Blender 5.3 参考矩阵

场景：`PlaneGroups`（2×2 平面，全部 smooth，x=0 两条边 sharp → 两个平滑岛）、`CubeSharp`（立方体，全部 smooth、12 边全 sharp）、`CustomNormal`（四边形，自定义 split normals 倾斜 20.5°）。
导出：Blender 5.3 `mesh_smooth_type` = OFF/FACE/EDGE/SMOOTH_GROUP。
导入：`use_custom_normals=True/False`。

### 导出层（通道检查器）

| 模式 | 文件 | 通道 |
|---|---|---|
| OFF（默认 Normals Only） | `bref_5_3_normals_only.fbx` | N-only |
| FACE | `bref_5_3_face.fbx` | ByPolygon(0/1) + N |
| EDGE | `bref_5_3_edge.fbx` | ByEdge + N |
| SMOOTH_GROUP | `bref_5_3_smoothgroups.fbx` | ByPolygon(位掩码) + N（2 位掩码 + 1 全 1 的 0/1） |

结论：**Blender 所有模式都写法线**；Smoothing 只是加哪一层。RA/RO 均缺。

### 导入行为（摘要）

| 源 | Custom Normals | 结果（关键） |
|---|---|---|
| Normals Only | 开 | 有 custom_normal；CubeSharp sharp=12（导入器从法线不连续重建了锐边）；PlaneGroups sharp=0；法线保留 |
| Normals Only | 关 | **全部 smooth、sharp=0**；CubeSharp 硬边丢失（只有法线没平滑标记） |
| Face | 关 | 按 face 0/1；本场景全 smooth，故 sharp=0；flat 面应可保留（未加 flat 测试面） |
| Edge | 开/关 | **ByEdge 恢复锐边**：PlaneGroups sharp=2、CubeSharp sharp=12；custom off 时法线域 CubeSharp=FACE（等效平面着色）、Plane=CORNER |
| Smoothing Groups | 关 | **组边界丢失**：PlaneGroups sharp=0、CubeSharp sharp=0、全部 smooth（Blender 只按 0/非 0 判面；组间硬边不保留） |
| Smoothing Groups | 开 | custom normals 保外观；sharp 由导入器从法线重建 |
| 我方 universal（ByEdge-only） | 开/关 | 都恢复 sharp=121,504；无 custom_normal；custom 开关无影响（可编辑路径成立） |
| 我方 maxsg/locked（N-only） | 开 | 有 custom_normal，sharp=121,625（由法线重建） |
| 我方 maxsg/locked（N-only） | 关 | **全部 smooth、sharp=0、POINT**（外观丢） |

### 对设计的直接结论

1. **给 Blender 可编辑**：必须提供 **ByEdge**；只给 Normals → 关掉 Custom Normals 后全平滑；只给 ByPolygon mask → 组边界丢（还是全平滑）；MaxSG 预设不要给 Blender。
2. **给 Blender 保外观**：Normals 有效（Custom Normals 默认开）；推荐 **Normals + ByEdge**：默认走法线；用户关 Custom Normals 后还能退到锐边重算，而不是全平滑。
3. **给 Max**：ByEdge 无意义；ByPolygon 或 Normals（或两者）才是通道；这与文档一致（待 Max 实机确认层序/开关）。
4. Blender 导出默认 Normals Only + 所有模式都带法线 → 从 Blender 来的文件大概率是 `N-only` 或 `S+N`/`G+N`；我们的导入必须能正确识别“法线是作者/自定义还是可推导”，否则要么丢掉法线外观，要么无法保持旋转。
5. 与官方源码一致：ByEdge 0=sharp/1=smooth；ByPolygon 0/非 0 布尔；只读第一层。

---

## A3 法线：作者 vs 可推导

工具 `normal_classify.py`：按导入/预览规则（mask/ByEdge/推断边）生成 **unweighted（=SG 预览）**、angle-weighted、area-weighted 三种候选中角法线，与文件存储法线逐角比较；统计 mean / max / >2° / >10° 等。

### 判定口径

- **strict**（当前脚本 `classify`）：最佳权重下 `frac_gt2 <= 1%` 且 `frac_gt5 <= 0.2%`。
- **lenient**（本报告附加，用于看“主要是权重差异还是真自定义”）：最佳权重下 `frac_gt2 <= 3%` 且 `mean <= 1.0°`。

### 结果

| 文件 | 有法线几何 | strict | lenient-derived | 说明 |
|---|---|---|---|---|
| Blender 参考 4 种模式（测试场景） | 3×4 | derived=2, custom=1（每种模式） | — | `CustomNormal` 20.5° 被正确识别；`Plane/Cube` derived |
| **UCtank.fbx**（Blender 5.2.2，N-only） | 107 | derived=84, derived_area=6, custom=17 | **105 / 107** | 仅 2 个真 custom：`Cockpit_Console_Housings`（180° 坏角，1% 角 >2°）、`Cockpit_Scroll_Wheels`（mean 1.13°，7.4% 角 >2°） |
| **roundtrip maxsg / locked**（我们的 v2.8，N-only） | 107 | derived=81, derived_area=8, custom=18 | **105 / 107** | 与 UCtank 基本一致（同一批法线）；2 个 custom 同 UCtank |
| **UCtankSmooth.fbx**（我们的 v2.4，G+N） | 107 | custom=77, derived=30 | 32 / 107 | 许多网格 mask 与法线冲突（mean 2–9°，>2° 25–72%）；33 个全零 mask；**G 非权威、N 为准** |
| **修正版.fbx**（Blender 5.3，N-only） | 97 | custom=67, derived=26, derived_angle=4 | 39 / 97 | 大量真 custom 法线（mean 0.09–4.45°，>2° 1.3–48%） |
| **0001.fbx**（Blender 5.3，N-only） | 96 | custom=62, derived=23, derived_angle=11 | 50 / 96 | 同上；一半以上不是纯锐边可推导 |
| **5Cockpit2.fbx**（19 个 N-only） | 19 | custom=18, derived=1 | 2 / 19 | 这 19 个是**真自定义法线**（mean 0.25–2.8°，>2° 2–59%） |

### 关键结论

1. **Blender 默认的平滑法线（UCtank）大部分可推导，但用的是 angle/area 权重，不是我们的 unweighted SG 预览。** 严格按 SG 预览比会误报 17 个 custom；放宽到最佳权重后 105/107 可推导，只有 2 个真 custom。
2. **`修正版`/`0001`/`5Cockpit2` 的 N-only 里有大量真自定义法线**，不能一看到 N-only 就当 derived；必须比较。
3. **若把 angle/area-derived 也当 derived 并在旋转/接管时重算为 SG 的 unweighted 预览，外观会有变化**：UCtank 上 mean 约 0.0–0.5°、个别网格最大 12–180°（坏角/退化）；`Cockpit_Scroll_Wheels` mean 1.13°。是否接受这一变化，是 D2/D4 的核心。
4. 可选的第三条路：给 SG 预览增加权重模式（angle/area）或保留原 FIX 并在旋转时按原权重重算；这属于 C2 的实现选择，需先定 D2/D4。
5. `UCtankSmooth` 的 G+N 冲突不是“算错”——mask 与法线本来就不一致（v2.4 旧数据）；它正好证明“G 非权威”需要单独标记（不能按 mask 自动接管）。

### 补充：多 smoothing 层的读取顺序（Blender 5.3 实测）

| 文件 | 层 | Custom 开/关 | Blender 结果 |
|---|---|---|---|
| `轮子另一种2.fbx` | ByEdge[0] + ByPolygon[1]，无 N | 开/关相同 | sharp=**14,237**（=ByEdge 硬边数），无 custom 属性 → **Blender 读第一层 ByEdge，忽略第二层 ByPolygon** |
| `1test2.fbx` | ByEdge[0] + ByPolygon[1]，无 N | 开/关相同 | sharp=102,888；无 custom → 同上 |
| `5Cockpit2.fbx` | 78 个 ByEdge[0]+ByPolygon[1]（无 N） + 19 个 N-only | 关 | 78 个 CORNER（ByEdge 恢复，sharp 合计 224,952）；19 个 POINT、sharp=0（N-only 丢外观） |
| 同上 | 同上 | 开 | 97 个 CORNER；19 个带 custom normal；sharp=277,405（导入器又从法线重建了部分锐边） |

→ 证实：**ByEdge 放第一层、ByPolygon 放第二层** 对 Blender 有效；混合文档按对象表现不同（78 可编辑 + 19 靠法线），支持“按对象 profile”而不是文档级。
