# 3ds Max 2023 实机发现（2026-12-16）

环境：`D:\Autodesk\autodesk\3ds Max 2023`（2023.3 Update）。桌面快捷方式 `Change Graphics Mode - 3ds Max 2023.lnk` = `3dsmax.exe -h`。
自动脚本：`3dsmax.exe -U MAXScript <script.ms>` 启动新实例运行；脚本末尾 `quitMax #noPrompt`。
Max FBX 导入日志：`C:\Users\LENOVO\Documents\3dsmax\FBX\3dsMax2023_X64\Logs\2020.3.1\max2023imp.log`（运行中的 Max 会锁文件；目前只记录文件名，错误详情需开 Generate Log Data）。

## 1. Max 2023 FBX 导出格式（实测）

| | 文件 | 结果 |
|---|---|---|
| M2 默认导出（SmoothingGroups=false） | `audit/max_ref/max_M2_default.fbx` (18,656 B) | **N-only**：无 LayerElementSmoothing；Normals ByPolygonVertex 384；Edges 192；FBX **7700** |
| M1 勾选 Smoothing Groups（true） | `audit/max_ref/max_M1_sg.fbx` (19,488 B) | ByPolygon **bitmask** 96：1×24、2×24、4×24、**3×12（重叠组 1+2）**、0×12（flat）；Normals 384；FBX 7700 |
| M1 大网格（5400 面） | `audit/max_ref/max_M1_large.fbx` (92,720 B) | 全数组 **zlib encoding=1**：Smoothing 5400 ints → 150 B；mask 1/2/4/8/3/0 各 900 面；FBX 7700 |
| M3 自定义法线 | — | **待生成**（Max 启动不稳定/待补） |

- Max 2023 写 **FBX 7700**（节点头 25 字节：64-bit endOffset/numProps/propBytes）；Blender 5.3 写 7400（13 字节）；我们写 7400。
- Max 导出默认 **SmoothingGroups=false** → N-only；勾选后才有 ByPolygon。
- Max 导入开关实测（参考 Max 自己的文件）：
  - `max_M1_sg.fbx` + SmoothingGroups=true → 组完整还原：1×24、2×24、4×24、3×12、0×12（**重叠组保留**）；
  - `max_M1_sg.fbx` + SmoothingGroups=false → 组全 0；
  - `max_M2_default.fbx`（N-only）+ SG=true → Max 从法线反推组（9,1,2,4,3,6,5,12 等）；SG=false → 全 0。
  - 与官方文档一致：组/法线不能同时保留，导入开关二选一。

## 2. 对导入器的修复（ImportFBX v1.9.7）

- raw mask 读取器：新增 FBX 7.5+（25 字节节点头，64 位偏移）；`version >= 7500` 不再拒绝。Max 2023 的 7700 + zlib mask 现在可读。
- 实测：
  - `max_M1_sg.fbx`：`raw_mask_hits=1/misses=0, sg_islands=0, sg_faces=84, mask_fallback_meshes=0`（修前 0/1、回退 2 岛、84 面）；mask 1/2/4/3/0 与重叠 3 保留。
  - `max_M1_large.fbx`：`raw_mask_hits=1/misses=0, sg_islands=0, sg_faces=4500`（修前回退；5400 面含 900 flat）。
  - `max_M2_default.fbx`（N-only）：`raw 0/1, sg_faces=0`；**`edge_state_explicit=0, derived=1`**（修复前 inferred 被标 explicit）。
  - 我们 v2.10 压缩文件与 Blender 大文件仍正常（raw 3/0；107/0）。
- 仍待：Max 导入我们文件（见下）。

## 3. 关键问题：Max 2023 拒绝导入我们的 FBX 导出

