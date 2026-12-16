# “平面锐边太多”诊断（2026-12-16）

工具：`D:\Mizuho\audit\tools\coplanar_edges.py`（逐文件统计硬边、其中共面硬边、零 mask 硬边、组不相交硬边、显式硬边）。

## 1. 关键数据

| 文件 | 边数 | 硬边 | 硬边率 | 硬边中共面（二面角<1°） | 共面占比 | 零 mask 对硬边 | 非同组硬边 | 显式硬边 |
|---|---|---|---|---|---|---|---|---|
| 轮子另一种2（v2.7 通用） | 16,144 | 14,237 | 88.2% | **1,480** | 10.4% | 6,839 | 7,398 | 0 |
| 轮子6（v2.7 MaxSG） | 13,072 | 9,529 | 72.9% | **984** | 10.3% | 6,743 | 2,786 | 0 |
| 轮子7（v2.7 通用） | 13,072 | 9,247 | 70.7% | **984** | 10.6% | 6,743 | 2,504 | 0 |
| 轮子5（v2.7 MaxSG，9 网格） | 78,432 | 66,363 | 84.6% | **7,728** | 11.6% | 58,005 | 8,358 | 0 |
| 轮子4（v2.7 MaxSG） | 13,072 | 9,529 | 72.9% | **984** | 10.3% | 6,743 | 2,786 | 0 |
| 1test2（v2.7 通用） | 399,919 | 103,088 | 25.8% | **13,638** | 13.2% | 57,662 | 37,089 | 8,331 |
| Max 2023 默认导出（N-only，推断边） | — | — | — | **0** | — | — | — | — |

- **Max 原生默认导出（N-only）用我们的法线推断：共面硬边 = 0**（Flak2/Mogeko/test/Building 的硬边二面角全部 ≥2°）→ 推断阈值（0.9999 ≈ 0.81°）本身不会把平面变锐。
- 问题集中在 **mask → ByEdge 的转换**：`BuildMeshData` 里只看 `masks` 是否相交：
  - 两个面 mask 都为 0（Max 未分组/“平面着色”）→ 判硬；
  - 两个面 mask 不同组（即使共面）→ 判硬；
  - 完全不看几何二面角，也没有“平面/Flat 面”概念。

## 2. 两个不同的“平面”问题

### A. 共面面片（真正的平面）

例：`轮子另一种2` 的 `obj1`（480 面）：硬边 504，其中 216 是共面硬边、216 是零 mask 对硬边——一个由零 mask 面组成的平面，内部边全部被标成硬边。
`轮子5` 共面硬边 7,728；`1test2` 13,638。

- 在 Max 里这些面没有平滑组 → 平面着色（flat）；共面面片法线相同，看起来和平滑一样。
- 在 Blender 里我们只写了 ByEdge（0=sharp），Blender 看到的是**每条边都锐**；平面外观虽然通常不变，但锐边数量巨大（编辑模式全橙、细分/倒角/自动平滑受影响；只要面稍微不共面就立刻变刻面）。
- **修复**：导出/导入 share 的“共面软化”规则——由 mask 推导 ByEdge 时，若该边所有相邻面二面角 < ε（建议 0.5° 或 1.0°）且没有显式边覆盖，则写 soft；显式边仍优先。mask 本身不改。
  - 同时**必须**让 ImportFBX 的“派生 vs 显式”判断使用同一规则，否则重导时这些共面 soft 会被当成显式覆盖（锁死分组）。
  - 预计：轮子另一种2 硬边 14,237→~12,757（-10%）；轮子5 66,363→~58,635；1test2 103,088→~89,450；且这些正是“平面上全部边”的那部分。

### B. 平面着色面（flat-shaded faces，mask=0）

Max 的“无平滑组”是**面级 flat**；Blender 的 flat 是 `sharp_face`（面级），**不需要**把每条边标 sharp。我们只有 ByEdge 层，于是把 flat 面编码成“所有边硬”。

- 对**平面** flat 面：A 的共面软化已能消掉内部锐边。
- 对**弯曲**的 flat 面（如 `轮子6` 的 `obj120`：3,840 硬边，全 ≥2°，零 mask 对硬边 1,920）：需要保留硬边才能表现刻面；但也可以用 **ByPolygon Face（0/1）** 让 Blender 用 `sharp_face` 表达 flat，锐边数可降到 0。
- Blender 只读**第一层** smoothing：
  - 若对象**没有多组硬边界**（平滑面只属于一个组，或全 flat）：可以写 **ByPolygon 0/1 Face 层**代替 ByEdge（0=flat、1=smooth）。Blender 得到 flat 面 + 平滑面，**零锐边**；Max 读 ByPolygon：0=无组/硬、1=组 1，等价；MQ masks 保留（组 1/0）；可往返。
  - 若对象有**多个组 + 硬边界**：必须用 ByEdge 表达组间硬边；flat 面只能表现为“所有边硬”。此时 A 的共面软化能救平面部分；弯曲 flat 面仍会多。
  - 另一条路是写 **Normals + ByEdge**（全通道）：Blender 默认 custom normals 保外观，锐边可软化；但 custom normals 会压过锐边编辑，直到用户清除；且与 D1/D2 相关。

