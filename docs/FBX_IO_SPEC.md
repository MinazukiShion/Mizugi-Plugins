# FBX 导入/导出行为规格（草案 v0.1）

日期：2026-12-16
状态：**规格先行**；实现按本文档逐项落地，未验证项不宣称通过。
默认预设：**通用 / 全通道（外观优先）**（用户确认）。

> 核心原则
> 1. 只有**一套** ImportFBX / ExportFBXNative 管线；Max、Blender 不是单独的功能/代码路径，而是**选项预设**。
> 2. 预设 = 一组参数的默认值；所有参数都可继续微调；用户可保存自定义预设。
> 3. **先定行为（参照 Max / Blender / MQ 的真实语义与开关），再拆分参数/预设，最后实现**。
> 4. 不静默猜测、不静默回退、不把“回退合成”的数据当原始数据回写；不可表示处必须提示。
> 5. 验收按目标分别做：Blender 能导入不算通过；Max 必须实机验证。

---

## 1. 三家语义事实（设计依据）

| | Max | Blender | Metasequoia 4 |
|---|---|---|---|
| 原生平滑概念 | 平滑组（ByPolygon 位掩码，≤32 组）+ 面法线 | 面 flat/smooth + 边 sharp + 自定义角法线 | 无组/无 sharp 边；facet 角度 + 固定法线 + 折痕（折痕仅细分） |
| 默认导出 | **只写显式法线**（实测 40 个 Max 2023 文件均为 N-only；RA=1、RO 缺省） | **Normals Only**（各模式都写法线） | 无 FBX（EX 原生；不依赖） |
| 组 | 需勾 “Smoothing Groups” 才写 ByPolygon | 导出选 “Smoothing Groups” 才写 ByPolygon；ByPolygon 只按 0/非0 读 | 插件数据（face userdata `sgmask`） |
| 锐边 | 不读 ByEdge | ByEdge（第一层）；导出 “Edge” 才写 | 插件数据（`edge_state` + crease） |
| 读取层 | 按类型读 ByPolygon；导入开关 SG 开/关 | **只读第一个** smoothing 层；ByEdge→sharp；ByPolygon→0/非0 | — |
| 冲突 | 组与自定义法线**不能同时保留**：SG 开→组赢（法线修改被忽略）；SG 关→法线赢（组被忽略）；无组+SG 开→从法线反推组 | Custom Normals 默认开→法线压过锐边；关→按锐边/面标记重算 | 预览/固定法线；SG 预览会写 FIX；`author_normals` 标记导入作者法线 |
| 其他 | 无组时 To/From 需注意；保留层级/轴/单位 | 轴/单位/Apply Transform；忽略 UVSet 名 | 无原生组/边；MQO/MQX 需插件数据；`N()`/`CRS` 语义不同 |

**已确认 / 待验证**
- 已确认（文档 + 实文件/实跑）：
  - Max 默认 N-only（40 文件）；Max 2023 写 **FBX 7700**（25 字节节点头，zlib 数组；M1 大网格 Smoothing 5400 ints→150 B）。
  - Max 勾 Smoothing Groups（M1）实测：ByPolygon 位掩码 1×24、2×24、4×24、**3×12（重叠）**、0×12（flat）；Max 导入 SG 开时组完整还原（含重叠）、SG 关时组为 0；N-only（M2）SG 开时 Max 从法线反推组。
  - Blender 各模式与读取规则（官方文档 + 5.3 探测）；Max 组/法线互斥（官方文档）。
  - **ImportFBX v1.9.7**：raw mask 支持 7.5+ 节点头 + zlib；Max M1/M1-large raw 命中 1/0、无回退；M2 推断边为 derived（不再 explicit）。
- **已修复（ExportFBXNative v2.11，2026-12-16）**：Max 2023 现在能导入我们的三个预设（3 对象、面数 3152/480/9792）。根因是 **footer padding 位置**、**LayerElementSmoothing Version 101→102**、**FileId/CreationTime 成对一致**；详见 `docs/MAX_2023_FINDINGS.md`。
- **Max 2023 层序实测（重要）**：Max 只按**第一个** Smoothing 层取组。
  - `FBX Max 平滑组`（仅 ByPolygon）→ SG 开：组 = mask 逐面一致（含重叠）；SG 关：全 0。
  - `FBX 锁定外观`（仅 Normals）→ SG 开：Max 从法线反推组；SG 关：全 0。
  - `FBX 通用 / Blender 可编辑`（ByEdge 第一、ByPolygon 第二）→ Max SG 开读到 **ByEdge 层**，组不是 mask；**不要给 Max SG 开用通用预设**。
  - 因此 **Max 与 Blender 对第一层的要求相反**：单一全通道文件无法同时让 Max SG 开拿到组、Blender 拿到可编辑锐边；**选项/预设必须显式选目标**，默认“通用/全通道”需重构（见下）。
