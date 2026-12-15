# Max / Blender FBX 往返 — 工作计划（2026-12-17）

> 状态：计划阶段，**未改任何代码**。
> 当前基线：ImportFBX v1.9.4、ExportFBXNative v2.8、SmoothingGroup v3.15（均已安装），`main @ 3a4ba8e` 干净并已推送。
> 相关报告：`D:\Mizuho\audit\{FULL_AUDIT_2026-12-16.md,import_audit.md,export_audit.md,roundtrip_evidence.md,sg_interaction.md}`；官方文档抓取副本：`D:\Mizuho\audit\docs_research\`。

---

## 0. 目标与验收

目标：让以下四条链路“正常往返”：

1. Max → MQ → Max（SG 开 / 关两种导入方式）
2. Blender → MQ → Blender（Normals Only / Edge / Smoothing Groups / Custom Normals）
3. Max ↔ MQ ↔ Blender（跨工具）
4. MQ 源文件（含 SG mask / 显式边 / 作者法线）→ 各目标 → 回 MQ

每条链路按 4 个验收项：

| 验收项 | 通过标准（建议，阶段 A 定稿） |
|---|---|
| 外观一致 | 重导入后法线角差：派生法线 ≤ 2°、锁定/自定义法线 ≤ 0.5°；无整片翻转/变硬 |
| 可编辑 | Max 端可改平滑组；Blender 端可改锐边/法线；不被派生覆盖锁死 |
| 数据不丢 | mask / 显式边 / 作者法线 / UV / 材质 / 变换 / 层级 / 共享几何 |
| 幂等 | A→MQ→A→MQ→A 层组合、mask、法线不漂移 |

**总原则（来自官方文档）**：不存在一个 FBX 能在 Max 内同时保留“自定义法线 + 平滑组”，也没有一个文件在 Blender 里既能默认用自定义法线又能直接改锐边。所以目标是：**写全三通道 + 目标端导入开关决定权威 + 不静默丢最高权威通道**，而不是替目标软件二选一。

---

## 1. 官方文档已确认的硬约束（设计依据）

| 事实 | 来源 |
|---|---|
| Max 平滑组 = 最多 32 组，共享组则平滑，否则硬边 | [3ds Max 2021 Smoothing Groups](https://help.autodesk.com/view/3DSMAX/2021/ENU/?guid=GUID-1244162D-A063-486C-BD9B-168466F6488B) |
| Max 导出默认**不写**平滑组（Media & Entertainment 预设）；关闭时“only explicit normals are exported” | [3ds Max 2025 几何体](https://help.autodesk.com/view/3DSMAX/2025/CHS/?guid=GUID-249100FE-67BE-43B8-AF12-D20703CDF8D1)、[FBX Plug-in Help](https://download.autodesk.com/us/fbx/20112/3dsmax/files/WS1a9193826455f5ff-e569a0121d1945c08-215b.htm) |
| Max 导入：有组用组；无组且开关开 → **从明确法线反推平滑组**；关 → 只导法线、忽略组（2025 页；旧版帮助措辞有差异） | [2025 导入](https://help.autodesk.com/view/3DSMAX/2025/CHS/?guid=GUID-146CAC45-1D4B-4F95-8EA2-7B662D6A3B30)、[Re-evaluate Smoothing groups](https://download.autodesk.com/us/fbx/3ds_Max_Help/FBX_3dsMax_online/files/WS73099cc142f487553b93539f117a2602bd5-5f67.htm) |
| **Max 限制**：文件同时含平滑组与显式法线修改，且导入开平滑组时，**只导组、忽略法线修改** | [Importing Explicit Normals and Smoothing Groups](https://help.autodesk.com/view/3DSMAX/2023/ENU/?guid=GUID-26768445-268E-48B4-9271-B16E5AD43713) |
| Max 导出始终带法线（平滑组只是附加）；“Split per-vertex Normals” 是旧 MotionBuilder 用途，不是法线开关 | 同上 + [Split per-vertex Normals](https://download.autodesk.com/us/fbx/20112/3dsmax/files/WS1a9193826455f5ff-6d855556117c4584e5420a2.htm) |
| Blender 导出 Smoothing：Normals Only（默认）/ Face / Edge / Smoothing Groups；**所有模式都写法线**（当前源码 `write_normals=True`） | [Blender 5.0 Manual](https://docs.blender.org/manual/en/5.0/addons/import_export/scene_fbx.html)、[io_scene_fbx/__init__.py](https://projects.blender.org/blender/blender/src/branch/main/scripts/addons_core/io_scene_fbx/__init__.py) |
| Blender：Edge → ByEdge **0=sharp/1=smooth**；Face → ByPolygon 0=sharp/1=smooth；Smoothing Groups → ByPolygon **位掩码**（`calc_smooth_groups(use_bitflags=True)`） | [export_fbx_bin.py](https://projects.blender.org/blender/blender/src/branch/main/scripts/addons_core/io_scene_fbx/export_fbx_bin.py) |
| Blender 导入：**只读第一个** smoothing 层；ByEdge 取反；ByPolygon 只按 0 / 非 0 当布尔（“treat as booleans for now”）；Custom Normals 默认开 | [import_fbx.py](https://projects.blender.org/blender/blender/src/branch/main/scripts/addons_core/io_scene_fbx/import_fbx.py) |
| FBX SDK 只定义 ByEdge/ByPolygon 等映射模式，不定义 32 位 bitmask | [FbxLayerElementSmoothing](https://help.autodesk.com/cloudhelp/2020/ENU/FBX-Developer-Help/files/cpp_ref/FBX_Developer_Help_cpp_ref_class_fbx_layer_element_smoothing_html.html) |
| 水杉原生：对象 `shading`/`facet 0–180°`；面 `CRS` 仅 Catmull-Clark/OpenSubdiv 折痕；**无平滑组**；`N()` 的 1=Hard edge、2=Fixed normal 由官方 BBS 管理员回答（格式文档未收录） | [MQ format spec](https://www.metaseq.net/en/format.html)、[MQ BBS](http://metaseq.net/bbs/metaseq/bbs.php?lang=en&res=7653) |
| 水杉原生 FBX 仅 EX 版提供 | [Metasequoia Product](https://www.metaseq.net/en/product.html) |

**推论（阶段 A 要写成设计文档）**：
- 通行组合 = **Normals + ByEdge（第一层，1=soft/0=sharp）+ ByPolygon（第二层，32 位 mask）**；Blender 读第一层/自定义法线，Max 读 ByPolygon/法线。
- **只给 Blender mask（MaxSG）会坏**：Blender 只把 mask 当布尔面，不还原组边界。
- **只给 Max ByEdge 不够**：Max 不靠 ByEdge 做平滑；靠组或法线（无组时能从法线反推组）。
- “通用不写固定法线”的旧策略对默认 Max/Blender 文件（都是 Normals Only）会丢外观。
- 1test3 的冲突/全零 mask 需先确认来源：现在手上的 `1test3.fbx` 是 v2.7 重导出，原始 Max 文件已覆盖；需要原始文件或新 Max 参考文件才能定性。

---

## 2. 明早需要你确认/带来的（阶段 0）

### 2.1 三个决策

| # | 问题 | 选项 | 我的倾向 |
|---|---|---|---|
| D1 | 默认“通用/往返”预设走哪边？ | A 外观优先：默认写 Normals（+ByEdge+ByPolygon），想改边/组时用“可编辑”预设；B 可编辑优先：有平滑数据就不写法线 | **A**：与 Max/Blender 默认 Normals Only 一致，最不容易“往返掉外观”；另保留可编辑预设 |
| D2 | 真正的自定义法线（不可由边/组推导）在 MQ 里旋转时怎么办？ | A 保留 FIX + 状态栏警告；B 允许重算（外观变，但旋转安全）；C 尝试随对象旋转一起变换 FIX（需另立小课题） | 先 **A**（不破坏作者数据），派生法线可自动重算；C 另评估 |
| D3 | 导出预设怎么组织？ | A 保留 3 个 + 加“写入法线”开关；B 改成 4–5 个目标 profile（全通道/往返、Max、Blender、可编辑、Locked） | **B**，名字明确定义“给谁用”；可保留旧名做别名 |

### 2.2 参考文件（最重要）

尽量给**小模型**（例如 1 个带硬边的 Box + 1 个 Sphere，2~3 个平滑组），不要大文件：

1. **Max 原生导出**（记录 Max 版本 + 预设）：
   - M1：勾选 “Smoothing Groups” 导出；
   - M2：不勾选（默认，仅法线）导出；
   - M3：带自定义法线（Edit Normals 改过 / 或导入一份带法线的文件再导出），SG 开/关各一份更佳。
2. **原始 Max 大文件**（若还在）：`1test3.fbx`、`1test2.fbx`、`5Cockpit2.fbx`、`UCtankSmooth.fbx` 的 **Max 原生版本**（不是我们重导出的）；至少 `1test3` 原版。
3. **Blender 原生导出**（可选；我也可以用本机 Blender 4.2.3/5.3 headless 生成）：Normals Only / Edge / Smoothing Groups 各一份；带 custom normals 一份。
4. **水杉 EX 原生 FBX**（若你的水杉是 EX）：导出一份小模型做约定对照。
5. **Max 实机配合**：能否在明早做几次“导入/导出/看平滑组/看法线”的操作（我会给逐步 checklist）；如果 Max 不方便开，阶段 B 就标记为待验证，先做 Blender 侧。

### 2.3 其他

- 是否同意新建分支 `fbx-roundtrip` 开发（main 保留当前发布版 v1.9.4/v2.8/v3.15），验收后再合并/推送？
- SGIO 目前安装 v1.3、仓库 v1.5；计划里要持久化 `author_normals`/来源 profile 到 MQX，会需要装一次 SGIO 新版本（会先备份、可回滚），是否允许？
- `自带法线` 现在会永久清掉旧/作者 FIX（Exit 才恢复快照）；是否改成“恢复打开时快照”？（产品决策，影响 D2）

---

## 3. 阶段 A：不依赖 Max 实机，可先做（明早我这边）

| 编号 | 任务 | 产出 |
|---|---|---|
| A1 | **通道检查器**：在 `validate_fbx.py` 旁新增 `fbx_channels.py`（或扩展 validate）：逐 Geometry 报告 ByEdge/ByPolygon/Normals 的 mapping、数量、mask 非零/全零、ByEdge-vs-mask 冲突、法线来源（ByVertice/ByPolygonVertex/…）、UVSet；自动分类（G/S/N 组合） | JSON + 表格；跑现有样本 + 新参考文件 |
| A2 | **Blender 参考矩阵**：headless 生成小测试模型，按 Normals Only / Edge / Smoothing Groups / custom normals 导出；逐份检查层；Blender 以 Custom Normals 开/关导入，记录锐边、面平滑、法线结果 | `audit/roundtrip_tmp/bl_ref_*` + 结果表 |
| A3 | **法线分类规则**：导入时把 FIX/作者法线与“按 ByEdge/SG 推导的预览”比较，区分 `N_derived`（可重算/可旋转）与 `N_custom`（保留/警告）；确定容差（先沿用 ≤1% 角 >2°，再按测试收紧） | 规则 + 现有样本统计（UCtank/UCtankSmooth/轮子6/阿松大/5Cockpit2/Blender 文件） |
| A4 | **设计文档**：`docs/ROUNDTRIP_DESIGN.md`：三通道模型、导入分类表、导出 profile、层顺序/命名、目标端开关、标记持久化、旋转策略、非目标 | 文档供你早上 review |
| A5 | **Blender 消费端测试**：写一个 headless 脚本，导入我们生成的各种层组合文件，断言 custom normals / sharp edges / face smooth 结果 | 自动化脚本 |

**阶段 A 的默认设计（待 D1/D2 确认）**：

- 导出层：`Normals` + `LayerElementSmoothing #0 = ByEdge`（Name e.g. `MQSharpEdges`, 1=soft）+ `#1 = ByPolygon`（Name e.g. `MaxSmoothingGroups`, 32-bit 组位）。仅当需要时写 Normals（见 profile）。
- 导入分类（按网格）：
  - G+S 逐边一致 → G 权威、S=derived（已实现）；
  - G+S 少量不一致 → S=explicit 覆盖（已实现）；
  - G 全零/极稀疏 + S/N 平滑 → 保留原 G，但标记“G 非权威”，外观以 N/S 为准（不自动“修”成一致，避免改变 Max 原始数据）；
  - 仅 S → S 权威；仅 N → N 权威并推断 S；仅 G → G 权威；混合 → 按对象分类（不是文档级）。
  - N 再分 derived/custom（A3）。
