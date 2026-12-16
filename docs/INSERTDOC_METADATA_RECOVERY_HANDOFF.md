# 交接：InsertDocument（文件→导入到现有文档）元数据丢失与恢复

状态：**未完成**。本文件供新会话从最小复现直接接手；当前仓库停在提交 `8b1fb3b`，所有实验改动已回退，插件已重装为干净版本。

## 1. 现象

`InsertDocument`（把 FBX 导入到已打开的文档，而不是“打开文件”）时，MQ 合并会丢掉**导入过程中创建的 userdata**：

- 直接打开（Open）正常；MQX 保存/重开正常（SGIO 恢复）；只有 merge 路径异常。
- M3（`audit/max_ref/max_M3_custom.fbx`，3 对象，3 UV 层）经 `InsertDocument` 后：
  - object UID `author_normals` / `sgmask_fallback` / `uvmeta` / `primaryuv` → `FindObjectUserData` 全部 **0**；
  - `edge_state` 对象 UID 在导入前已存在（如 65537），导入后 UID 仍在，但写入的标记 **`marked=0`**；
  - face UID `sgmask`（导入前已存在，如 458756）与私有 UV face 数据存在；`uv_layers=3`，导出仍有 `UV_sets=3`。
- 5Cockpit2（98 对象：19 作者法线 + 78 有 mask + 9 无 mask）：经 `InsertDocument` 后 author 标记同样全丢。

## 2. 已确认的关键事实

1. **导入期间新建的 UID 全部被 merge 丢掉**——object 和 face 都一样。
   - 动态 face 备份方案 `fbxmeta_key` + `fbxmeta:<token>` 写成功（`meta backups written: tokens=3`），merge 后 `FindFaceUserData("fbxmeta_key")==0`，SGIO 里 `RecoverMeta keyUid=0`。
2. **导入前已存在的 UID 能存活**：
   - `edge_state` UID 与 `sgmask` face UID 导入前已存在 → merge 后 UID 仍在。
   - 写入**已有 face UID** 的数据能存活（`sgmask` masks、`uvset:` 私有 UV 数据）。
   - **预创建 object UID 不能保住导入时写入的数据**：host 先 `CreateObjectUserData("author_normals")` 再导入，merge 后 UID 存在但 `marked=0`。
3. **固定名 `fbxmeta` face UID 的可行性已单独验证**（延时导入，让 SG/SGIO 先绘制/预创建）：
   ```
   BEFORE fbxmeta=524352 sgmask=458756 draws=3
   AFTER  imp=1 objects=3 fbxmeta=524352
   ```
   说明“导入前预创建固定 face UID → merge 后仍存活”成立。
4. **作者法线已由 SG v3.19 恢复**（不依赖 UID）：
   - N-only 且有 FIX → 作者；
   - 有 mask、有 FIX 且 FIX 与 SG 预览不匹配（>1% 角 >2°）→ 作者；
   - 实测 M3 `recovered:3`、5Cockpit2 `recovered:19`。
5. `uvmeta` 丢失后 M3 仍导出 `UV_sets=3` → UV 数值大体保留；丢的是 UV 名称/主 UV 名、`sgmask_fallback`、显式 `edge_state`。

## 3. 试过但未跑通的完整链路（已回退）

- SG `EnsureUserData` 预创建 `fbxmeta`（64 B/面）。
- ImportFBX 在 `ImportFile` 末尾 `WriteMetaBackups`：face0 写 64B header（magic/flags/count/maxCorners/primaryLen/dataLen），faces 1.. 存 UTF-8 压缩的 UV 名称 + 主 UV 名；`edge_state`/`sgmask_fallback` 以 header flags 表示。
- SGIO `OnUpdateObjectList`/`OnDraw`/`OnSaveDocument` 中 `RecoverMeta` 读回并重建 object UID。
- 结果：延时 host 只打印了 `BEFORE/AFTER`，没有 `RECOVERED/DONE`，也没有导出；怀疑 SGIO 构建/安装产物不一致或恢复函数读取异常；未定位到行即回退。

## 4. 新会话建议的最小事复现顺序

1. 保持仓库干净，先只做**延时导入 host**（见下）确认 `fbxmeta` 预创建/存活（已通）。
2. **只做 `primaryuv` 一项**：ImportFBX 写、SGIO 读；每步在 ImportFBX/SGIO 打 `FBXLog`/`SGIOLog`；确认 host 能读到 `primary` 非空；再扩到 `uvmeta`；最后加 `edge_state`/`sgmask_fallback` flags。
3. 每一步都**核对安装产物**：
   - SGIO 构建输出在 `D:\Mizuho\sg_plugin\SmoothingGroupIO.dll`，需复制到 `%APPDATA%\tetraface\Metasequoia4_x64\Plugins\Station\SmoothingGroupIO.dll`，并确认时间戳/大小/日志字符串；
   - SG 构建同样从 repo 复制到 `D:\Mizuho\sg_plugin\SmoothingGroup.cpp` 后编译，再复制到 `Plugins\Command\SmoothingGroup.dll`；
   - ImportFBX 输出 `Mizugi-Plugins\ImportFBX\ImportFBX.dll` → `Plugins\Import\ImportFBX.dll`。