- **已验证（2026-12-16）**：Max SG off 导入→导出，`locked/universal/maxsg` 与 Max M1/M2 逐角法线 **max 0.0000°**；M3（`max_M3_custom.fbx`，Max 导出的自定义法线）导入 MQ → `author_normal_meshes=3`/`edge_state_derived=3`。obj3 面/顶点序被 Max 重排但法线逐角一致。详见 `docs/MAX_2023_FINDINGS.md` 4.3。
- **已验证（2026-12-16）**：Max SG 开时按组重算法线（与作者法线最大差 ~34°）；SG 关逐角 0.0000°。即 Max 中“组/法线”互斥：外观优先→SG 关，组编辑→SG 开。详见 `MAX_2023_FINDINGS.md` 4.4。仍待：Max 9/2023 差异；Edit Normals 手工改法线样本。
- Max 2023 位置：`D:\Autodesk\autodesk\3ds Max 2023`；桌面 `Change Graphics Mode - 3ds Max 2023.lnk` = `3dsmax.exe -h`；`3dsmax.exe -U MAXScript <script>` 可自动运行（已用）。

---

## 2. 通道模型（G / S / N + 来源）

- **G**：面组/面标记。来源分：原始 ByPolygon 位掩码 / 原始按 0-1 / 回退合成岛 / 从边或法线重建 / 无。
- **S**：边状态。来源分：显式 ByEdge / 显式 crease-覆盖 / 由 G 派生 / 由法线推断 / 无。共面 0.5° 软化属于派生规则。
- **N**：角法线。来源分：作者（FIX，`author_normals`）/ 显示派生（SG 预览、MQ 自动）/ 文件导出派生。
- **来源（provenance）**：G/S/N 分别记录 `kind`（original / derived / fallback / rebuilt / none）、`author`、`explicit`、原始是否为 0-1、回退标记 `sgmask_fallback`、权重模式。
- 判定关系（唯一实现，导入/SG/导出/验证器共用）：
  - 面平滑：同组（mask 交集）或显式 soft 边；`mask=0` 默认 flat；共面且通过 0.5° 视为 soft（除非显式覆盖）。
  - 显式边优先于 mask；派生边不覆盖 mask。
  - 作者法线默认不因 SG 预览/自动接管被覆盖；派生法线可随旋转/重算。
- 现状：规则分散在 ImportFBX、SmoothingGroup、ExportFBXNative、validate_fbx 四处（共面软化已同步）；**规格要求收敛为一处共享语义**。

---

## 3. 源类型与导入规则

| 源类型 | 文件里通常有什么 | 默认解释 | 注意事项 |
|---|---|---|---|
| Max 默认（N-only） | 只有 Normals | 保作者法线；无 G；从法线不连续推断 S（0.81°） | 源里没有组；不要声称“导入丢组” |
| Max 勾 SG（M1） | ByPolygon 位掩码 + Normals | 原始 G + 作者 N；S 由 G/显式边派生 | ByPolygon 压缩需 zlib raw 读取；**待实测** |
| Max 自定义法线（M3） | Normals（自定义） | 作者 N；G 视文件 | 与组互斥；**待实测** |
| Blender Normals Only | 只有 Normals | 作者 N；无 G；S 推断 | 默认导出；源无组 |
| Blender Edge | ByEdge + Normals | 显式 S + 作者 N；G 无 | 第一层是 ByEdge |
| Blender Face | ByPolygon 0/1 + Normals | G=按 0/1（不造组号）；S 派生 | 与位掩码区分 `0-1 ambiguous` |
| Blender Smoothing Groups | ByPolygon 位掩码 + Normals | 原始 G + 作者 N | 大文件压缩；v1.9.6 前 96/107 回退 |
| 我们 v2.7 旧文件 | 未压缩 mask/ByEdge；按预设 | 同对应预设 | 旧文件兼容 |
| 我们 v2.10+ 文件 | zlib 压缩数组；全通道等 | 同对应预设 | v1.9.6 起 raw 读取支持 zlib |
| 其他/7.5+/ASCII | — | 尝试 ufbx；raw 读取器 v1.9.7 起支持 7.5+（Max 2023 = 7700）；ASCII 仍回退 | 回退时 WARN + 标记 |

