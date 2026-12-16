ExportFBXNative — 水杉(Metasequoia 4)FBX 导出插件 v2.15
==========================================================

不依赖 FBX SDK 的 FBX 7.4 二进制导出器。

【v2.16 变更（2026-12-16）— 官方导入器兼容：数组压缩改用 zlib（随附 zlib1.dll）】
- 现象：我们导出的 FBX（Creator ExportFBXNative v2.15，如 1test4.fbx）用**官方**“FBX 导入”打开报 `'Bad DEFLATE data'`；用我们的 ImportFBX（ufbx 0.23.1）/Blender 可正常导入。
- 根因：官方 ImportFBX 是 `FBX Import (ufbx) v1.0`（旧版 ufbx）；旧 ufbx 的 DEFLATE 解码器会拒绝部分 miniz 生成的 zlib 流（ufbx v0.21+ 才修复/libdeflate 兼容）。文件本身合法（Python zlib/新 ufbx/Blender 均可解压）。
- 修复：导出器数组压缩优先使用**标准 zlib**（`compress2`，随附 `zlib1.dll` 放在插件同目录；加载失败才回退 miniz）；导出日志 `zlib_arrays=N`。
- 验证：轮子三预设往返 DONE failures=0，`zlib_arrays=30/24`；1test3→1test4 的 zlib 重压版本 `D:\Mizuhoudit	mp\zltest4_zl.fbx` 可由新 ufbx/Blender 导入，请用**官方导入器**再试确认（本机自动化无法稳定选中官方入口）。
- 备注：官方旧导入器仍不识别部分旧文件；遇到 `Bad DEFLATE data` 时也可改用我们的 “FBX Import (ufbx) v1.9.9” 入口（能正常导入 1test4：96 对象/94 mesh）。

【v2.15 变更（2026-12-16）— Face 0/1 自动编码（flat 面）】
- 对“只有 0/1 mask、且没有显式边覆盖”的对象，自动只写 **ByPolygon 0/1**（去掉冗余的 ByEdge）：Max 读 0=flat/1=组1；Blender 读 `sharp_face`（flat 面不再被编码成“所有边硬”）；MQ 原始 mask 仍是 0/1，可往返。
- 多组/显式边对象不变；Blender 可编辑预设里这些对象从 ByEdge-first 变为 ByPolygon-first（flat 面零锐边）。
- 实测 5Cockpit2：78 个 mask 对象中 13 个命中 Face 0/1，universal ByEdge 网格 78→65、大小 7,642,204→7,635,692 B；MaxSG/锁定不变；UCtank（N-only）0 个；轮子无命中。
- 说明：ByPolygon 0/1 的 Blender 逐面 flat/smooth 实测未单列（待 Blender 探针复核）。

【v2.14 变更（2026-12-16）— 单一 FBX 类型 + 目标预设下拉】
- 文件类型只保留一个 **FBX**；导出对话框用 **目标预设** 下拉选择：通用/全通道（外观优先）、Max 平滑组、锁定外观、Blender 可编辑，再微调 Normals/ByEdge/ByPolygon/ByEdge 第一层。
- 自动化：`FBX_OPTIONS_SILENT=1` 跳过对话框；旧脚本按下标传 0/1/2/3 时用 `FBX_OPTIONS_TARGET=0..3` 指定目标（宿主/回归已改为设置该环境变量）。
- 验证：轮子三预设往返 `DONE failures=0`；日志 `Preset: 0/1/2` 正确（ByPolygon-first / maxsg / locked）；Max/Blender 行为同 v2.13。
- **对齐官方做法**：参考官方 FBX/OBJ 导入导出——预设是**内置目标下拉**（不是用户命名保存/删除）；选项开关 + **恢复默认** + 确定/取消；官方没有命名预设管理器。因此撤掉了会截断对话框的“保存/删除预设”行，改为内置预设 + 恢复默认。
- 导入侧同 v1.9.9（同样的官方风格：选项 + 恢复默认）。
- 注意：`FBX_OPTIONS_SILENT`/`FBX_OPTIONS_TARGET` 现在用 Win32 进程环境读取（`GetEnvironmentVariableA`），宿主用 `SetEnvironmentVariableA` 设置。

