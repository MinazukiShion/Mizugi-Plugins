ImportOBJ — 水杉(Metasequoia 4)OBJ 导入插件 v1.1
================================================

【安装】
将 ImportOBJ.dll 复制到：
  %APPDATA%\tetraface\Metasequoia4_x64\Plugins\Import\
如需继续编辑 SG，请同时安装 SmoothingGroup 与 SmoothingGroupIO。

【标准 OBJ】
- 多对象、正负索引、BOM、行内注释；
- v、v/vt、v//vn、v/vt/vn；
- 单/双分量 vt；
- o/g 分组；g 变化会拆分为独立水杉对象；
- 数字 s 1…32 保留原组号，非数字标签动态分配；
- 显式 vn 在默认法线生成后恢复，不额外取反。

【私有往返扩展】
# mq_sg_mask 0x... 保存原始 32 位面 mask。
# mq_edge_sharp 0 2 ... 使用旧版水杉原始面边编号。
普通 OBJ 阅读器会忽略这些注释。

【防呆】
- 缺失 UV/法线字段不等于合法负索引 -1；
- 无效面后 pending 元数据立即清除；
- 非法硬边 token 或越界边号使整条记录作废；
- 超过 32 组和无效输入写入 D:\Mizuho\obj_import.log。

【范围】
当前不导入 MTL、材质、贴图、自由曲线或参数曲面。
标准 OBJ s 无法完整表达任意重叠 Max SG，原始 mask 依赖私有注释保真。

【验证】
8 对象回归夹具实机通过，覆盖普通面、负索引 UV、显式法线、SG7、原始高位 mask、旧边编号、pending 清理和非法记录。

【源码】
ImportOBJ.cpp + build_obj.bat。
按本机修改 SDK 与编译器路径后运行。

Metasequoia 及其 SDK 版权归 tetraface Inc. 所有。