### 3.1 导入参数（默认值 / 可选项）

| 参数 | 默认 | 可选 | 说明 |
|---|---|---|---|
| 来源 | 自动检测 | 自动 / Max / Blender / 其他 | 只影响默认值与警告；不改变读取能力 |
| 原始平滑组 | 读取 ByPolygon 原始组 | 读取 / 不读取 / 无组时从 ByEdge·法线重建 | 读取需 raw 成功 |
| raw 读取失败 | 警告 + 回退 + 标记 | 警告+回退 / 取消导入 / 当无组 | 回退合成组标记 `sgmask_fallback`，默认不按原始组回写 |
| ByEdge | 显式覆盖 | 显式覆盖 / 仅校验 / 忽略 | 偏好“显式边优先” |
| N-only 推断锐边 | 开（0.81°） | 开/关/阈值 | 仅无 G 且无显式 S 时 |
| 作者法线 | 保留（FIX） | 保留 / 忽略 | 作者法线标记 `author_normals` |
| 法线分类 | 作者→custom；派生→derived | custom 锁定 / derived 可随旋转重算 | 阈值/权重后续 |
| G↔S 冲突 | 显式边优先 | 显式边优先 / 以组为准 / 以边为准 | 覆盖冲突时行为 |
| 共面软化 | 开（0.5°） | 开/关/阈值 | 平面三角化切割线不硬 |
| 变换/场景 | 保留本地 TRS；世界空间顶点 | 轴/单位/缩放/应用变换；隐藏对象；材质/贴图；UV 通道/私有 UV；相机/灯光；实例化 | 参照原版 OBJ 选项 |

### 3.2 导入硬规则

1. **raw 读取失败不得静默**：写 `WARN: raw ByPolygon masks unavailable...`，对象 userdata `sgmask_fallback=1`，日志 `mask_fallback_meshes=N`。
2. 回退组**不得默认当作原始组回写**；导出时要么排除、要么标记/要求确认。
3. 源里没有组（Max 默认 / Blender 默认 N-only）不得凭空造组号；需要组时由“从 ByEdge·法线重建”显式开启。
4. 源里 `0/1` 的 ByPolygon 不伪装成 32 位组号；记录 `0-1 ambiguous`。
5. ByEdge 与 mask 不一致：默认按显式覆盖，但必须记录哪些是显式（现状 log `edge_state_explicit/derived` 仅计数，需按对象）。

---

## 4. 导出预设（= 参数默认值）

| 预设 | Normals | ByEdge | ByPolygon | 层序 | 目标端怎么用 | 适用 |
|---|---|---|---|---|---|---|
| **通用 / 全通道（外观优先，默认）** | 有（作者优先，缺省派生） | 有（第二层） | 有（第一层） | **ByPolygon 第一** | Max SG 开→组、关→法线；Blender Custom 开→法线、关→ByPolygon 0/非0（无锐边编辑） | 跨端外观 / Max |
| Max 平滑组 | 有 | 无 | 有（第一层） | ByPolygon 第一 | Max SG 开→组；SG 关→法线 | 只回 Max |
| Blender 可编辑 | 无 | 有（第一层） | 有（第二层） | **ByEdge 第一** | Blender 关 Custom→可编辑锐边 | 只回 Blender（编辑） |
| 锁定外观 | 有 | 无 | 无 | — | 只看外观 | 资产锁定 |
| 自定义 | 用户 | 用户 | 用户 | 用户 | 任意组合 | 高级/保存 |

**为什么不是“一个全通道文件通吃”**
- 实测 Max 2023 **只按第一个 Smoothing 层取组**：ByEdge 第一时 Max SG 开读到 ByEdge，拿不到 mask；ByPolygon 第一时 Max 才得到 mask 组。
- Blender 也读第一层，但 ByEdge 第一才能得到可编辑锐边；ByPolygon 第一只能得到 0/非0 的面平滑。
- 因此默认全通道取 **ByPolygon 第一 + Normals**（外观优先、Max 可拿组）；要编辑锐边用 **Blender 可编辑**（ByEdge 第一）。