【v2.13 变更（2026-12-16）— 导出选项对话框】
- 导出时弹出 **FBX 导出选项**：目标预设下拉（通用/全通道、Max 平滑组、锁定外观、Blender 可编辑）+ 微调开关（写 Normals / 写 ByEdge / 写 ByPolygon / ByEdge 放第一层）；切换目标预设会自动填对应默认开关，可继续改。确定/取消。
- 选择会记住（`%APPDATA%\tetraface\Metasequoia4_x64\fbx_export.ini`），下次打开预填；不同文件类型条目使用各自默认，切回对应目标时恢复上次微调。
- 自动化/回归：设置环境变量 `FBX_OPTIONS_SILENT=1` 跳过对话框，直接用文件类型对应的预设（我们的 roundtrip host / 测试脚本使用）。
- 实测：对话框在 MQ 4.9.1 中正常显示（467×267，按钮/开关可见）；静默模式下轮子三预设往返 `DONE failures=0`；Max/Blender 行为与 v2.12 相同。
- 尚未做：导入选项对话框（下一步）、按目标保存多套自定义预设、导入侧选项。

【v2.12 变更（2026-12-16）— 预设按“第一层”语义重构】
- 四个导出条目（`EnumFileType`）：
  1. **FBX 通用 / 全通道（外观优先，默认）**：Normals + **ByPolygon 第一** + ByEdge 第二 + Edges。Max SG 开→组（逐面 mask 一致）；Max SG 关→Normals；Blender Custom on→Normals；Blender 关→ByPolygon 0/非0（无锐边编辑）。**不要给 Max SG 开用旧版“通用（ByEdge 第一）”**。
  2. **FBX Max 平滑组**：Normals + **ByPolygon 第一**（无 ByEdge/Edges）。Max SG 开→组；SG 关→Normals（不再是无 Normals 的回退）。
  3. **FBX 锁定外观**：仅 Normals。
  4. **FBX Blender 可编辑**：**ByEdge 第一** + ByPolygon 第二、无 Normals（旧的“通用/Blender 可编辑”行为）。Blender 关 Custom Normals 时可编辑锐边；Max SG 开读到 ByEdge、拿不到组，**勿用于 Max**。
- 原因：实测 **Max 2023 只按第一个 Smoothing 层取组**，Blender 也读第一层但需要 ByEdge 第一才能编辑锐边——二者相反；因此默认全通道改为 **ByPolygon 第一 + Normals**（外观优先），锐边编辑单独用 Blender 可编辑。
- 实测（Max 2023.3）：通用/Max/锁定导入成功，Max SG 开组 = mask 逐面一致（obj119 0x2695/1x263/2x99/4x64/8x31 等）；Blender：通用 custom normals 生效；Blender 可编辑单对象 sharp=4417（ByEdge 第一）。
- 轮子三预设往返仍 DONE failures=0；validator PASS；v2.11 的 Max 兼容修复（footer / Smoothing Version 102 / FileId+CreationTime 配对）保留。

【v2.11 变更（2026-12-16）— 真实 3ds Max 2023 兼容】
- 修复 Max 2023 导入时**静默失败/崩溃**（importFile 返回 false、0 对象、无错误提示）的三个根因（由 FBX 二进制对照定位）：
  1. **footer padding 位置**：padding 必须在 `f1` magic 之后，不能放在 top-level null 与 `f1` 之间（Blender/ufbx 容忍，Max FBX SDK 拒绝）。
  2. **LayerElementSmoothing Version 必须是 102**；101 会让 Max 崩溃（EXCEPTION_ACCESS_VIOLATION）。
  3. **FileId 与 CreationTime 必须成对一致**；改用已验证可被 Max 接受的固定对（Blender 5.3 FBX 的 FileId + `1970-01-01 10:00:00:000`）。这两个字段只是元数据，不影响几何/层。
