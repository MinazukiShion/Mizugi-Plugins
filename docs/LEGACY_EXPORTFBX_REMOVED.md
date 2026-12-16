# 删除旧“FBX 导出 via Blender”（2026-12-16）

旧插件：`ExportFBX.dll`，名称 `FBX Export (via Blender) v1.0`
（源码 `D:\Mizuho\fbx_plugin\ExportFBX.cpp`）。

## 它是什么

水杉文档 → 临时 OBJ（**只有顶点 + 面法线**，无 UV、无材质、无平滑组，flat）→ 调用本机 `Blender` headless (`import_scene.obj` → `export_scene.fbx`) → FBX。
安装在：`%APPDATA%\tetraface\Metasequoia4_x64\Plugins\Export\ExportFBX.dll`。

## 删除原因

- 已被 **ExportFBXNative**（原生 FBX 7.4 写出，直接、不依赖 Blender）替代；
- 有损：无 UV / 材质 / 平滑组，只有 flat 面法线；
- 依赖本机 Blender 安装，每次导出起外部进程（最长 120s）；
- 两个插件同时存在时导出类型下拉会出现两个 FBX 条目。

## 已做

- 移除 AppData 安装的旧 `ExportFBX.dll`（AppData `Plugins\Export` 现在只有 `ExportFBXNative.dll`）；
- 移除 `D:\Mizuho\fbx_plugin\ExportFBX.*`（源码/二进制 scratch）；
- 备份源码与 DLL：`D:\Mizuho\backups\legacy_fbx_via_blender_20261216\`（含 README）。
- **未动** `C:\Program Files\tetraface\Metasequoia4\Plugins\Export\ExportFBX.dll`：那是水杉自带的原生 FBX 导出器（带 `ExportFBX.resource.xml` 日文 FBX 选项），不是旧 bridge。

## 注意

ExportFBXNative v2.10 目前在真实 Max 2023 上仍无法导入（见 `docs/MAX_2023_FINDINGS.md`）；旧 Blender bridge 也不是 Max 的可用替代（flat、无 UV/材质/组）。删掉它不会损失 Max 往返能力。