**通用（默认）目标端结果**
- Max：SG 开 → 用 ByPolygon 组（无组时从法线反推）；SG 关 → 用 Normals。**无法同时保留两者**。
- Blender：Custom Normals 开 → 用 Normals；关 → 第一层 ByPolygon 只当 0/非0，**得不到锐边**（要锐边用 Blender 可编辑）。
- MQ：组/边为插件数据；法线为作者/派生；预览不静默覆盖作者法线。

### 4.1 导出参数（默认值 / 可选项）

| 参数 | 默认（全通道） | 可选 | 说明 |
|---|---|---|---|
| Normals | 自动（作者优先，否则派生） | 自动 / 始终 / 从不 / 仅作者 | 全通道写 Normals；可编辑/锁定按预设 |
| ByEdge | 开 | 开/关 | 1=soft/0=sharp；放第一层 |
| ByPolygon | 开 | 开/关 | 位掩码；放第二层 |
| Face 0/1（flat） | 后续 | 自动/开/关 | 弯曲 flat 面编码；当前仍全锐边 |
| Edges | auto（ByEdge 时写） | auto/开/关 | 保留与 ByEdge 对齐 |
| 显式边 | 优先 | 优先 / 仅非共面 / 以组为准 | 与导入冲突策略对齐 |
| Max 无组回退 | Normals | Normals / ByEdge / 报错 | MaxSG 无 G 时避免写空组 |
| MaxSG 丢显式边 | 警告 | 警告/保留 ByEdge/中止 | Max 不读 ByEdge；不静默丢 |
| 共面软化 | 开 0.5° | 开/关/阈值 | 与导入/验证一致 |
| 层顺序 | ByEdge 第一、ByPolygon 第二 | 可调 | Blender 只读第一层 |
| 压缩 | 开（miniz；压不小回退 raw） | 开/关 | 关仅用于兼容/调试 |
| UV 去重 | 开 | 开/关 | 真实 UVIndex |
| 法线来源 | 作者优先/当前显示/派生 | — | “当前显示”会把预览写进文件，需明示 |
| 变换/场景 | 保留本地 TRS；顶点世界坐标 | 轴/单位/应用变换；隐藏对象；贴图；实例化 | — |

### 4.2 导出硬规则

1. 目标预设只改默认开关，**不是分支**；所有开关可微调。
2. 不静默丢掉用户数据（显式边、作者法线、组、重叠）：丢/回退必须 WARN，并在导出摘要中列出。
3. 摘要（UI+日志）：层清单、目标端开关、回退/丢失项；`Max 不能同时保留自定义法线与组` 固定提示。
4. 全通道顺序：ByEdge 先（Blender 第一层）、ByPolygon 次（Max 按类型读）；`Edges` 与 ByEdge 对应。
5. 作者法线/派生法线：`Normals=自动` 取作者优先；`当前显示` 明确表示“把 SG 预览结果写出”。

---

## 5. 内部、持久化与预览

- G：face userdata `sgmask`；标记 `sgmask_fallback`、`0-1` 来源。
- S：对象 userdata `edge_state`（explicit/derived）+ crease 0.5°；SGIO 存 `SG`、`EdgeState`。
- N：FIX + `author_normals`（仅对象 userdata，**当前不持久化**）；SG 预览写 FIX；快照/`自带法线`/保存会改变可见状态。
- **已做并验证（SGIO v1.6）**：`author_normals` 与 `sgmask_fallback` 写入/恢复 MQX（`<AuthorNormals>`/`<MaskFallback>`）；**实机 MQX 保存→重开验证 OK**（用户确认）。仍待：来源/kind、权重持久化；预览/显示与保存/导出分离；`author_normals` 在“清空后重导”场景 SG 读到 0（v3.16 以“无真实 mask”兜底）。
- **选项**：导出 v2.13 / 导入 v1.9.8 已实现（见 §6）。
- 导出读的是文档当前状态；`Normals=作者` 时只取作者；不能把预览当作者。

---

## 6. UI / 自动化 / 兼容