- 导出 profile（草稿，D1/D3 定）：
  1. **全通道 / 往返（外观优先）**：Normals + ByEdge + ByPolygon；
  2. **可编辑**：ByEdge + ByPolygon，不写 Normals（Blender 默认按锐边；Max 按组）；
  3. **Max**：ByPolygon + Normals（+ByEdge 可选）；无 mask 时 Normals 回退（Max 可反推组）；
  4. **Blender**：ByEdge + Normals（+ByPolygon 可选，便于跨 Max）；可编辑版不写 Normals；
  5. **Locked**：Normals only。
- 不变量：**不静默丢掉最高权威通道**；目标表达不了 → 回退或 WARN（沿用导出日志 `LayersWritten`/WARN 机制）。

---

## 4. 阶段 B：Max 实机验证（需 2.2 的文件/配合）

| 编号 | 任务 | 判定 |
|---|---|---|
| B1 | 用 `fbx_channels.py` 看 M1/M2/M3 真实层组合（ByEdge？ByPolygon？Normals mapping？层顺序？mask 冲突？） | 记录“Max 原生导出长什么样”作为对齐基准 |
| B2 | Max 导入行为：同一份全通道文件，SG 开/关各导一次，检查组/法线/硬边；记录当前 Max 版本默认选项 | 验证官方文档的实际行为；确认 D1 默认 |
| B3 | bitmask 兼容：Blender Smoothing Groups 导出 → Max 导入（组是否正确）；含 bit31 与边界顶点；Max SG 导出 → Blender（只当布尔，预期） | 是否可作为跨工具组通道 |
| B4 | 1test3 溯源：原始 Max 文件 vs 当前 v2.7 重导出；确认全零 mask / 冲突是 Max 原生还是链路产物 | 决定冲突策略 |
| B5 | 水杉 EX 原生 FBX（若有）：层/法线/组约定 | 参考，不阻塞 |

