SmoothingGroup — 水杉(Metasequoia 4)平滑组插件 v3.16
=====================================================

【v3.20 变更（2026-12-16）— 修复“渲染里点平滑组卡死闪退”】
- 根因：v3.17 权重功能在 `AnalyzeObject` 里新增写 `info.farea[fi]` / `info.fangle[fi]`，但 `farea`/`fangle` 没有按面数 resize；任何一次 SG 预览（点“平滑组”或 auto-adopt）都会写空 vector 越界。
  - 崩溃报告：`Metaseq.exe` 异常 `c0000005`，模块 `SmoothingGroup.dll`，偏移 `0x7bd9`；反汇编定位到 `AnalyzeObject` 中 `farea[fi]` 的写入指令（`movss [rax+r14*4], xmm9`，`rax=[r12+0x78]` 为空）。
- 修复：`AnalyzeObject` 开头 `farea.assign(nf,0)` / `fangle.assign(nf,{})`；并在面积/角度计算前校验顶点索引范围。
- 验证：5Cockpit2 打开触发 auto-adopt → `CreasePreview took 453 ms`，进程存活；该路径与点“平滑组”走同一个 AnalyzeObject/CreasePreview，崩溃已消除。已装 v3.20，请重新打开 MQ 后再试。
- 说明：Weight Angle/Area 的功能正确性仍未单独验证；但不再因此崩溃。

【v3.19 变更（2026-12-16）— 修复 InsertDocument 后 author_normals 丢失】
- 现象（host 复现）：`InsertDocument`（文件→导入到现有文档/合并导入）后，ImportFBX 在导入过程中创建/写入的 object userdata UID 被 MQ 合并丢弃：`author_normals`、`sgmask_fallback`、`uvmeta`、`primaryuv` 都变为 0；`author_normals` 直接打开正常。这会导致混合文档的 auto-adopt 误接管作者法线、旋转判定失效。
- 修复（SG 侧自愈）：在 auto-adopt 前 / `OnUpdateObjectList` 里按对象恢复作者标记：
  - N-only 且有 FIX 法线 → 作者法线；
  - 有 mask 且有 FIX、但 FIX 与 SG 预览不匹配（>1% 角>2°）→ 作者法线；
  - 恢复写回 `author_normals` 标记，后续 auto-adopt/旋转/关闭重开都按作者法线处理。
- 实测：M3 `InsertDocument` → `author_normals uid=262145 marked=3`、`author markers recovered: 3`；5Cockpit2 → `marked=19`、`recovered: 19`。
- 说明：`sgmask_fallback`/`uvmeta`/`primaryuv` 在 InsertDocument 下仍会丢（MQ 合并行为，非 SG 范围）；`sgmask` face 数据与 `edge_state` 正常。

【v3.18 变更（2026-12-16）— N_derived/custom 旋转策略】
- **N_derived**（SG 预览/自动接管法线）：仍随几何编辑/旋转重算（OnObjectModified → FlushPreview → CreasePreview）。
- **N_custom**（作者法线，有 author_normals 标记）：不被预览覆盖；几何被刚体旋转时，按顶点样本拟合旋转矩阵并旋转其 FIX 法线，保持自定义外观贴随几何。
  - 刚体判定：拟合残差 ≤ 0.002×包围盒对角线；非刚体编辑（缩放/改点）不旋转法线，只刷新快照。
  - 实测（M3 三对象，绕 Z 90°）：残差 2.8e-14；导出法线与“原法线旋转 90°”最大差 **0.017°**（浮点舍入），>1° 为 0。
  - 该旋转函数用 `sg_author_snapshot`/`sg_author_rotate` 用户消息做自测；真实触发在 `OnObjectModified`（host 直接改顶点不触发 MQ 事件，未在 host 里覆盖该接线）。
- 待查：host 用 `InsertDocument` 导入 M3 后 `FindObjectUserData("author_normals")` 返回 0（直接打开正常）；可能影响“文件→导入到现有文档”场景，需要后续确认/修复。

【v3.17 变更（2026-12-16）】
- **按对象 auto-adopt**：混合文档（如 5Cockpit2：78 mask + 19 作者法线）不再整份跳过；只对“有真实 mask 且无 author_normals”的对象自动接管，作者法线对象保持不动（日志 `auto-adopt SG preview per-object (eligible=69 authored=19 nomask=9 fixed=1)`）。
- **法线权重模式**：SG 面板新增 `Weight` 下拉：Uniform（默认）/ Angle / Area；预览/OBJ 导出/自动接管法线按所选权重平均（默认 Uniform 与旧行为一致）。
- 自动化：`SG_WEIGHT_MODE=uniform|angle|area` 可在启动 MQ 前覆盖权重模式。
- 状态：Weight 的 Angle/Area **功能验证未通过**——探针（轮子另一种2，auto-adopt 后导出 locked）uniform 与 area 法线逐角 0° 差异；疑似预览/导出时序或取法；默认 Uniform 不变，待继续排查。