- **已实现（导出 v2.14 / 导入 v1.9.9）**：文件类型只有一个 **FBX**；导出对话框 = 内置目标预设下拉 + 四个开关 + **恢复默认** + 确定/取消；导入对话框 = 四个开关 + **恢复默认** + 确定/取消。**对齐官方**：官方 FBX/OBJ 导入导出都是“选项 + Restore to default”，没有命名预设保存/删除（详见 `docs/OFFICIAL_IO_REFERENCE.md`）；因此本插件不提供用户命名预设，预设 = 内置目标 + 开关 + 恢复默认。INI 预填；`FBX_OPTIONS_SILENT=1` 跳过，脚本用 `FBX_OPTIONS_TARGET=0..3` 选目标。
- **已实现（导入，v1.9.8）**：`FBX 导入选项`（保留作者法线 / N-only 推断锐边 / ByEdge 显式覆盖 / raw 组失败回退；可取消）；写入 `%APPDATA%\...\fbx_import.ini` 预填；`FBX_OPTIONS_SILENT=1`（及后台/缩略图）跳过。已验证 `author=0`→`author_normal_meshes=0`；`infer=0`→无推断边。
- 仍待：保存多套命名自定义预设；把文件类型收敛为一个 FBX + 目标下拉（当前 4 个预设条目 + 对话框）。
- 原设计：文件类型只保留一个 `FBX (*.fbx)`；导入/导出弹选项对话框：
  - 目标/来源预设下拉（通用全通道默认、Max、Blender、可编辑、锁定、自定义）；
  - 通路/策略开关（上表）；高级折叠；摘要 + 警告；
  - 记住上次；可保存用户预设；可恢复默认；菜单入口“FBX 选项…”；
  - 后台/缩略图/测试静默（不弹窗）；host/脚本用保存配置或环境变量指定预设。
- 旧 3 个 index 只映射为内部预设兼容（不再作为独立文件类型）。
- SDK 无导入/导出插件现成选项页；用 `MQDialog`/`MQWindow` 实现；不影响 `IsBackground`/`IsThumbnailMode`。
- 不依赖 MQ 原生 FBX；原生 OBJ 选项仅作 UX 参考。

---

## 7. 验收矩阵（必须按目标断言）

| 用例 | 目标/开关 | 期望 |
|---|---|---|
| 全通道：MQ→FBX→Blender | Custom 开 / 关 | 开：法线一致；关：锐边与 ByEdge 一致 |
| 全通道：MQ→FBX→Max | SG 开 / 关 | 开：组/重叠一致；关：法线一致；无组时 Max 反推 |
| Max：MQ→FBX→Max | SG 开 | 组一致；显式边按回退策略 WARN/保留 |
| Blender：MQ→FBX→Blender | Custom 开 / 关 | 法线 / 锐边分别一致 |
| 可编辑：MQ→FBX→MQ | — | mask、ByEdge、edge_state 一致；无作者法线 |
| 锁定：MQ→FBX→MQ | — | 法线一致；组/边按预期不写 |
| Max 源→MQ→导出 | M1/M2/M3 | 源无组不造组；M1 组号/重叠保留；M3 作者法线保留 |

**断言（缺一不可）**
- 顶点/面序、UV 逐角精确；法线逐角（按来源分类）；
- **mask 逐面精确（含组号/重叠/0-1）**；
- **ByEdge 逐边精确**；`edge_state_derived/explicit` 与预期一致；
- `raw_mask_hits == 有 mask 的网格数`、`raw_mask_misses==0`、`mask_fallback_meshes==0`（受支持源）；
- 层集合/顺序精确；`Edges` 与 ByEdge 对齐；压缩/UV 去重不改变语义；
- 大小回归；目标端实机结果（Max 导入开关 / Blender Custom 开关）。
- 工具：`ImportFBX/check_import_log.py` 检查 raw/回退；`ExportFBXNative/validate_fbx.py` 结构；`fbx_channels`/`fbx_audit` 通道；轮子/UCtank host 需补 mask/ByEdge 断言（目前只比顶点 + Locked 法线）。

---

## 8. 实施顺序与当前状态

