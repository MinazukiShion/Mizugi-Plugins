ImportFBX — 水杉(Metasequoia 4)FBX 导入插件 v1.9.9
==================================================

基于 ufbx（MIT，https://github.com/ufbx/ufbx）的静态 FBX 导入器。

【v1.9.9 变更（2026-12-16）— 对齐官方 FBX/OBJ 导入选项做法】
- 对话框改为官方风格：一列选项开关 + **恢复默认** + 确定/取消（官方 FBX/OBJ 导入均为“Options/选项 + Restore to default”，没有命名预设保存/删除）。
- 四个开关不变：保留作者法线(FIX) / N-only 推断锐边 / ByEdge 显式覆盖 / raw 组失败回退；恢复默认全部置开。
- INI 预填与 `FBX_OPTIONS_SILENT=1`（后台/缩略图）保留。

【v1.9.8 变更（2026-12-16）— 导入选项对话框】
- 导入时弹出 **FBX 导入选项**（2×2 开关；可取消）：
  - 保留作者法线 (FIX)（默认开）：关→不写 FIX/author 标记；MQ 自动法线。
  - N-only 推断锐边（默认开）：关→N-only 不生成推断边/edge_state。
  - ByEdge 作为显式覆盖（默认开）：关→忽略 ByEdge 层（不锁显式边）。
  - raw 组失败时回退（默认开）：关→读不到原始 ByPolygon mask 时不造岛组（WARN `fallback disabled`）。
- 选择写入 `%APPDATA%\tetraface\Metasequoia4_x64\fbx_import.ini` 预填；`FBX_OPTIONS_SILENT=1`（以及后台加载/缩略图）跳过对话框。
- 已验证：`author=0` 导入 Max M1 → `author_normal_meshes=0 author_marker_stored=0`；`infer=0` 导入 M2 → 无推断 edge_state；静默默认下轮子三预设往返 0 failures。

【v1.9.7 变更（2026-12-16，Max 2023 实机）】
- raw mask 读取支持 **FBX 7.5+ 的 25 字节节点头（64 位偏移）**；Max 2023 写 **FBX 7700**（实测 M1），之前版本号 >=7500 直接 return，所以 Max 勾 Smoothing Groups 的文件全部回退成岛（`raw_mask_misses`）。现在 Max M1：`raw_mask_hits=1/misses=0, sg_islands=0`（小 96 面 / 大 5400 面；mask `1,2,4,3,0` 与重叠组 3 保留）。
- N-only 文件从法线推断出的边改为 **derived**，不再写 `edge_state` 显式覆盖（之前 N-only 被标成 explicit，SG 里改分组会被推断边压住）。Max M2：`edge_state_explicit=0 derived=1`。
- 仍限：不校验 mapping/Direct；只取第一个 ByPolygon；7.5+ 仅 raw mask 读取支持（ufbx 本身一直支持 7700）。

【v1.9.6 变更（2026-12-16）】
- 原始 ByPolygon mask 读取支持 **zlib 压缩数组（encoding=1）**（miniz）；之前只认未压缩数组，Max/Blender 大文件以及我们 v2.10 压缩后的导出全部读不到，会静默回退成布尔岛重编组（组号/重叠丢失、ByEdge 变 explicit）。实测修复后：v2.10 轮子文件 `raw_mask_hits=3/misses=0, sg_islands=0`；Blender UCtank `Smoothing Groups` 大文件 `raw_mask_hits=107/misses=0, sg_islands=0`（修前 11/96、58,965 岛）。
- 回退不再静默：读不到 raw 组时写 `WARN: raw ByPolygon masks unavailable...` 并给对象加 `sgmask_fallback=1` 标记（日志 `mask_fallback_meshes=N`）；后续 SG/选项可据此不把合成组当原始组。
- 仍有限制：raw 读取器按 13 字节节点头解析，不支持 FBX 7.5；只读 `'i'` 数组、不校验 mapping/Direct；7.5/ASCII/其他映射仍走回退（会 WARN）。

【v1.9.5 变更（2026-12-16）】
- **共面软化配套（0.5°）**：比较 ByEdge 与 mask 推导结果时，相邻面二面角 < 0.5° 的共面边差异一律视为派生，不再判成显式覆盖（ExportFBXNative v2.9 会在这些边写 soft）。这样“平面三角化、不加平滑组”的文件重导后仍是 SG mask 权威、可继续改组；旧导出（共面 ByEdge=hard）也兼容。

