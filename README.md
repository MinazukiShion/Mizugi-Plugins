# Mizugi-Plugins

水杉（Metasequoia 4）增强插件与本地化项目。

## SmoothingGroup v3.6 + SmoothingGroupIO v1.2

提供 3ds Max 风格的 32 组编辑，同时保留显式锐边：

- 组号归入/移出、所属组高亮、工具内面选择、按组选择和上色；
- 自动分组与选区分组，组号冲突处理和溢出提示；
- 显式边状态优先于 SG；支持清除覆盖并恢复 SG；
- 自带法线、SG、组合、显式边预览；
- OBJ 的“自带法线”直接读取 `MQObjNormal` 当前逐角值，不再用角度算法代替；
- OBJ 保留对象名、主 UV、原始 SG 掩码和旧版水杉边编号；
- 新文件由 SmoothingGroupIO（E2）独占写入，旧主插件 E1 元数据仍可读取；
- SG、显式边、主 UV 名与私有 UV 通过 MQX 持久化。

## ImportOBJ v1.1

支持标准 OBJ 与 SmoothingGroup 私有往返扩展：

- 多对象、正负索引、行内注释、BOM、单/双分量 UV；
- `v`、`v/vt`、`v//vn`、`v/vt/vn`；
- 数字 `s 1…32` 保留原组号，非数字标签动态分配；
- `# mq_sg_mask` 保存原始 32 位 SG 掩码；
- `# mq_edge_sharp` 按旧版水杉面边编号保存显式硬边；
- 无效面不会把 pending 元数据泄漏到下一面；非法硬边记录整组作废；
- 超过 32 组、非法面与非法元数据有日志统计。

普通 OBJ 阅读器会忽略自定义注释。MTL/材质导入仍不包含。

## ImportFBX v1.9.3

基于 [ufbx](https://github.com/ufbx/ufbx)（MIT）的静态 FBX 导入器：

- 保留对象名、空节点和父子 depth 层级；
- 当前网格顶点和作者法线直接烘焙 `geometry_to_world`，局部 TRS、枢轴与父子关系单独保留为水杉局部轴；
- 不再把水杉 `GetGlobalMatrix()` 当成渲染节点矩阵重复变换世界顶点，修复轮子等网格集中到原点的问题；
- 导入全部 UV 集，保存主 UV 名与免费版私有 UV；
- 支持 diffuse/alpha/bump 贴图路径及 UV 绑定；
- 原始 ByPolygon mask 在 ufbx 布尔化前由独立 RawSmoothingReader 读取；
- ByEdge 与原始 mask 分开恢复，不因作者法线差异覆盖原始 SG；
- 作者法线通过世界矩阵的逆转置恢复；只有缺少原始 SG/ByEdge 时才从法线推断边；
- 布尔 face smoothing 只能近似重建岛屿，并有超 32 组警告。

当前原始 mask 读取保证自有 FBX 7.0–7.4 未压缩 int32 Direct 数组；压缩、ASCII 和 IndexToDirect 尚未宣称完整支持。水杉局部命令的父子形状联动不等同于程序设置局部轴，仍需单独验证。

## ExportFBXNative v2.7

不依赖 FBX SDK 的 FBX 7.4 二进制导出器，提供三个原生导出条目：

- **FBX 通用 / Blender 可编辑**：ByEdge 首层、原始 ByPolygon 第二层；有平滑数据时不写固定法线；
- **FBX Max 平滑组**：仅写 ByPolygon 原始面组，不写固定法线或独立 ByEdge；
- **FBX 锁定外观**：不写平滑层，仅以 `ByPolygonVertex + IndexToDirect` 写当前逐角法线。

其他能力：

- 对象名、层级、局部 TRS、空节点、面材质和多 UV；
- 水杉世界顶点通过 `GetGlobalInverseMatrix()` 转为 FBX 节点局部坐标，世界法线通过全局矩阵转置转换，避免重复变换；
- 显式折痕优先于 SG；无显式覆盖时由 SG 推导有效边；
- 水杉一单位按一米处理，FBX `UnitScaleFactor=100`；
- diffuse/alpha/bump 外部贴图引用和 UV 绑定；
- Patch/Mirror/Lathe 临时冻结的既有能力；复杂拓扑的数据传播仍需单独检查。

已通过三种预设的水杉重开、Blender 4.2.3/5.3 的既有几何与法线测试、双 UV/贴图和 MQX crease 持久化测试。v2.7 与 ImportFBX v1.9.3 的 UCtank 原生往返中，三种预设各检查 74713 个顶点，六轮中心一致，Locked 检查 297041 个法线，零失败。Max 实机尚未验证。

## MizugiUV v0.5.0

提供原生选项面板中的 UV 工作台、独立 UV 画布小窗和原生选择动线：

- 选择/撤销/排除、接合面、带状、连续边、扩展、路径、现物指定与刷选；
- 手动补充种子面、候选面确认、平面分析、等比投影、移动、缩放和旋转；
- 六分区盒式投影与带轴向接缝的圆柱投影，保持长宽比；
- 按 UV 连续性划分孤岛、扩展完整孤岛、选择 UV 缝边/边界；
- MaxRects 完整孤岛排布，保持相对缩放，可选 90° 旋转与千分比间距；
- 缺失、越界、零面积、翻面及孤岛包围盒重叠检查与问题面回选；
- UV 离屏位图缓存、3D 高亮缓存、批量选择事件合并；
- 顶点—面与边—面邻接索引，避免接合与带状选择反复扫描全部面；
- 原生选择 250ms 合并同步，最后一次通知到期后仍会补同步；
- 普通选择复用原生高亮；仅为排除/候选提供额外深度高亮，隐藏对象不绘制高亮；
- 普通点击仅测试面，刷选复用当前视角下的屏幕坐标缓存，状态栏使用增量计数。

包围盒重叠是保守筛查，不等同于精确多边形重叠。当前版本不包含 LSCM/ABF 或 Relax 曲面展开。

## SafeMove v1.0

防止原生移动中的近距离顶点误合并：

- 只拦截左键拖动中的右键与空格组合手势；
- 普通右键视角旋转和普通空格不受影响；
- 不偏移坐标，不改变已有拓扑；
- 通过“面板 → 安全移动（防止误粘连）”启用或停用。

## BetterSelection v1.3

提供面向对象层级的批量选择：

- **选择层级对象**：以全部已选对象为根；无已选对象时使用当前对象，选择全部后代，包含隐藏和锁定对象；
- **选择层级全部面**：使用相同的根对象规则，包含隐藏对象，跳过锁定对象，但继续处理其未锁定后代；
- 普通点击替换选择，Shift＋点击追加；多根与重叠层级按对象去重；
- 选择操作不修改网格、对象列表或撤销历史；对象及层级复制使用水杉原生 Clone；
- v1.3 移除与原生 Clone 重合的复制功能，仅保留两项层级选择；实机回归 10 项检查零失败。

## 简体中文语言包

见 `ChineseLanguagePack/README.txt`。

## dist/

- `SmoothingGroup_v3.6.zip`
- `ImportOBJ_v1.1.zip`
- `ImportFBX_v1.9.3.zip`
- `ExportFBXNative_v2.7.zip`
- `MizugiUV_v0.5.0.zip`
- `SafeMove_v1.0.zip`
- `BetterSelection_v1.3.zip`
- 其余 zip 为历史版本。

---

Metasequoia 及其 SDK 版权归 tetraface Inc. 所有；ufbx 版权归 bqqbarbhg 所有（MIT）。
本仓库为独立扩展与翻译作品。