4. 若 worker 线程里导出/读取导致卡死，改成主线程分帧状态机（不要用 `Sleep`/worker 直接操作 doc）。
5. 验收：
   - InsertDocument 后 `uvmeta count=3`、`primary` 非空、导出 `UV_sets=3`；
   - `edge_state`/`sgmask_fallback` 恢复；
   - 5Cockpit2 经 InsertDocument 后 `author=19`（SG v3.19 已可）、`meta/primary` 恢复、无崩溃；
   - SGIO 日志出现 `meta recovered from fbxmeta: objects=N`。

### 延时导入 host 的核心（参考）

```cpp
static int g_draws=0;
void OnDraw(MQDocument doc, MQScene, int, int) override {
    if (g_done || !doc || doc->GetObjectCount()!=1) return;
    MQObject host=doc->GetObject(0);
    if (!host || host->GetName()!="FBX_ROUNDTRIP_PLANE_HOST") return;
    if (++g_draws < 3) return;      // 让 SG/SGIO 先绘制并预创建 fbxmeta
    g_done=true;
    SetEnvironmentVariableA("FBX_OPTIONS_SILENT","1");
    int before = doc->FindFaceUserData(0x53473031,0x7C49A2E1,"fbxmeta");
    doc->RemoveObject(host);
    MQBasePlugin::OPEN_DOCUMENT_OPTION io;
    io.ImportProductID=0x46425849; io.ImportPluginID=0x4A3C1187; io.ImportIndex=0;
    io.MergeMode=MQBasePlugin::OPEN_DOCUMENT_OPTION::FORCE_MERGE;
    bool imp = GetPluginClass()->InsertDocument(doc, L"D:\\Mizuho\\audit\\max_ref\\max_M3_custom.fbx", io);
    int after = doc->FindFaceUserData(0x53473031,0x7C49A2E1,"fbxmeta");
    // 日志 BEFORE/AFTER ← 已验证 524352→524352
}
```

- host 触发文件：`D:\Mizuho\transform_probe\roundtrip_plane_host.mqo`（对象名 `FBX_ROUNDTRIP_PLANE_HOST`）。
- 参考现有编译脚本：`transform_probe\build_roundtrip_plane.bat` / `build_roundtrip_v270.bat`。
- 探针做完后从 `Plugins\Station` 删除，避免残留。

## 5. 关键文件与坐标

- `ImportFBX\ImportFBX.cpp`：`WritePrivateUV`（~L433-464，uvmeta）、主 UV 名（~L566-571）、`edge_state`（~L766）、`sgmask_fallback`（~L896）、`author_normals`（~L885）；UID 初始化 ~L960-977；`ImportFile` 末尾 ~L1010+。
- `SmoothingGroup\SmoothingGroupIO.cpp`：`PrivateUVInfo`、`SavePrimaryUV`/`SavePrivateUV`/`RestorePrivateUV`、`OnSaveDocument`、`OnInsertDocument`、`Restore`；`OnUpdateObjectList`/`OnDraw` 可加恢复。
- `SmoothingGroup\SmoothingGroup.cpp`：`EnsureUserData`（可预创建 `fbxmeta`）、`RecoverAuthorMarkers`（v3.19，已工作）、`OnUpdateObjectList`/`OnDraw`。
- 常量：product `0x53473031`、plugin `0x7C49A2E1`；UID 名 `author_normals`/`sgmask_fallback`/`edge_state`/`uvmeta`/`primaryuv`/`sgmask`。
- 测试文件：
  - `D:\Mizuho\audit\max_ref\max_M3_custom.fbx`（3 对象、3 UV 层、N-only 作者法线）
  - `C:\Users\LENOVO\Downloads\5Cockpit2.fbx`（98 对象混合）
  - `D:\星空战车道\轮子另一种2.fbx`（mask 对象，auto-adopt）
  - MQX 验证：`UCtankSmooth.fbx` 保存→重开（已通过）
- 已安装版本（干净）：ExportFBXNative **v2.15**、ImportFBX **v1.9.9**、SmoothingGroup **v3.19**、SmoothingGroupIO **v1.6**。
- 提交：`8b1fb3b`（SG v3.19 author 恢复）、`ab47d15`（旋转策略）、`9b1a9ba`（Face 0/1、权重、auto-adopt、大小实测）、`755d1f5`（官方风格选项）、`2dd645a`、`7979df6`、`65ed8ba` 等。

## 6. 其它相关待办（非本子任务）

- Weight Angle/Area 功能验证未通过（探针导出 uniform/area 0° 差异；默认 Uniform 正常）。
- 命名自定义预设按官方做法未提供；如需可做独立管理器。
- Max SG 开法线外观已核对；M3/法线往返 0.0000°；Face 0/1 Blender 13/13 通过。