若 Max 当天不可用：B1–B4 记为待验证，A + Blender + 实现（C）可在“Blender/规范可验证”的部分先行，Max profile 不宣称已验收。

---

## 5. 阶段 C：实现（按决策与 A4 文档；分支 `fbx-roundtrip`）

| 编号 | 改动 | 验收 |
|---|---|---|
| C1 | **ImportFBX**：N 分 derived/custom；记录网格 profile（G/S/N 权威、explicit/derived 边）；作者标记细化；日志字段；per-object（不再文档级）；持久化标记交给 SGIO | 现有样本 + 新参考文件；`harness` 单测；无回归（ByEdge 派生规则保持） |
| C2 | **SmoothingGroup**：auto-adopt 按对象；derived 法线可重算/旋转；custom 保留+提示；`自带法线`/快照按 D2 定；`清除覆盖` 已清折痕；旋转后状态保持 | 轮子6/阿松大/另一种2/UCtankSmooth/5Cockpit2 + Blender 默认法线文件；probe/autotest + 手工旋转 |
| C3 | **ExportFBXNative**：新 profile/开关；层顺序（ByEdge 第一、ByPolygon 第二）；Normals 按来源写；MaxSG 无 mask 回退 Normals；`LayersWritten`/WARN 同步；validator 扩展（层顺序、Normals 来源、ByEdge/ByPolygon 一致性） | Blender headless 矩阵；Max 矩阵；`validate_fbx.py` 全 PASS 且旧问题 FAIL |
| C4 | **SGIO/MQX**：持久化 `author_normals`/`N_derived|custom`/`S_explicit|derived`/`G_authoritative`/`src`；版本 v1.6；备份旧 DLL | 保存→重开→导出：标记不丢；旧文件兼容 |
| C5 | **收尾**：版本号（Import v1.10 / Export v2.9 / SG v3.16 待定）、README、dist 重打包、审计/设计文档归档、commit & push | 全部验收矩阵 + 回归；报告 |