- `importFile <our.fbx> #noPrompt using:FBXIMP` → **`false`、0 objects**；Max FBX 导入日志只记录文件名，无错误文本。
- 对照：
  - Max 自己的 `max_M1_sg.fbx` / `max_M2_default.fbx` → 导入成功。
  - Blender 5.3 的 `bref_5_3_smoothgroups.fbx` / `uctank_sg.fbx`（7400、压缩、3/107 对象）→ 导入成功。
  - **我们的导出全部失败**：`plane_rt_universal/maxsg/locked.fbx`（v2.10）、`roundtrip_v270_universal.fbx`、`轮子另一种2.fbx`、`audit/roundtrip_tmp/plane_in/wheel2.fbx`（旧未压缩 v2.7 也失败）。
- 已排除（逐项变体仍失败，均 `importFile=false`）：
  - 材质/贴图、UV、法线、平滑层、Edges、Layer 节点；
  - BBox/Geometry Properties、Model 额外属性、压缩（raw 数组也失败）、SceneInfo、References 空节点 null record、PropertyTemplate（无模板）、LayerElementSmoothing Version 102；
  - 甚至“仅 Vertices + PolygonVertexIndex + 最小 Model”的 core-only 变体也失败。
  - 结论：问题在**文件核心（头部/GlobalSettings/Documents/Definitions/Objects/Connections/Geometry-Model 基础字段）** 或数组/命名等 core 层；不是我们最近加的层/材质/压缩。
  - 旧 v2.7 文件同样失败 → **不是 v2.10 回归，是导出器一直与 Max 不兼容**（与“除了 Blender 导出之外功能都是坏的”一致）。
- 用户 GUI 手动导入也**没有任何错误提示**，只是场景为空；打开 `Generate Log Data` 后 `max2023imp.log` 仍只有文件名。因此只能做二进制对照。

### 3.1 二进制对照结果（2026-12-16，`audit/tools/fbxswap2.py`）

`fbxswap2.py` 可把 FBX 拆成顶层节点并重写（校验：把 Blender 的 `bref_5_3_smoothgroups.fbx` 原样重写后，Max 导入成功、3 个对象）：
- `Blender 节点 + Blender footer` → **导入成功**（3 对象）。
- `Blender 节点 + 我们的旧 footer` → **失败** → **footer 布局不兼容**（我们把 6 字节 padding 放在 top-level null 与 f1 之间；Max/Blender 的 f1 紧跟 null，padding 在 f1 之后）。已在导出器 `FbxWriter::Close` 修正（padding 移到 f1 后），但仅此不够。
- `我们的节点 + Blender footer` → 仍失败；逐项替换 FBXHeaderExtension / GlobalSettings / Documents / Definitions / Takes / FileId 等仍失败。
- `我们的 Objects + Connections` 放进 Blender 的 header/defs/objects 框架 + Blender footer → Max **崩溃**（`EXCEPTION_ACCESS_VIOLATION` at 0xa43ae96f）。说明我们的**对象/连接图（或 Definitions 与对象组合）**本身不符合 Max 的 FBX SDK；Blender/ufbx 宽容。
- 结论：导出器 core 有**多处**不兼容：至少 **footer 布局** + **Objects/Connections（可能 Definitions）**；不是单个开关/层/压缩问题；需要按 Blender/Max 的 core 结构重写（header/definitions/objects/connections/footer），再逐步加回层。

- 待做：重写/对照导出器 core（可先做一个“Blender 能导入、Max 也能导入”的最小 core 回归文件，再加层）；修好后才能验证 MaxSG/全通道预设。
- 证据/诊断脚手架：`audit/tools/fbxswap2.py`、`audit/max_ref/*`（M1/M2、日志、swap 变体）。

## 4. 导出器 Max 兼容已修复（v2.11，2026-12-16）

