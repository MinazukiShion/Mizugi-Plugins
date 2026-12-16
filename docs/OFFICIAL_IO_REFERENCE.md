# 官方 Metasequoia FBX / OBJ 导入导出界面参考

来源：官方帮助 `C:\Program Files\tetraface\Metasequoia4\Help\English\html\import.htm` 与截图：
`...\Help\English\html\image\import_fbx.png`、`import_obj.png`、`export_fbx.png`、`export_obj.png`（另见 Japanese 版）。FBX 插件的标签在 `Plugins\Import\ImportFBX.resource.xml`、`Plugins\Export\ExportFBX.resource.xml`。

## 官方 FBX 导入（ImportFBX.dll）
- 单个 **Options** 组；每行一个下拉（Enable/Disable）：
  - Write embedded texture files
  - Load Normal
  - Remove unused nodes
  - Apply bind poses
- **Restore to default** 按钮 + **OK**（无 Cancel）。
- 没有用户命名预设、没有保存/删除预设。

## 官方 FBX 导出（ExportFBX.dll）
- 左 **Size** 组（Multiply / Digit）；右 **FBX options** 组：
  - Visible only、Triangulate（复选）
  - Format、Version、Bone、Output pose、Output smoothing groups、Morph、Normal vector morph、glTF shader conversion（下拉）
  - 版本提示文字
- **Restore to default** + **OK**。
- 同样没有命名预设。

## 官方 OBJ 导入（内置）
- 左 **Size** 组（Size / Multiply / Digit / Move to center）与 **Axis** 组：
  - **Axis 下拉（Default）** + Swap XY/YZ/ZX、Invert X/Y/Z、Flip right and left、Invert faces
- 右 **OBJ options** 组（复选）：Invert V of mapping、Join closed vertices、Use groups、Import vertex colors、Import vertex normals、utf-8 encoding
- **Restore to default** + **OK** + **Help**。
- “预设”体现在 **Axis 下拉的内置预设**（如 Default），不是用户命名预设。

## 官方 OBJ 导出（内置）
- **Size** / **Axis** 组（同 OBJ 导入的 Axis 预设 + 换轴/翻转/反转面）
- **OBJ options** 组：Visible objects only、Grouping、Normal vector、UV mapping、Invert V、Material library (.mtl)、Mapping filename、Freeze patches、Triangulate、Return code（下拉）
- **Restore to default** + **OK** + **Cancel** + **Help**。

## 结论（本插件对齐方式）
1. “预设”= **内置目标/模式下拉**，选项= 开关/下拉，另有 **恢复默认**；官方并无“保存为命名预设/删除预设”的管理器。
2. 因此 ExportFBXNative v2.14 / ImportFBX v1.9.9 采用：
   - 导出：内置目标预设下拉（通用/全通道、Max 平滑组、锁定外观、Blender 可编辑）+ 4 个开关 + **恢复默认** + 确定/取消；
   - 导入：4 个开关 + **恢复默认** + 确定/取消。
3. 说明：MQDialog 自动布局在叠加“保存预设/名称输入/删除”行时会截断底部控件；对齐官方后界面更简单，同时避开了该问题。若将来一定要用户命名预设，建议独立“预设管理器”窗口，而不是塞进当前选项框。