**回归（每阶段都跑）**：
- `RoundtripFBXHost270`：UCtank 往返 0 failures（当前基线：74,713 顶点 / 297,041 角 / max 误差 5.46e-7 / 8.56e-8）。
- 全样本导入日志：`轮子另一种2`（derived 3）、`1test2`（6/91）、`1test3`（8/88）、`5Cockpit2`（19/78）、`UCtank`（107 explicit）、`UCtankSmooth`（author 107）、`instanced_sample`（hits 2 / miss 0）。
- Blender 4.2.3 + 5.3 headless 消费端。
- `validate_fbx.py`：新导出 PASS；`1test3`/`uv_texture_output` 旧问题 FAIL 保留。

---

## 6. 往返验收矩阵（阶段 B/C 共用）

| # | 源 → 目标 | 关注点 | 自动化 |
|---|---|---|---|
| 1 | Max(SG 开) → MQ → Max(SG 开) | 组 ID/边界、外观、显式边 | 用户实机 + 通道检查 |
| 2 | Max(SG 开) → MQ → Max(SG 关) | 法线保持 | 用户实机 |
| 3 | Max(SG 关/默认) → MQ → Max(SG 开) | 从法线反推组是否合理 | 用户实机 |
| 4 | Max(SG 关/默认) → MQ → Max(SG 关) | 法线往返 | 用户实机 |
| 5 | Blender(Normals Only) → MQ → Blender(Custom Normals 开/关) | 法线；锐边 | Blender headless |
| 6 | Blender(Edge) → MQ → Blender | 锐边 + 法线 | Blender headless |
| 7 | Blender(Smoothing Groups) → MQ → Max / Blender | bitmask 互操作；Blender 只布尔 | Blender + Max |
| 8 | Max ↔ MQ ↔ Blender（双向） | 三通道文件在两端表现 | Blender + Max |
| 9 | MQ（mask/显式边/作者法线）→ 全通道/各 profile → 目标 → 回 MQ | 不丢通道、幂等 | MQ 往返 host + 用户实机 |