【SmoothingGroup IO v1.6（2026-12-16）】
- MQX 持久化新增两个来源标记：
  - `AuthorNormals`（对象 userdata `author_normals`）：保存作者法线标记，重开后 SG 不再把它当“可自动接管”的派生法线；
  - `MaskFallback`（对象 userdata `sgmask_fallback`）：保存“组是回退合成岛”的标记，重开后不会被误当原始组。
- 验证：**已实机通过**（MQX 保存→重开，用户确认 OK）；`AuthorNormals`/`MaskFallback` 可跨保存/重开恢复。
- 兼容：无这些标签的旧 MQX 行为不变；SG 读取侧已在 v3.16 用“无真实 mask”兜底。

【v3.16 变更（2026-12-16）】
- 自动接管的预览只在当前文档有真实 SG mask 且无作者法线时生效：如果预览是自动接管的（非用户点击），而当前文档内容变成“无 mask”或“带作者法线”（例如把 Locked/Max 默认文件导入到已激活预览的文档），则跳过预览、保留固定法线；用户手动点“平滑组/组合/显式”仍会强制应用。
- 修复 `轮子另一种2` 往返：Locked 预设重导的 normals 不一致（13,088/50,672）在 SG v3.16 下消失（三预设均 0 failures）；`阿松大` 自动接管 / `轮子6` 跳过 / `UCtankSmooth` 保留作者法线 / `轮子另一种2` 自动接管 行为不变。

【v3.11–v3.14 变更（2026-12-15/16 全量检修）】
- 预览不再在切到旋转等工具时退出：SG 预览保留并在旋转/撤销/重做后按新几何重算（即使面板未激活）。
- 自动接管（打开文档时套用 SG 预览）只在“存在真实非零 SG mask + 无作者法线标记 + 固定法线与当前预览一致（或尚无固定法线）”时发生；否则保留原法线并在 sg_debug.log 记录原因。
  - 阿松大.mqoz（FIX 与当前 mask 预览 0 mismatch）→ 自动接管。
  - 轮子6.mqoz（FIX 来自旧预览/作者法线，15,216/25,664 角 >0.5°）→ 不接管；按“平滑组”可显式重算。
  - 导入的 UCtankSmooth/5Cockpit2 等带作者法线的文件 → 不接管；作者法线保留。
  - 无固定法线的导入文件（轮子6.fbx/轮子另一种2/1test3 等，含 mask）→ 自动接管。
- “自带法线”清除所有固定法线（含作者法线）且不再恢复快照；保存保留当前（可能是预览）法线；Exit 恢复打开时快照。
- ImportFBX v1.9.4 在 ByEdge 与 mask 一致时不设显式覆盖；作者法线写 author_normals 标记。
- v3.15：`清除覆盖（恢复 SG）` 现在同时清掉折痕，避免之后再启用显式边时旧折痕复活。
- 已知：1test3（218,575 面）每次全场景预览重算约 1s，无节流。
- 审计报告：D:\Mizuho\audit\sg_interaction.md。

【安装】
将 SmoothingGroup.dll 复制到：
  %APPDATA%\tetraface\Metasequoia4_x64\Plugins\Command\
将 SmoothingGroupIO.dll v1.5 复制到：
  %APPDATA%\tetraface\Metasequoia4_x64\Plugins\Station\
两者应一起更新。

【功能】
- 32 组归入/移出、所属组高亮、按组选择、按组上色；
- 工具内面选择：左键切换、Shift 加选、Ctrl 减选、拖动连续选择；
- 自动分组与选区分组，支持冲突处理和 32 组溢出提示；
- 法线预览：自带、SG、组合、显式边；
- 显式边状态优先于 SG；“清除覆盖”可恢复 SG 判定；
- 锐边选择、标记/清除折痕、按折痕分组；
- OBJ 自带法线模式直接读取 MQObjNormal 当前逐角法线；
- OBJ 保留对象名、主 UV、原始 SG mask 和旧版水杉边编号；
- 原始 mask 与标准 OBJ s 的近似拓扑表达分离。

【持久化】
新文件由 SmoothingGroupIO（E2）独占写入 SG、EdgeState、PrimaryUV、PrivateUV。
主插件保留旧 E1 文件读取路径；E1/E2 同时存在时 E2 对应字段优先。
SG 全零但已分配的数据也会保存；非法十六进制负载安全回退并记录日志。

【验证】
已实测三个不同的逐角固定法线经 BUILTIN OBJ 导出精确保留，且不输出标准 s 行。
SG 和 crease 数值在保存、完全关闭水杉、重开后保持一致。

【源码】
SmoothingGroup.cpp + SmoothingGroupIO.cpp + build.bat + build_io.bat。
SmoothingGroup 需要 MQ3DLib.cpp；按本机修改 SDK 和编译器路径后构建。

Metasequoia 及其 SDK 版权归 tetraface Inc. 所有。