【v1.9.4 变更（2026-12-16 全量检修）】
- ByEdge 与 ByPolygon mask 推导逐边一致时不再写入 edge_state/折痕：避免 SG 预览被“显式折痕优先”锁死，导入后改分组立即生效。只有真正与 mask 不一致的显式边（或无 mask 的 ByEdge）才保留显式覆盖。
- 写入对象用户数据 author_normals=1 标记作者法线；SmoothingGroup v3.14+ 不会把这类固定法线自动覆盖为 SG 预览。
- 非 ASCII 对象名/材质名改用 UTF-8→宽字符 SetName，修复导入后中文名乱码。
- 共享同一 Geometry 的多个 Model（实例化）复用同一份原始 mask，不再出现第一个实例有组、后续实例丢失。
- 移除 ufbx.c 中的调试 stderr 输出（编译时定义 MQFBX_TRACE 可重新开启）。
- fbx_debug.log 末尾新增 edge_state_explicit/derived、author_normal_meshes 字段。
- 已知限制不变：原始 mask 读取仅支持 FBX 7.0–7.4 未压缩 int32 ByPolygon Direct；7.5/压缩/ASCII 走岛屿回退。
- 审计报告：D:\Mizuho\audit\import_audit.md；证据：roundtrip_evidence.md。

【安装】
将 ImportFBX.dll 复制到：
  %APPDATA%\tetraface\Metasequoia4_x64\Plugins\Import\
私有 UV 的保存恢复还需 SmoothingGroupIO.dll 到 Plugins\Station\。
安装或替换 DLL 前请关闭水杉。

【功能】
- 对象名、空节点和父子 depth 层级；
- 节点保留局部 TRS、枢轴和父子关系，作为水杉的局部轴编辑信息；
- 普通节点使用 node_to_parent，根级节点使用 node_to_world；
- 当前网格原始顶点直接保存 geometry_to_world 的最终世界位置，不再乘 MQ GlobalMatrix；
- geometry_to_world 只烘焙当前网格，不影响子节点；
- ufbx 几何变换、旋转枢轴和特殊缩放继承使用辅助节点策略处理；
- 全部 UV 集、主 UV 名、免费版私有 UV 保留层；
- diffuse/alpha/bump 贴图路径及 UV 绑定；
- 原始 ByPolygon mask 由独立 RawSmoothingReader 在 ufbx 布尔化前读取；
- ByEdge 与原始 mask 独立恢复；
- 有原始 mask 时不因作者法线差异生成额外硬边；
- 作者法线通过 geometry_to_world 的逆转置矩阵恢复；
- 只有缺少原始 mask 和 ByEdge 时才从法线推断边；
- 布尔 face smoothing 仅作近似岛屿回退，超 32 组有警告。

【局部轴与网格变换】
水杉的局部 TRS / GetGlobalMatrix() 描述局部坐标轴、轴心及其父子关系，
不是 Blender / 3ds Max 那种渲染时自动作用于网格的场景节点矩阵。
水杉默认直接绘制原始顶点；局部命令的“形状変形”决定操作局部轴时是否同时修改顶点。
因此本版本把网格最终世界位置写入顶点，同时单独保留局部轴信息。
不要再次用 GetGlobalMatrix() 乘已经世界化的顶点，否则会产生重复变换。

仅调用 SetTranslation() 等接口不等同于执行水杉局部命令，也不保证子网格自动跟随。
局部命令、“子に適用”及后续编辑的数据传播需另行验证。

【数据边界】
当前保证自有 FBX 7.0–7.4 未压缩 int32 ByPolygon Direct 数组。
压缩、ASCII、IndexToDirect 尚未宣称完整支持；不将 ufbx 归一化后的 BLOB 当原始 mask。
默认不启用 retained DOM，避免整个 FBX DOM 的额外内存占用。

【范围】
不包含骨骼、蒙皮、Morph、动画、相机、灯光或完整 PBR 导入。
Mirror/Lathe/Patch 等后续编辑的数据传播另行验证。

【v1.9.3 变换验证】
UCtank.fbx：116 节点，116 局部矩阵，149426 次原始世界顶点检查，
214 次网格包围盒中心检查，297041 个法线检查；744660 项断言 failures=0。
UCtank_remodel.fbx：125 节点，125 局部矩阵，167906 次原始世界顶点检查，
232 个网格包围盒中心检查，341782 个法线检查；852712 项断言 failures=0。
水杉原生 DLL 导入 UCtank：116 节点、74713 个原始世界顶点、107 个网格中心 failures=0。
六个主要轮子的中心均与 FBX 世界坐标一致；1600×900 实机视口确认前中后三对轮子位于车底两侧，
未再集中到原点。轮子轴心和缩放 0.001 的局部轴信息同时保留。

【源码】
ImportFBX.cpp + ufbx.c / ufbx.h + build.bat。
tests\build_and_run.bat 可运行局部轴矩阵、原始世界顶点、网格中心、法线及局部轴链回归。
按本机修改 SDK 与编译器路径后运行。

Metasequoia 及其 SDK 版权归 tetraface Inc. 所有；ufbx 版权归 bqqbarbhg 所有（MIT）。
