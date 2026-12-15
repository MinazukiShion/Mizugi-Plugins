SmoothingGroup — 水杉(Metasequoia 4)平滑组插件 v3.6
=====================================================

【安装】
将 SmoothingGroup.dll 复制到：
  %APPDATA%\tetraface\Metasequoia4_x64\Plugins\Command\
将 SmoothingGroupIO.dll v1.3 复制到：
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