指标：组 mask 精确一致率；锐边集合精确一致率；法线最大角差；UV/材质/变换/层级；共享几何实例；`LayersWritten` 与文件实际层一致。

---

## 7. 明早时间线（建议，可按你时间调）

- **09:00–09:30** 你确认 D1–D3、给参考文件/原文件、决定分支与 SGIO；我 review 计划。
- **09:30–11:00** 阶段 A：通道检查器、Blender 参考矩阵、A3 法线分类统计、A4 设计文档初稿。
- **11:00–12:00** 阶段 B：Max 参考文件检查 + 导入开关实测（能开 Max 的话）；确认设计。
- **下午** 阶段 C1–C3 实现 + 回归；C4–C5（持久化/发布）视时间。
- **当天不能完成的部分**（如 Max 不可用、bitmask 兼容问题、自定义法线旋转方案）明确列出，不静默带过。

---

## 8. 风险 / 默认不做的事

- **风险**：Max 版本/预设差异；Max 实机不可用；原始 Max 文件缺失；Blender bitmask 与 Max 组不完全兼容；自定义法线在 MQ 旋转的本质限制；SGIO 新版本安装风险；大模型性能。
- **不做**：不改变现有发布版行为直到 D1–D3 + A4 确认；不猜 Max 实机行为；不覆盖用户样本（`D:\星空战车道`、`Downloads\1test3.fbx`）；不在真实插件目录留 probe/host 测试 DLL；不把“派生法线”当作者法线永久锁死。
- **备份**：改 SGIO/SG 前备份已安装 DLL；新功能分支 `fbx-roundtrip`；每个阶段 commit + 可回滚。

---

## 9. 明早你只需带这些

- [ ] D1 默认往返走外观优先（写 Normals）还是可编辑优先？
- [ ] D2 自定义法线旋转策略：保留+警告 / 允许重算 / 另做随动？
- [ ] D3 预设：保留 3 个 + 开关，还是 4–5 个 profile？
- [ ] Max 参考文件：M1 / M2 / M3（小模型；Max 版本+预设）；最好有原始 `1test3` 等 Max 原生大文件。
- [ ] 是否可开 Max 做导入/导出测试（否则阶段 B 待验证）。
- [ ] 分支 `fbx-roundtrip`、安装 SGIO 新版本：同意？
- [ ] 水杉是否 EX（能否导出原生 FBX 作对照）。
- [ ] `自带法线` 是否改为恢复打开时快照？

（没带齐也能开工：A 阶段与 Blender 侧不依赖这些；D1–D3 可先用文档里的默认方案推进，之后按你的决定调整。）