三个根因（全部由二进制对照/换件定位；详见上方 3.1）：
1. **footer padding** 必须在 `f1` 之后（已修，提交 `4097217`）。
2. **`LayerElementSmoothing` Version 必须 102**；101 在 Max 崩溃（已修）。在 Blender 骨架里逐层加回验证：UV/法线/UV+法线正常；**只有 Smoothing 层 Version 101 崩溃**；改 102 后 ByPolygon / ByEdge 都能导入。
3. **`FileId` + `CreationTime` 必须成对一致**；单换任一个都失败；改用已验证对（Blender 的 FileId + `1970-01-01 10:00:00:000`）后，完整导出（含材质/层/3 对象）导入成功。这两个是元数据，不影响内容。

### 4.1 Max 2023 实机导入实测（v2.11）

三个预设全部导入成功：`objects=3`，面数 3152/480/9792。

| 文件 / Max 导入 SG | Max 结果 |
|---|---|
| `FBX Max 平滑组`（仅 ByPolygon） | SG 开：组 = mask，**逐面一致**（obj119 0x2695/1x263/2x99/4x64/8x31；obj1 0x216/1x192/2x72；obj3 0x5460/1x4284/5x48；含重叠 8 等）；SG 关：全 0 |
| `FBX 锁定外观`（仅 Normals） | SG 开：Max 从法线反推组（obj119 0/1/2；obj1 1/2/4/0；obj3 0/5/6）；SG 关：全 0 |
| `FBX 通用 / Blender 可编辑`（ByEdge 第一、ByPolygon 第二） | SG 开：读到 **ByEdge 层**，组不是 mask（obj119 0x1872/1x912/2x346/4x22；obj3 5/6/3/1/14/9 等）；SG 关：全 0 |

**重要结论**：Max 2023 只按**第一个 Smoothing 层**取组；Blender 也只读第一层，但要求 ByEdge 第一才能编辑锐边。**两者对层序的要求相反**：
- Max SG 开要 ByPolygon 第一（或只写 ByPolygon）→ 用 `FBX Max 平滑组`。
- Blender 可编辑要 ByEdge 第一 → 用 `FBX 通用 / Blender 可编辑`。
- 因此默认“通用/全通道”不能同时让 Max SG 开拿到组；后续**选项/预设必须显式选目标**（或允许层序/按目标切层）：`通用/全通道` 需重新定义（建议外观优先时以 Normals 为准、并明确 Max 侧用 MaxSG 或把 ByPolygon 放第一）。
- `FBX Max 平滑组` 已验证可给 Max（组逐面一致）；`FBX 锁定外观` 可给 Max（Normals；SG 关保外观、SG 开由 Max 反推组）。
- 仍待：Max 导入后法线/外观逐角核对（已做，见 4.3）、Max SG 开时法线外观核对、选项/全通道 profile 重构（导出/导入选项已做，见 v2.13/v1.9.8）。

## 4.3 法线往返与 M3（2026-12-16）

MaxScript：`FBXImporterSetParam "SmoothingGroups" false` → 导入 → `FBXExporterSetParam "SmoothingGroups" false` → 导出；逐角法线对比（源 vs Max 往返后，FBX 文件级）：

| 源 → Max → 导出 | 对象/面 | 法线角误差 | 说明 |
|---|---|---|---|
| `plane_rt_locked`（Only Normals） | 3/13424 | **max 0.0000°，>1° 0** | obj119/obj1 面序/顶点序一致；obj3 面序/顶点序被 Max 重排（法线仍逐角 0°） |
| `plane_rt_universal`（Normals+ByPolygon+ByEdge） | 3/13424 | **max 0.0000°，>1° 0** | 同上 |
| `plane_rt_maxsg`（Normals+ByPolygon） | 3/13424 | **max 0.0000°，>1° 0** | 同上 |
| Max M1（SG off 导入/导出） | 1/96 | max 0.0000° | Max 自身自定义法线保持 |
| Max M2（SG off） | 1/96 | max 0.0000° | 同上 |