- 实测（Max 2023.3）：三个预设 **全部导入成功**（3 对象、面数 3152/480/9792）。
- 重要发现：Max 2023 只按**第一个** Smoothing 层取组：
  - `FBX Max 平滑组`（仅 ByPolygon）→ Max SG 开：组与 mask **完全一致**（含重叠 5/6/9/14）；SG 关：全 0。
  - `FBX 锁定外观`（仅 Normals）→ Max SG 开：Max 从法线反推组；SG 关：全 0。
  - `FBX 通用 / Blender 可编辑`（ByEdge 第一、ByPolygon 第二）→ Max SG 开时读到 **ByEdge 层**，组不是 mask（**不要把通用预设给 Max SG 开用**）。Blender 仍需 ByEdge 第一层。
  - 结论：Max 与 Blender 对“第一层”的要求相反，**单一全通道文件无法同时让 Max SG 开拿到组、Blender 拿到锐边**；后续选项/预设必须显式选择目标（Max 用 MaxSG，Blender 用通用/可编辑；或按层序微调）。
- Blender/ufbx/validator/轮子往返仍正常（DONE failures=0）。

【v2.10 变更（2026-12-16）】
- **FBX 数组 zlib 压缩**（encoding=1；压不小则回退 raw；内置 `third_party/miniz`，MIT 许可）。Max/Blender 都压缩数组，我们之前全 raw，是文件 4–8 倍大的主因。日志新增 `Arrays: compressed=... raw=... raw_bytes=... stored_bytes=...`。
- **UV 去重**：`UV` 只写唯一 UV，`UVIndex` 写真实索引（之前 UVIndex 是 0..N-1 恒等，UV 数组逐角 1:1；实测唯一 UV 只占 1–3%）。
- 实测：`轮子另一种2` universal 1.66MB → **0.15MB**；UCtank universal 10.28MB → **1.49MB**、maxsg/locked 11.87MB → **2.22MB**；UCtank 往返仍 0 failures；UV 逐角完全一致；Blender 5.3 导入 sharp 数不变；validator PASS。
- 语义不变（层内容/预设不变）；与 ImportFBX v1.9.5 / SmoothingGroup v3.15 配套。

【v2.9 变更（2026-12-16）】
- **共面软化（0.5°）**：由 SG mask 推导 ByEdge 时，若相邻面二面角 < 0.5°（三角化后的平面、平直面板），即使 mask=0 或不同组也写 soft；显式边（edge_state/折痕）仍优先；mask 本身不改。修复“平面切成三角面、不加平滑组时切割线全变锐边”。日志新增 `coplanar_softened_edges`。
- `validate_fbx.py`：ByEdge/mask 差异按共面/非共面分开统计，共面差异不再报冲突（输出 `Coplanar ByEdge/mask differences (softened, not a conflict): N`）；全零 mask 冲突仅按非共面边判断。
- 需配套 ImportFBX v1.9.5（同一 0.5° 规则；共面边上的 ByEdge/mask 差异不算显式覆盖）。

【v2.8 变更（2026-12-16 全量检修）】
- 模板与每个 Model 写入 RotationActive=true：Blender 4.2.3/5.3 才会按 RotationOrder=3(YXZ) 解释 Lcl Rotation；多轴局部旋转已验证（RotationActive 缺失时 Blender 按 XYZ，矩阵差 0.0514；修复后按 YXZ，差 5.8e-11）。
- Texture.UVSet 现在优先使用实际写出的 UV 层名（含 primaryuv 回退），与几何层名一致（修 F-04）。
- 导出日志新增 `LayersWritten:`（实际写出的 ByEdge/ByPolygon/Normal 网格数）；MaxSG 无法表达显式边而回退固定法线、以及 mask 全零且有 ByEdge 冲突时输出 WARN（F-02/F-03/F-06）。
- validate_fbx.py 新增检查：RotationOrder/RotationActive、Layer→LayerElement TypedIndex 引用、Texture.UVSet 与 UV 层名匹配、退化面/非流形/ByEdge-vs-mask 冲突/全零 mask 警告（F-05）。
- 已知行为（审计结论，暂未改语义）：
  - MaxSG 在只有显式边、没有 SG 数据时回退为固定法线，不保留显式边（现在会 WARN；README 旧说法不准确）。
  - 通用预设不写固定法线；作者自定义法线不保证保留（要逐角外观请用 Locked）。
  - 隐藏对象/隐藏面仍会被跳过（F-07）。
