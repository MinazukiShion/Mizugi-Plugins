# Max / Blender FBX 往返设计（草稿 v0.1）

> 状态：**Phase A 草案**，未改任何插件代码；D1–D3 等决策未定，文中“建议”均可调整。
> 日期：2026-12-16 上午。配套：`docs/ROUNDTRIP_PLAN_2026-12-17.md`（计划）、`D:\Mizuho\audit\roundtrip_tmp\phaseA_findings.md`（A1/A2/A3 证据）、`D:\Mizuho\audit\docs_research\`（官方文档）。
> 当前基线：ImportFBX v1.9.4、ExportFBXNative v2.8、SmoothingGroup v3.15。

---

## 1. 目标

四条链路：`Max→MQ→Max`、`Blender→MQ→Blender`、`Max↔MQ↔Blender`、`MQ(带 SG/显式边/作者法线)→各目标→MQ`。
验收项：外观、可编辑、数据不丢、幂等（详见计划 §0/§6）。

**总原则**：三通道全写、目标端开关决定权威、不静默丢最高权威通道；不猜目标软件行为，Max 实机未验证前不宣称通过。

---

## 2. 已确认事实（官方文档 + Phase A 实验）

### 2.1 目标端行为

| 端 | 读什么 | 关键行为 |
|---|---|---|
| **Max** | ByPolygon 组、显式法线 | 导出默认不写组（仅法线）；导入有组用组、无组且选项开时从法线反推组；**组+显式法线同时存在时导入只让一个赢**（官方限制）；ByEdge 不是 Max 主通道（待实机确认） |
| **Blender** | 第一个 smoothing 层、custom normals | 默认导出 Normals Only（但**所有模式都写法线**）；ByEdge 0=sharp/1=smooth → 锐边；ByPolygon 只按 0/非 0（组边界不保留）；Custom Normals 默认开、压过锐边 |
| **水杉** | facet 角、Flat/Gouraud、N() 的 Hard/Fix、CRS（仅细分） | 原生没有 SG/ByEdge；FBX 只有 EX 版原生提供；mask/显式边靠插件数据 |
| **FBX SDK** | 只定义 ByEdge/ByPolygon 映射模式 | 不定义 32 位组语义 |

### 2.2 现有样本的来源（A1/A1b，重要）

**已找到真正的 Max 2023 导出**：`C:\Users\LENOVO\Documents\3ds Max 2023\export\*.fbx`（40 个，Creator=`FBX SDK/FBX Plugins version 2020.3.1`）、`Downloads\12.fbx`、`UCtank_remodel.fbx`（116 geoms）。
- **可解析的 Max 2023 导出全部是 N-only**（无法线之外的层：无 ByPolygon、无 ByEdge；`ByPolygonVertex/Direct`）；RA 多为 1，RO 缺；与官方文档一致：Max 默认导出只带显式法线（Smoothing Groups 关）。
- 还没有 Max 勾选 Smoothing Groups 的导出；ByPolygon 布局/层序/是否带 ByEdge 待 M1 或 Max 实机。
- 现样本来源：`轮子另一种2`、`轮子6`、`1test3`、`1test2`、`5Cockpit2`、`uv_texture_output` 是 ExportFBXNative v2.5/v2.7 重导出；`UCtankSmooth` 是 v2.4；`UCtank`（Blender 5.2.2 LTS）、`修正版`/`0001`（Blender 5.3）是 Blender 原生；`roundtrip_*` 是 v2.8（RA=1/RO=3）；Blender 原生 RA/RO 均缺。
- `Downloads` 里 `turret`/`Turret4`/`啊实打实`/`底部1`/`悬挂` 等带 G/S 的文件经 Creator 核对是 **ExportFBXNative v2.5/v2.7 旧导出**，不是 Max。
- **1test3 等冲突来源仍需原始 Max 文件**：当前是 v2.7 重导出；原始文件是否在 `archives` 待你确认。

**`UCtank.fbx` 是 N-only（Blender 法线文件）**，不是 ByEdge；导入日志的 `edge_state_explicit=107` 是**从法线推断**的，不是文件层。C1 应把日志拆成 `edge_state_file` / `edge_state_inferred`。

### 2.3 Blender 参考矩阵（A2）

测试场景：2 岛平面 + 全锐边立方体 + 自定义法线四边形；Blender 5.3 导出、Custom Normals 开/关导入。

| 导出模式 | 层 | Custom off 时导入结果 |
|---|---|---|
| Normals Only（默认） | N-only | 全 smooth、sharp=0（硬边/平面丢失） |
| Face | ByPolygon 0/1 + N | 按 face 平滑；本场景全 smooth |
| Edge | ByEdge + N | **锐边恢复**（Plane 2、Cube 12） |
| Smoothing Groups | ByPolygon 位掩码 + N | **组边界丢失**：两岛与立方体全 smooth、sharp=0 |
| 我方 universal | ByEdge-only | sharp=121,504；无 custom 属性；Custom 开关无影响 → **可编辑** |
| 我方 maxsg/locked | N-only | Custom 开：法线保留；Custom 关：**全 smooth、sharp=0**（外观丢） |

→ 结论：
1. 给 Blender 可编辑：**必须 ByEdge**；只给 mask 或只给法线都不行。
2. 给 Blender 保外观：**Normals + ByEdge** 最好（默认走法线；关 custom 还能退到锐边）。
3. **MaxSG（mask-only）不要给 Blender**。
4. Blender 文件默认 N-only；导入必须能区分“可推导法线”和“自定义法线”。

### 2.4 法线分类（A3）

`normal_classify.py` 把存储法线与三种候选预览比较：unweighted（=SG 预览）、angle、area；strict=`frac>2°≤1% 且 frac>5°≤0.2%`，lenient=`frac>2°≤3% 且 mean≤1°`（看“主要是权重差异还是真自定义”）。

| 文件 | 有法线几何 | strict | lenient-derived | 结论 |
|---|---|---|---|---|
| UCtank（Blender 5.2.2，N-only） | 107 | derived 84 + derived_area 6 + custom 17 | **105/107** | 只有 2 个真 custom（`Cockpit_Console_Housings` 180° 坏角；`Cockpit_Scroll_Wheels` mean 1.13°） |
| roundtrip maxsg/locked（v2.8，N-only） | 107 | derived 81 + derived_area 8 + custom 18 | **105/107** | 与 UCtank 基本一致 |
| UCtankSmooth（v2.4，G+N） | 107 | custom 77 + derived 30 | 32/107 | 33 个全零 mask；G 与 N 冲突（mean 2–9°）→ G 非权威 |
| 修正版（Blender 5.3，N-only） | 97 | custom 67 + derived 26 + derived_angle 4 | 39/97 | 大量真自定义法线 |
| 0001（Blender 5.3，N-only） | 96 | custom 62 + derived 23 + derived_angle 11 | 50/96 | 同上 |
| 5Cockpit2 的 19 个 N-only | 19 | custom 18 + derived 1 | 2/19 | 真自定义法线 |

**Max 原生默认文件**（N-only；`3ds Max 2023\export`）：
- `Flak2`/`Flak3`：derived=4（误差 0）、custom=5（mean 1.2–3.4°，max 24–47°）；
- `Mogeko`：custom（mean 7.3°，>2° 93.8%）；`test`（Max export）：custom（mean 0.93°，max 180°，4.6% >2°）；`Building`：derived。
- 说明 Max 默认法线也不全是“锐边可推导”；且 Max 文件里没有组信息可重算。**Max→MQ→Max 默认链路必须默认保法线**。

结论：
1. **Blender 默认平滑法线（UCtank）大部分可推导，但用 angle/area 权重，不是我们的 unweighted SG 预览**；严格按 SG 预览比会误报 17 个 custom。
2. `修正版`/`0001`/`5Cockpit2` 的 N-only 有大量**真自定义法线**；不能一见 N-only 就当 derived。
3. 若把 angle/area-derived 也算 derived 并在旋转/接管时重算为 SG unweighted 预览，外观会变（UCtank mean 0–0.5°、个别 12–180° 坏角/退化；`Cockpit_Scroll_Wheels` mean 1.13°）→ **D4**。
4. 可行路线：给 SG 预览加权重模式（angle/area），或保留 FIX 并在旋转时按原权重重算（C2 实现细节）；或接受外观微变。**待 D2/D4**。

### 2.5 平面/共面锐边（已在 v2.9/v1.9.5 实现 0.5°）

- 症状：平面切成三角面、不加平滑组时，切割线（以及平面内部边）全部变锐边。原因：mask=0/不同组 → 推导 ByEdge hard，不看几何。
- 实现：**共面软化 0.5°**（用户选定）：相邻面二面角 < 0.5° 且非显式边 → soft；mask 不变；显式边优先。导入/导出共用规则，共面差异不算显式覆盖。
- `轮子另一种2` 实测：共面硬边 1480→0；sharp 14237→12757；Blender sharp 14237→12757；重导 `edge_state_derived=3/explicit=0`；UCtank 回归 0 failures。
- 未做：**弯曲 flat 面**（非共面）仍全锐边；B 项（ByPolygon 0/1 Face 层 / flat 面编码）待 profile 设计。
- 顺带发现：`轮子另一种2` Locked 往返 normals 不一致（13,088/50,672，max 0.706；改前改后一致），与共面无关，待排查；universal/maxsg 为 0。

### 2.6 导出体积（已实现 v2.10）

- 根因：数组全 raw（Max/Blender 用 zlib encoding=1）+ UV 逐角 1:1 未去重 + 通道增加/逐角法线。
- 已做：数组 zlib 压缩（miniz；压不小回退 raw）+ UV 去重（真实 UVIndex）。
- 结果：UCtank universal 10.28→1.49MB、maxsg/locked 11.87→2.22MB；轮子另一种2 universal 1.66→0.15MB；UCtank 往返 0 failures；UV 逐角一致；validator/Blender 正常；1test2 预期 25→约 4–6MB（待重导出实测）。
- 未做：按 profile 精简 Edges/层；JSON 细节见 `docs/EXPORT_SIZE_ANALYSIS.md`。

### 2.7 SG 预览干扰（已在 SG v3.16 修复）

- 现象：`轮子另一种2` Locked 往返 normals 13,088/50,672 不一致；关 SG 插件后 0 failures。原始 import（有 mask）自动接管预览；宿主清空文档再导入 Locked（无 mask、作者法线）时残留预览仍重算并覆盖 FIX。
- 修复（v3.16）：`m_PreviewAutoAdopted` 标记自动接管；当前文档 **没有真实 SG mask** 或 **带作者法线** 时，自动预览跳过（用户手动点平滑组/组合/显式仍强制应用）。`FlushPreview` 与 `CreasePreview` 两处统一守卫。
- 验证：`轮子另一种2` 三预设往返全部 **0 failures**（locked max 误差 1.33e-7）；`阿松大` 自动接管、`轮子6` 跳过、`UCtankSmooth` 保留作者法线、`轮子另一种2` 自动接管 行为不变。
- 备注：`author_normals` 在“同一文档清空后重导”场景仍未能被 SG 读到（`extras` 记录），因此守卫同时用“无真实 mask”兜底；直接在空文档打开作者法线文件时 marker 正常（`UCtankSmooth` 日志）。后续可查 `ClearDocument` 后对象 userdata 的生命周期。

### 2.75 raw mask 压缩读取（v1.9.6 修复 v2.10 回归）

- 根因：`LoadRawFbxSmoothing` 只认 `encoding == 0`；Max/Blender 大文件与 Export v2.10 都是 zlib `encoding=1` → 静默回退成布尔岛重编组（组号/重叠丢、ByEdge 变 explicit）。
- 修复（Import v1.9.6）：miniz 解压 `encoding=1`；回退写 WARN + 对象 `sgmask_fallback=1`；日志 `mask_fallback_meshes`；`ImportFBX/check_import_log.py` 断言。
- 验证：v2.10 轮子 `3/0, islands=0, derived=3`（修前 `0/3, 2961, explicit=3`）；Blender UCtank SG 大文件 `107/0, islands=0`（修前 `11/96, 58,965`）；轮子三预设往返 0 failures。
- 仍限：raw 读取器不支持 FBX 7.5、不校验 mapping/Direct、只取第一个 ByPolygon；见 `docs/FBX_IO_SPEC.md`。

### 2.8 选项/预设与规格（`docs/FBX_IO_SPEC.md`）

- 用户确认：默认预设 = **通用/全通道（外观优先）**；Max 不单独做代码路径，而是选项预设；用户可微调/保存自定义。
- 规格先行：源类型、导入/导出参数、预设表、目标端开关结果、回退/警告、验收矩阵、未验证项（Max M1/M2/M3、Max 实机）均已列入。
- Max 2023 已定位：`D:\Autodesk\autodesk\3ds Max 2023`；batch 启动被 Autodesk 许可界面阻塞（`LICENSE_NOT_CHECKED_OUT`），需激活后做实机验证。

### 2.82 Max 2023 实机（2026-12-16）

- Max 2023 写 **FBX 7700**（25 字节节点头）+ zlib 数组；默认 N-only；M1（勾 SG）mask 1/2/4/3/0、重叠 3 保留；导入 SG 开→组还原，关→组 0；N-only + SG 开→Max 反推组。
- Import v1.9.7：raw 读取支持 7.5+/7700；M1/M1-large `raw_mask_hits=1/0, islands=0`；M2 推断边改为 derived。
- **阻塞**：Max 2023 拒绝导入我们的导出（`importFile=false`；旧 v2.7 也失败）；Max/Blender 文件正常；已排除材质/UV/法线/平滑/边/层/压缩/模板/SceneInfo/core-only；根因待定位（见 `docs/MAX_2023_FINDINGS.md`）。在此之前 Max 预设未验证。

### 2.83 Max 2023 导入兼容修复（v2.11）

- 根因（二进制对照/换件）：footer padding 位置、`LayerElementSmoothing` Version 101（Max 崩溃；必须 102）、`FileId`/`CreationTime` 需成对一致。
- 修复后 Max 2023 三个预设全部导入成功（3 对象，3152/480/9792 面）。
- **层序差异**：Max 只取第一个 Smoothing 层——`Max 平滑组`（ByPolygon）组逐面一致；`锁定外观`（Normals）SG 开时 Max 反推组；`通用`（ByEdge 第一）在 Max SG 开时拿不到 mask。Blender 要 ByEdge 第一才能编辑锐边。**单一全通道文件不能同时满足两端**；默认预设/选项需按目标选择层序（给 Max 用 MaxSG 或 ByPolygon 第一；给 Blender 用 ByEdge 第一）。
- **v2.12 预设重构**：`通用/全通道（默认）` = Normals + **ByPolygon 第一** + ByEdge 第二；`Max 平滑组` = Normals + ByPolygon；`锁定外观` = Normals；`Blender 可编辑` = **ByEdge 第一** + ByPolygon、无 Normals。Max 实测：通用/Max 的 SG 开组 = mask 逐面一致；Blender 可编辑单对象 sharp=4417；轮子三预设往返 0 failures；validator PASS。
- **v2.13/v1.9.8 选项对话框**：导出（目标+Normals/ByEdge/ByPolygon/层序）与导入（作者法线/推断锐边/ByEdge 显式/回退）均已实现，INI 预填，`FBX_OPTIONS_SILENT=1` 自动化。
- **法线往返/M3**：Max SG off 导入→导出，`locked/universal/maxsg` 及 Max M1/M2 逐角法线 **max 0.0000°**；`max_M3_custom.fbx` 导入 MQ → `author_normal_meshes=3`、`edge_state_derived=3`。obj3 面/顶点序被 Max 重排但法线逐角一致。
- **SGIO v1.6 来源持久化**：`author_normals`/`sgmask_fallback` 写入 MQX，**实机保存→重开验证 OK**（用户确认）。
- **官方对齐（v2.14/v1.9.9）**：官方 FBX/OBJ 导入导出为“选项 + 内置预设下拉 + 恢复默认”，无命名预设管理器；本插件已对齐并移除保存/删除预设行，详见 `docs/OFFICIAL_IO_REFERENCE.md`。
- **v2.15 Face 0/1**：仅 0/1 mask 且无显式边的对象只写 ByPolygon 0/1（5Cockpit2 13/78 命中；universal 大小略降；UCtank N-only 0 命中）。**Blender 复核通过**：5Cockpit2 editable 导出中 13 个简单对象逐对象 flat/smooth 与 mask 一致、sharp=0；多组对象仍有锐边；editable 3.43MB vs universal 7.64MB。
- **SG v3.17**：按对象 auto-adopt（5Cockpit2 eligible=69 authored=19 nomask=9）；Weight 下拉 Uniform/Angle/Area（默认 Uniform）+ `SG_WEIGHT_MODE` 环境覆盖。**Angle/Area 功能验证未通过**（探针导出 uniform/area 逐角 0°；待查预览时序/导出取值）；默认 Uniform 行为不变。
- **实测大小（v2.15）**：1test2 9.66–9.77MB、5Cockpit2 7.52–7.64MB，导出 1.4–1.8s（详见 `EXPORT_SIZE_ANALYSIS.md`）。
- **清理**：v270 host 构建修复并 DONE 0；一次性宿主（DialogHost/PersistHost/SizeProbeHost/SingleObjectHost）与旧 ExportFBX270Test 已移除；生成的大 FBX 已清；保留轮子/UCtank 回归宿主。
- 仍待：N_derived/custom 旋转策略；Face 0/1 的 Blender 逐面复核；Weights UI 实点验证。

### 2.85 多 smoothing 层读取顺序（Blender 5.3 实测）

- `轮子另一种2.fbx`（ByEdge[0]+ByPolygon[1]，无 N）：sharp=14,237 = ByEdge 硬边数；custom 开关无影响 → **Blender 读第一层 ByEdge，忽略第二层 ByPolygon**。
- `1test2.fbx`（同层序）：sharp=102,888；同样读 ByEdge。
- `5Cockpit2.fbx`（78 个 G+S 无 N + 19 个 N-only）：custom off → 78 个按 ByEdge 恢复（sharp 224,952），19 个全平滑；custom on → 19 个 custom normal + 全部 sharp 277,405。
- → 证实 **ByEdge 第一层、ByPolygon 第二层** 对 Blender 有效；混合文档按对象表现不同，支持“按对象 profile”。

---

## 3. 数据模型（按网格）

| 通道 | 内容 | 来源/标记 | 权威/用途 |
|---|---|---|---|
| **G** | ByPolygon mask（32 位组 / 0-1 face flag / 全零） | `G_kind`、`G_authoritative`、原始 mask | Max 组编辑、SG 分组 |
| **S** | 边软硬（ByEdge 0/1） | `S_source`：file / inferred / derived；`S_explicit`（与 G 不一致或文件显式给出） | Blender 锐边、SG 显式覆盖 |
| **N** | 角法线（FIX / LayerElementNormal） | `N_source`：`derived_flat` / `derived_angle` / `derived_area` / `custom` / `sg_preview`；误差统计（mean/max/>2°%） | 外观；Rotation 语义 |
| **src** | 来源 profile（max/blender/mq/unknown） | 可选 | 导出默认倾向、诊断 |

现有字段对应：`author_normals`（对象 userdata）→ 建议升级为 `N_source`；`edge_state` → `S_explicit`；`sgmask` 为 G；`N_source`/`S_source` 需 SGIO 持久化。

**权威建议**（未定稿）：
1. 外观：`N_custom` > `S_explicit` > `G`；SG 预览是显示/编辑状态，不是作者数据。
2. 编辑：用户改 G 时 `S_derived` 立即失效；`S_explicit` 仅按显式覆盖生效（现有规则）。
3. 导出：不静默丢最高权威；目标表达不了 → 回退或 WARN。

---

## 4. 导入分类（按对象，不是整份文档）

| 文件内容 | 处理 | 现状 |
|---|---|---|
| G+S 逐边一致 | G 权威、S=derived、不设 edge_state（清折痕） | 已实现（v1.9.4） |
| G+S 少量/大量不一致 | S=explicit 覆盖；保留 G；标记冲突；不自动“修”G | 已实现（S explicit）；冲突标记待加 |
| G 全零/极稀疏 + S/N 平滑 | G 非权威（保留原始 G）、外观以 S/N 为准；不自动按 S 重建 G | 待实现（UCtankSmooth 33 个） |
| S-only | S 权威；可选由 S 重建 G（给 Max 用） | 待决策（建议导出时按目标重建，而不是改源） |
| N-only | 推断 S；N 分类：与 SG/angle/area 匹配→derived，否则 custom | 现有仅“author”保护；待细分 |
| G-only | G 权威 | 已实现 |
| 混合（5Cockpit2） | 按对象分别处理（78 G+S、19 N-only） | 当前 SG 自动接管是文档级，需改按对象 |
| ByPolygon 0/1 | 按“组 1 位掩码”处理；face flag 语义在单组下等价（1 与 0 不共享组→硬） | 现有 raw mask 规则可用；需测试 |
| 完全无 G/S/N | 仅几何；MQ 自动法线 | 现状 |

**N-only 的 derived/custom 判定**：
- 候选预览：unweighted / angle / area（按推断边或显式边/组）；
- 若 SG 预览（unweighted）匹配 → `derived_flat`（严格 derived，接管/重算无外观变化）；
- 仅 angle/area 匹配 → `derived_angle/area`（可重算但外观会变）或 `custom`（取决于 D2）；
- 都不匹配 → `custom`。
- 现有 `FixedNormalsMatchPreview` 只比 SG 预览（≤1% 角 >2°）；需扩展或替换。

**`author_normals` 兼容**：旧文件只有该标记 → 先当 custom 保守处理；新导入写 `N_source`；无标记旧文档在打开时用 FIX↔预览比较兜底（v3.14 已有）。

---

## 5. 导出 profile（待 D1/D3 定稿）

层顺序（Blender 只读第一层；Max 按类型读 ByPolygon；Max 层序/ByEdge 处理待实机）：
`Normals` + `LayerElementSmoothing[0] = ByEdge (1=soft/0=sharp)` + `LayerElementSmoothing[1] = ByPolygon (32-bit)`。

| Profile | 写什么 | 适用 |
|---|---|---|
| **全通道 / 往返（外观优先）** | Normals + ByEdge + ByPolygon（有 G 时） | 默认往返；Blender Custom on/off、Max SG on/off 都可退；**建议作为 D1 默认** |
| **可编辑** | ByEdge + ByPolygon；不写 Normals | 直接改锐边/组；Blender 按 Edge、Max 按组 |
| **Max** | ByPolygon + Normals（+ByEdge 可选）；无 G → Normals 回退 + WARN | Max 改组；无组时 Max 可从法线反推 |
| **Blender** | ByEdge + Normals（+ByPolygon 可选第二个给 Max/工具）；可编辑版不写 Normals | Blender 外观/锐边 |
| **Locked** | Normals only | 冻结外观 |

规则：
- Normals 内容：`N_custom` 必写；`N_derived*` 按 profile（全通道写的应是当前显示法线；可编辑不写）；`N_custom` 且目标为 Max SG 模式时仍写（目标端开关选择）。
- Max 无 G：写 Normals；Max 导入 SG 开→反推组，关→法线；WARN 说明组 ID 非原始。
- 显式边（S_explicit）与 G 冲突：全通道写 ByEdge（给 Blender/显式）+ ByPolygon（Max 组）+ 当前法线；Max SG 开/关分别看到组/法线。是否在 Max profile 由 S 重建 G：待 Max 实机与 D1。
- 不给 Blender 写 mask-only；不给 Max 仅写 ByEdge。
- 目标端开关需写进 README/报告：Max “Smoothing Groups”；Blender “Custom Normals”。这是官方行为，不是缺陷。

---

## 6. 旋转 / 自动接管 / 保存

现状（v3.15）：
- SG 预览切走工具仍保持并随旋转/撤销/重做重算（v3.11）；
- 自动接管：真实 mask + 非 `author_normals` +（无 FIX 或 FIX↔SG 预览一致）；按文档级；
- `自带法线` 清全部 FIX；保存保留当前法线；Exit 恢复打开快照；`清除覆盖` 清 crease（v3.15）。

问题：
- N-only（Blender/Max 默认）derived 法线不接管 → 旋转时 FIX 不转；
- ByEdge-only（S-only）不接管；
- 混合文档整份跳过；
- `UCtank`/`修正版`/`0001` 的作者法线可能是 derived/custom 混合；一律保护导致旋转坏，一律重算又改变自定义外观。

建议（待 D2）：
- 按对象：`N_custom` → 保留 FIX + 状态栏提示“自定义法线不会随旋转更新”；`N_derived*` → 允许按 SG/边重算（旋转安全）；`N_derived_angle/area` 是否允许按 unweighted 重算需你定（外观微变）。
- 无 mask 的 S-only：可由 S 建立/接管分组（当前不接管，Max 往返的 universal 文件）；需与“G 非权威”规则一致。
- `自带法线`：是否改为“恢复打开快照”/保留作者法线（D2 附加决策）。
- 自动接管从文档级改为对象级（混合文档 5Cockpit2）。

---

## 7. 持久化

- MQX（SGIO）：保留 `sgmask`、`edge_state`；新增/替换：
  - `author_normals` → `normals_source`（每对象：derived_flat/angle/area/custom/sg_preview + 统计）；
  - `edge_source`（file/inferred/derived/explicit）；
  - `group_authoritative`、`src`（可选）。
- SGIO 当前安装 v1.3、仓库 v1.5；需 v1.6，先备份、可回滚。
- MQO 本身：N() 的 Hard/Fix、CRS 保留；FIX 存的是当前显示法线（可能来自 SG 预览）；重开时靠标记/比较恢复语义，不能单靠 FIX。
- 兼容：无标记旧文件走启发式；旧 `author_normals` 当 custom。

---

## 8. 测试与验收（与计划一致）

- 矩阵：计划 §6 的 9 条链路；新增 A2 的“Blender 端 Custom Normals 开/关”和“ByEdge 可编辑路径”。
- 自动化：Blender headless（4.2.3/5.3）；`fbx_channels.py`；`normal_classify.py`；`validate_fbx.py`；MQ 往返 host/autotest；Max 实机 checklist。
- 指标：G 精确一致率、锐边集合一致率、法线角差（derived 按所选权重；custom 按 FIX 误差）、UV/材质/变换/层级、层组合、`LayersWritten` 与文件一致。
- 回归：UCtank 往返 0 failures；现样本日志；旧问题（1test3/uv_texture_output）validator 仍 FAIL。

---

## 9. 待决策（D1–D3 + 新增）

| # | 问题 | 选项 | 建议 |
|---|---|---|---|
| D1 | 默认“往返/通用”预设 | A 外观优先（写 Normals；推荐）；B 可编辑优先 | **A**：Max 2023 默认导出就是 N-only，不写 Normals 的“通用”会让 Max 默认文件往返丢外观 |
| D2 | `N_custom` 旋转 | A 保留 FIX + 警告；B 允许重算；C 随动（另课题） | A；derived 自动重算；angle/area derived 是否重算待定。注意：Max 默认 N-only 意味着大量文件是 `N_custom`→旋转问题主要在这里 |
| D3 | 预设结构 | A 3 个+开关；B 4–5 profile | B |
| D4 | `N_derived_angle/area` 是否算 derived（旋转重算会改成 unweighted 外观） | 算 / 不算（当 custom） | 需看 Max 参考与你的偏好 |
| D5 | `自带法线` 行为 | 保留现状 / 恢复打开快照 / 只清预览 | 建议“恢复快照”，但影响现有工作流 |
| D6 | Max SG profile 对 S_explicit 冲突 | 保留 ByEdge+ByPolygon+Normals / 由 S 重建 G / 报错 | 待 Max 实机 |
| D7 | 实例化/多 UV/隐藏对象等是否本轮范围 | 是/否 | 先聚焦 B-fix；F-07 等低优先 |

---

## 10. 非目标 / 风险

- 非目标：Max 端动画/骨骼/相机；Blender 端 32 组编辑（Blender 不支持）；水杉 EX 原生 FBX 的逆向工程（除非作参考）。
- 风险：Max 实机缺失/版本差异；原始 Max 文件缺失；Blender 加权差异；`0/1` 歧义；SGIO 升级；大模型性能；改动过多导致回归（先在分支 `fbx-roundtrip`，阶段 C 才动插件代码）。
- 不猜：Max 的 ByEdge/层序、Blender bitmask 与 Max 组兼容性、1test3 冲突来源——全部待参考文件/实机。