## 3. 不是原因 / 需要排除

- 法线推断（N-only）不会把共面面片判硬（Max 原生数据 0 共面硬边）；如果看到平面上锐边，先看是不是 mask=0/不同组（A/B）或显式边。
- 显式边（source ByEdge）在 `轮子另一种2` 为 0；`1test2` 8,331 条（8 个对象），这部分是真实显式。
- 非流形：轮子另一种2 有 9,344 条非流形边；若共面重复面/双面导致，也会被 mask 规则判硬；共面软化同样覆盖。

## 4. 建议

1. **P0（小改动、低风险）**：`BuildMeshData` 的 mask→ByEdge 加“共面软化”（二面角 < 1° 且非显式）；ImportFBX 派生判断同步；SG 预览可选（外观不变，可不改）；验证：重导后仍 derived、Blender sharp 下降、外观一致。
2. **P1（按对象/目标 profile）**：对“单组/全 flat”对象用 ByPolygon 0/1 Face 层代替 ByEdge；多组对象保留 ByEdge + 共面软化；或提供“Blender Flat/Face” profile；与 D1/D3 一起定。
3. **验证**：`coplanar_edges.py` 前后对比；Blender 导入 sharp 数；轮子另一种2/轮子5/1test2/5Cockpit2；边界/非流形；确认 Max 端平面对应（Max 读 mask 不变）。

## 5. 已实现结果（2026-12-16 10:20，ExportFBXNative v2.9 + ImportFBX v1.9.5）

阈值按用户选择：**0.5°**。改动：
- `ExportFBXNative.cpp`：mask→ByEdge 时，相邻面二面角 < 0.5° 且非显式边 → soft；显式边保持；mask 不变；日志 `coplanar_softened_edges`。
- `ImportFBX.cpp`：ByEdge/mask 差异若在共面边（<0.5°）上，视为派生，不算显式覆盖（与导出共用规则）。
- `validate_fbx.py`：ByEdge/mask 差异按共面/非共面分开；共面差异不报冲突；全零 mask 冲突按非共面边判断；输出共面软化计数。
- `fbx_audit.py` / `fbx_channels.py` / `coplanar_edges.py`：区分 `coplanar_mismatch` 与 `explicit_mismatch`。

验证（`轮子另一种2` 经 `RoundtripPlaneHost`：导入 → 三预设导出 → 重导入）：
- 导出日志：`Smoothing: ... sharp_edges=12757 coplanar_softened_edges=1480`（改前 sharp 14237）。
- 导出文件：共面硬边（<1°）**1480 → 0**；sharp 14237 → **12757**（−1480）。
- Blender 5.3 导入：sharp **14237 → 12757**；外观域 CORNER；无 custom。
- 重导入 universal：`edge_state_derived=3 edge_state_explicit=0`（改前也 derived）→ 新导出的共面 soft 没有被误判成显式覆盖；mask 仍权威、可继续改组。
- `plane_rt_universal/maxsg/locked.fbx`：validator PASS（只有原有非流形警告）。
- UCtank 往返回归：**failures=0**（显式边路径不受影响；`coplanar_softened_edges=0`）。

尚未做 / 注意：
- **弯曲的 flat 面**（非共面）仍会被编码为全锐边；这是 B 项（ByPolygon 0/1 Face 层）的范畴，待 profile 设计；平面切割线已解决。
- **顺带发现的 Locked 往返问题已定位并修复（SG v3.16）**：`轮子另一种2` Locked 往返 normals 不一致（13,088/50,672）**不是导入/导出法线错误**——关掉 SmoothingGroup 插件后 0 failures；原因是原始 import（有 mask）自动接管预览后，宿主清空文档再导入 Locked（无 mask、作者法线）时残留预览仍重算并覆盖 FIX。v3.16 加了“自动接管的预览在当前文档无真实 mask 或有作者法线时跳过”的守卫；现在三预设往返 **全部 0 failures**（locked max 误差 1.33e-7），且 `阿松大/轮子6/UCtankSmooth/轮子另一种2` 的自动接管行为不变。
- 阈值 0.5°；若希望容忍轻微不共面的三角化平面，可改 `COPLANAR_SOFT_COS`（导入/导出两处）。