已完成（本轮）
- 共面 0.5° 软化（v2.9/v1.9.5）；zlib 压缩 + UV 去重（Export v2.10）；SG 预览守卫（v3.16）。
- **P0 raw mask zlib 读取（Import v1.9.6）**：`encoding=1` 解压；回退 WARN+`sgmask_fallback` 标记；验证：
  - v2.10 轮子压缩文件重导：`raw_mask_hits=3/misses=0, sg_islands=0, derived=3, explicit=0`（修前 0/3、2961、explicit=3）；
  - Blender UCtank SG 大文件：`hits=107/misses=0, islands=0`（修前 11/96、58,965）；
  - 轮子三预设往返 0 failures；`check_import_log.py` 作为回归守卫。
- **Max 2023 实机（Import v1.9.7）**：raw 读取支持 FBX 7.5+/7700；M1/M1-large `hits=1/0, islands=0`、mask 1/2/4/3/0 保留；M2 推断边改 derived；详见 `docs/MAX_2023_FINDINGS.md`。
- 默认预设确定：**通用/全通道（外观优先）**。
- 本规格文档。

**2026-12-16 更新**：Max 2023 导入兼容已修复（v2.11）；v2.12 已按“Max 只读第一层”重构预设：默认 **通用/全通道 = Normals + ByPolygon 第一 + ByEdge 第二**（Max 拿组、Blender 用 Normals 保外观）；**Blender 可编辑 = ByEdge 第一 + ByPolygon 第二（无 Normals）** 单独负责锐边编辑。Max/MaxSG/锁定在 Max 2023 实测导入，Max SG 开组 = mask 逐面一致。

待做（顺序）
1. **修导出器 Max 兼容**（P0；见 `docs/MAX_2023_FINDINGS.md`；拿错误文本 → 定位 → 修 → Max 实机导入 0→1）；生成 M3；实测我们的文件在 Max SG 开/关。
2. 统一 G/S/N 语义层 + 来源持久化（SGIO/MQX）；预览/显示与作者分离；修 `author_normals` 清空重导读不到。
3. 选项/预设实现：单 FBX + 对话框 + 预设/自定义/静默；`ImportFBX` options 结构；`ExportFBXNative` 扩展 options。
4. 语义回归：轮子/UCtank host 加 mask/ByEdge/edge_state 断言；`check_import_log.py` 接入。
5. ~~flat 面编码~~（v2.15 自动 Face 0/1：仅 0/1 mask 且无显式边的对象只写 ByPolygon 0/1；5Cockpit2 13/78 命中；**Blender 逐对象复核：13/13 flat/smooth 与 mask 一致、sharp=0**）；~~按对象 auto-adopt~~（SG v3.17：5Cockpit2 eligible=69 authored=19 nomask=9，只接管 mask 且无作者标记对象）；**权重模式**（SG v3.17 Weight: Uniform/Angle/Area，默认 Uniform；Angle/Area 功能验证**未通过**：探针导出 uniform/area 逐角 0° 差异，疑似预览时序或导出取法，待查）；**N_derived/custom 旋转策略已实现（SG v3.18）**：派生法线随编辑/旋转重算；作者法线不被预览覆盖，几何刚体旋转时按顶点样本拟合 R 旋转 FIX（残差 2.8e-14；导出 vs 期望旋转最大差 0.017°）；非刚体编辑不旋转只刷新快照。**已修（SG v3.19）**：`InsertDocument` 后 `author_normals` 等 object userdata UID 被 MQ 合并丢弃；SG 在 auto-adopt 前/OnUpdateObjectList 按对象恢复作者标记（N-only FIX 或 FIX 与预览不匹配）——M3 `recovered:3`、5Cockpit2 `recovered:19`。`sgmask_fallback`/`uvmeta`/`primaryuv` 在 InsertDocument 下仍会丢，待查。
6. raw 读取器：FBX 7.5 头；mapping/Direct 校验；多层选择；>32 溢出策略。

---

## 9. 未决与风险

- Max 许可未激活（当前唯一阻塞 Max 实机/参考文件的点）；Max SG-on 布局与 Max 导入开关结果未实测。
- “原版（MQ 自带）除 Blender 导出外都坏”这一前提未逐项复现；设计上已不依赖原生 FBX。
- `author_normals` 不持久化、对象 userdata 在清空重导后的生命周期未明；v3.16 仅以无 mask 兜底。
- 完整语义统一前，任何一处规则修改都可能再次出现“三处不同步”；后续修改必须同步 spec/validator/测试。