- 详细审计、未修项与回归矩阵：D:\Mizuho\audit\export_audit.md。

【安装】
将 ExportFBXNative.dll 复制到：
  %APPDATA%\tetraface\Metasequoia4_x64\Plugins\Export\
私有 UV 的保存恢复还需 SmoothingGroupIO.dll 到 Plugins\Station\。
安装或替换 DLL 前请关闭水杉。

【导出预设】
1. FBX 通用 / Blender 可编辑
   - ByEdge 首层，供 Blender Sharp Edge 使用；
   - 有原始 SG 时 ByPolygon 第二层；
   - 有平滑数据时不写固定法线，避免遮蔽后续锐边编辑。

2. FBX Max 平滑组
   - 仅写 ByPolygon / Direct 原始 32 位面 mask；
   - 不写固定法线或独立 ByEdge；
   - Max 导入时需启用 Smoothing Groups；
   - Max 实机兼容性尚未验证。

3. FBX 锁定外观
   - 不写任何 Smoothing 层；
   - 仅以 ByPolygonVertex + IndexToDirect 写当前 MQObjNormal 逐角法线；
   - Max 应关闭 Smoothing Groups 并导入显式法线；
   - Blender 应启用 Import Custom Normals；
   - 按定义不交换可编辑 SG/锐边。

【其他功能】
- 对象名、层级、局部 TRS、空节点、面材质和多 UV；
- 水杉原始顶点按世界坐标处理，导出时使用 GetGlobalInverseMatrix 转为节点局部坐标；
- 世界法线使用全局矩阵的转置转为局部方向并归一化，避免非均匀缩放下重复或错误变换；
- 显式折痕优先于 SG；原始 SG 与有效 ByEdge 分开保存；
- 水杉一单位按一米处理，UnitScaleFactor=100，坐标不额外乘 100；
- diffuse/alpha/bump 外部贴图引用和 UV 绑定；
- Patch/Mirror/Lathe 使用既有临时 Freeze 路径，复杂拓扑另行检查。

【v2.7 变换修复】
v2.6 将已经是世界坐标的 MQ 原始顶点直接写入 FBX，同时又写节点 TRS，
外部软件会再次应用节点矩阵，导致轮子等对象重复缩放、旋转和位移。
v2.7 改为：FBX 局部顶点 = MQ 世界顶点 × GetGlobalInverseMatrix。
节点局部 TRS 与父子层级继续保留，与 ImportFBX v1.9.3 的世界顶点／局部轴语义配套。

【验证】
三种预设的 FBX 7400 结构和水杉重开通过。
Blender 4.2.3/5.3 的既有世界尺寸、锐边、UV、法线方向测试通过；Locked 自定义法线通过。
双 UV、主 UV 名、贴图与 Base Color 在 MQO 保存重开后一致。

v2.7 原生 UCtank 往返（FBX → 水杉 → FBX → 水杉）：
- 通用、MaxSG、Locked 三种预设均恢复 116 个对象；
- 每种预设检查 74713 个原始世界顶点，最大误差 5.46285593e-07；
- 六个主要轮子的中心全部与原导入结果一致；
- Locked 检查 297041 个逐角法线，最大误差 8.5600654e-08；
- 总 failures=0；三个 FBX 的结构验证均 PASS，预设日志和文件哈希均不同。

Max 尚未实机验证；不把结构检查或水杉往返当作 Max 通过。

【范围】
不包含贴图嵌入、骨骼、蒙皮、Morph、动画、相机或灯光。

【源码】
ExportFBXNative.cpp + build_x64_release.bat + validate_fbx.py。
按本机修改 SDK 与编译器路径后构建。

Metasequoia 及其 SDK 版权归 tetraface Inc. 所有。
