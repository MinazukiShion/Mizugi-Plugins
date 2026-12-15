ExportFBXNative — 水杉(Metasequoia 4)FBX 导出插件 v2.6
==========================================================

不依赖 FBX SDK 的 FBX 7.4 二进制导出器。

【安装】
将 ExportFBXNative.dll 复制到：
  %APPDATA%\tetraface\Metasequoia4_x64\Plugins\Export\
私有 UV 的保存恢复还需 SmoothingGroupIO.dll 到 Plugins\Station\。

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
- 显式折痕优先于 SG；原始 SG 与有效 ByEdge 分开保存；
- 水杉一单位按一米处理，UnitScaleFactor=100，顶点和平移不乘 100；
- diffuse/alpha/bump 外部贴图引用和 UV 绑定；
- Patch/Mirror/Lathe 使用既有临时 Freeze 路径，复杂拓扑另行检查。

【验证】
三种预设的 FBX 7400 结构和水杉重开通过。
Blender 4.2.3/5.3 的世界尺寸、锐边、UV、法线方向通过；Locked 自定义法线通过。
双 UV、主 UV 名、贴图与 Base Color 在 MQO 保存重开后一致。
Max 尚未实机验证；不把结构检查当作 Max 通过。

【范围】
不包含贴图嵌入、骨骼、蒙皮、Morph、动画、相机或灯光。

【源码】
ExportFBXNative.cpp + build_x64_release.bat + validate_fbx.py。
按本机修改 SDK 与编译器路径后构建。

Metasequoia 及其 SDK 版权归 tetraface Inc. 所有。