- **M3**：`audit/max_ref/max_M3_custom.fbx`（= Max 导入我们的 `locked` 后以 SG off 导出的自定义法线文件，N-only、3 对象）。导入回 MQ：`author_normal_meshes=3 author_marker_stored=3, raw_mask_hits=0/misses=3, sg_faces=0, edge_state_derived=3, mask_fallback_meshes=0` → 作者法线作为 FIX 读入、推断边为 derived。
- 结论：Max 在 SG off 下**逐角精确保留自定义法线（0°）**；我们导出的 Normals 被 Max 接受并原样往返；M3 可被我们的导入器正确读为作者法线（3 网格）。
- 注：M3 由“导入自定义法线→Max 导出”生成（未用 Edit Normals 手工改法线）；若需 Max 原生手工改法线样本可后续补。
- 文件：`max_rt_locked/universal/maxsg.fbx`、`max_rt_max_M1/M2.fbx`、`max_M3_custom.fbx`、`normal_roundtrip.log`。

## 4.2 v2.12 预设重构（按第一层语义）

- `通用/全通道（默认）` = Normals + **ByPolygon 第一** + ByEdge 第二 + Edges；Max SG 开→mask 组；SG 关→Normals；Blender Custom on→Normals；Blender 关→ByPolygon 0/非0（不能编辑锐边）。
- `Max 平滑组` = Normals + ByPolygon 第一；Max SG 开→mask 组；SG 关→Normals。
- `锁定外观` = Normals only。
- `Blender 可编辑` = ByEdge 第一 + ByPolygon 第二，无 Normals（旧通用行为）；Blender 关 custom 可编辑锐边。
- 实测：通用/Max/锁定 Max 导入成功；通用与 MaxSG 的 Max SG 开 group 直方图与 mask **逐面一致**；Blender 可编辑单对象 sharp=4417、flat=0；轮子三预设往返 0 failures。

## 4.4 Max SG 开时的法线外观（2026-12-16）

MaxScript：同一文件分别以 `FBXImporterSetParam "SmoothingGroups" true/false` 导入，再以 SG off 导出（Max 计算后的法线），逐角对比：

| 源 | SG开 vs SG关 法线差异 | 结论 |
|---|---|---|
| universal（Normals+ByPolygon+ByEdge） | obj119 max 32.67°（130 角 >1°）；obj1 max 0.53°；obj3 max 34.31°（12498 角 >1°） | **SG 开时 Max 用组重算法线**，不保留作者法线 |
| maxsg（Normals+ByPolygon） | 同上 | 同上 |
| locked（仅 Normals） | obj119 max 17.97°；obj1 24.88°；obj3 39.55°（17420 角 >1°） | SG 开时 Max 从法线反推组，再按组重算法线，外观改变 |
| 所有 SG 关 vs 源 | **max 0.0000°** | SG 关精确保留作者法线 |

- **结论**：Max 中“组”和“作者法线”互斥。
  - 要**外观优先**（我们的默认目标）：Max 导入时 **关掉 Smoothing Groups** → 用 Normals，逐角 0°；
  - 要**组可编辑**：Max 导入时 **打开 Smoothing Groups** → 组=mask，但法线由组重算（外观可能变化，最大 ~34°；锁定预设由法线反推组后再重算，变化更大）。
  - 默认“通用/全通道”同时带 Normals+ByPolygon，两种都用；用户可在 Max 导入选项里按目的切换。导出选项里可只选其中一层（Max 平滑组/锁定外观）来固定行为。
- 文件：`max_sgapp_*_{on,off}.fbx`、`sg_appearance.log`。

## 5. 待做

1. **修导出器 Max 兼容**（P0；目前 Max 完全读不了我们的文件；Max 预设未验证 → 不能宣称 Max 往返）。
2. 生成 M3（Max 自定义法线）并验证。
3. 导出一个 Max 能读的“全通道”文件，实测 Max 导入 SG 开/关、Blender Custom 开/关。
4. 选项/预设实现（见 `docs/FBX_IO_SPEC.md`）。
