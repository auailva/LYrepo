# 外观工坊（Appearance Studio）

面向 [Cabbird](https://github.com/CabbirdAP/Cabbird) 插件平台的《蓝色星原：旅谣》本地外观工具插件。
它把 **CarolBicsi/Cabbird** 分支里的 `AppearanceTools`（原版衣柜、角色与奇波皮肤、宿舍外观）精简成只保留四个本地外观开关的独立插件，并补上了三样实用功能：

- **外观方案（预设）**：把当前的开关、宿舍选择与本地衣柜/皮肤记录整体存成一个命名方案，一键切换；
- **方案快捷键**：前 4 个方案可绑定快捷键直接应用；
- **随机宿舍外观 / 恢复全部默认**：给已列出的角色随机挑选宿舍外观，或一键复原。

插件 ID：`ap.appearance-studio`；许可：`AGPL-3.0-only`。

## 来源与致谢

| 来源 | 作用 |
| --- | --- |
| [CabbirdAP/Cabbird](https://github.com/CabbirdAP/Cabbird) | 宿主平台、纯 C ABI v1 插件 SDK、内置辅助头（`plugin_support/feature_hotkeys.hpp` 等）、配置与名单校验规则 |
| [CarolBcsi/Cabbird](https://github.com/CarolBcsi/Cabbird) 的 `plugins/AppearanceTools` | 本插件的主体实现（`world*.cpp`、`runtime.*`、`appearance_settings.hpp` 等），其本身移植自 CabbirdAP/Kibo 与 CarolBcsi/Kibo |
| [DayDreamerDD](https://github.com/DayDreamerDD) | `AppearanceTools` 的原始署名作者之一（本地换装/皮肤/宿舍外观的行为来源）；[ElainaAP](https://github.com/DayDreamerDD/ElainaAP) 的「英雄本地换装、奇波皮肤解锁与本地换装、宿舍服装解锁」与 [This-is-an-AP-repository](https://github.com/DayDreamerDD/This-is-an-AP-repository) 的说明作为功能对照 |

原有代码中的署名与许可保持不变；本仓库新增代码同样以 AGPL-3.0-only 发布，详见 `NOTICE` 与 `LICENSE`。

## 功能

### 继承自 AppearanceTools

- **功能页**
  - 四个本地开关：主角衣柜、角色皮肤、奇波皮肤、宿舍外观；
  - 宿舍外观逐角色选择（默认 / 普通服装 / 各造型）；
  - 恢复衣柜、刷新角色、清空本地记录；
  - 本地记录文件（默认 `skins.cfg`）导出 / 导入；
  - 开关与操作的快捷键（快捷键页可改绑）。
- **说明**：以上均为本地显示，**不会写入账号的真实拥有记录**。原 AppearanceTools 中的「试用全部角色」「角色满级」「角色满临阶」「角色满定弦」及其等级/临阶/定弦设置在 1.0.2 已全部移除。

### 本插件新增

1. **方案页（Presets）**
   - 输入方案名称后点「保存当前搭配」，把当前 4 项开关与本地外观选择（衣柜、角色/奇波皮肤、宿舍选择）保存为一个方案；同名保存即更新；
   - 每个方案提供「应用 / 覆盖 / 删除」；最多 12 个方案，随 `appearance-settings-v1` 配置持久化，重载/重启后保留；
   - 应用方案分两步：先让带选择的本地功能（衣柜、角色皮肤、奇波皮肤、宿舍外观）临时关闭，再重载选择记录并按方案恢复开关；因此切换过程中界面会短暂显示「正在应用方案…」，一般持续 1–2 个游戏更新周期；
   - 应用失败（方案记录无效、功能无法关闭等）会自动回滚到应用前的设置并给出提示；应用过程中可点「取消」。
2. **方案快捷键**：按方案列表顺序，前 4 个方案对应「应用方案 1–4」四个快捷键项，默认未绑定，可在快捷键页设置；列表变化后快捷键跟随新的顺序。
3. **宿舍随机搭配**：功能页宿舍外观下方新增「随机宿舍外观」「恢复全部默认」，仅在宿舍外观已开启并列出角色时可用。

## 安装

1. 从 `dist/AppearanceStudio/` 取整个文件夹（包含 `plugin.dll`、`manifest.json`、`locales/`、`profile/`）。
2. 复制到 `Cabbird/plugins/AppearanceStudio/`（目录名可任意，主机以 `manifest.json` 的 `id` 为准）。
3. 启动游戏并进入可操作状态后，按 `Insert` 打开管理界面，在 **插件 → 已安装** 启用「Appearance Studio」，再按需打开窗口内各开关。
4. 若使用第三方插件源，在 **插件 → 第三方插件** 添加 `https://github.com/auailva/LYrepo/releases/latest/download/pluginmaster.json` 即可在线安装与更新（需先完成下方「发布到自己的 GitHub」里的标签发布）。

### 与以下插件互斥或需注意

同一角色的外观替换、本地皮肤与宿舍选择不能由多个插件同时接管。启用本插件前，请先在 **插件 → 已安装** 停用：

- `cabbird.appearance-tools`（CarolBcsi 分支的外观工具）
- `carolbicsi.appearance-suite`（CarolBcsi 分支的外观工具五合一）
- `cabbird.dorm-outfit`（宿舍外观外穿）
- `cabbird.special-dorm-outfit`（特殊外观与不透明度）
- `cabbird.model-swap`（模型替换）
- `cabbird.parts-hide`（部件显隐）

> 上游 Cabbird 的 manifest schema 目前不接受 `conflicts` 字段（那是 CarolBcsi 分支的扩展），为保证上游也能正常加载，本插件 manifest 没有写入 `conflicts`，需要手动停用上述插件。与 `wz.trial-kibo` 同时使用时，奇波皮肤/属性可能互相覆盖，建议只保留一处修改。

### 兼容性与版本说明

- **目标宿主**：Cabbird **1.6.0**（游戏 build `ap-1.0.1.1` 已验证可加载范围），最低要求 Cabbird 1.6.0。
- 仓库内 `third_party/cabbird-sdk` 的接口头已**对齐到 Cabbird v1.6.0 发布版**。
- **1.0.2 调整**：移除「试用全部角色」「角色满级」「角色满临阶」「角色满定弦」以及试用角色的等级/临阶/定弦设置，插件只保留主角衣柜、角色皮肤、奇波皮肤、宿舍外观四个开关（对应热键也只剩这四个）；配置版本升到 v5，旧配置与旧方案会自动迁移并丢弃已移除功能的开关值。
- **1.0.1 修复**：1.0.0 误用了比 1.6.0 更新的开发分支头文件，`CabbirdUiServiceV1` 多出 4 个可选函数指针（SDK 里 496 字节，而宿主 1.6.0 只有 464 字节），插件加载时 `struct_size < sizeof(*ui)` 校验失败，被宿主判为「等待服务」，启用后报 `plugin is not runnable after enable operation`（运行日志为 `ABI v1 plugin waiting for service: ap.appearance-studio`）。1.0.1 起 `ui.h` 与 v1.6.0 一致并移除了未使用的 `combo` 要求，同时把加载阶段非「服务缺失」的失败改为 `FAILED` 并写入日志，便于排查。
- `tests/host_smoke.cpp` 用 `static_assert` 固定了 v1.6.0 各服务结构体大小，并模拟宿主完整跑通 `on_load → on_start → on_update → on_draw → on_stop`。以后升级 Cabbird 版本时，请先把 SDK 头对齐到新的发布标签，再同步更新这些基线大小。

## 构建

仓库自带固定版本的公开 SDK 头文件（`third_party/cabbird-sdk/include/cabbird/sdk`，**对齐 Cabbird v1.6.0 发布版**）、3 个内置辅助头（`plugin_support/feature_hotkeys.hpp`、`spatial.hpp`、`entity_position.hpp`）与 `nlohmann/json 3.11.3`，克隆后即可构建。

### 方式一：Visual Studio 2022（推荐，正式发布用）

```powershell
cmake --preset windows-vs2022
cmake --build --preset windows-relwithdebinfo
# 产物：.build/windows-vs2022/packages/AppearanceStudio/{plugin.dll,manifest.json,locales,profile}
```

如需改用已安装的 CabbirdSDK 包：

```powershell
cmake -S . -B build -DCabbirdSDK_DIR=C:/path/to/sdk/lib/cmake/CabbirdSDK -DAPPEARANCE_STUDIO_USE_INSTALLED_SDK=ON
cmake --build build --config RelWithDebInfo
```

发布前请按 Cabbird 文档运行 `cabbird-plugin validate <包目录>` 校验整包。

打包发布压缩包与插件源条目（不依赖 GitHub Actions 时）：

```powershell
./tools/package.ps1 -Repository auailva/LYrepo -ToolsDirectory C:/path/to/cabbird-tools
# 产物：dist/ap.appearance-studio-1.0.2.zip 与 dist/pluginmaster.json
```

### 方式二：便携 Zig（无需 Visual Studio）

```bash
ZIG=/path/to/zig tools/build-zig.sh          # 默认输出到 dist/AppearanceStudio
```

脚本会从 `manifest.json` 生成 `plugin_metadata.hpp`、编译 5 个源文件、清理 PE TLS 目录并整理包目录。

> **Zig 构建的已知限制**：clang 在 `x86_64-windows-gnu` 目标下会接受 SDK 里的 `__try/__except` 语法，但不会生成可用的 SEH 处理器，因此原生访问违例（例如游戏更新后对象布局变化导致的野指针）不会被 `Invoke` 的异常保护捕获，可能直接导致游戏崩溃；MSVC 构建则有完整的 SEH 保护。`dist/AppearanceStudio` 中的 DLL 是用 Zig 0.13.0 构建的预览产物，**正式长期使用请优先用 VS 2022 预设重新构建**（或使用你信任的发布渠道提供的 MSVC 产物）。
>
> 另外，MinGW CRT 总会生成一个空的 8 字节静态 TLS 占位和 TLS 回调，而 Cabbird 的手动映射器会拒绝需要加载器管理静态 TLS 的插件（`plugin image requires loader-managed static TLS`）。`tools/strip-static-tls.py` 会在链接后清除 PE 的 TLS 数据目录以通过该检查；该脚本只改数据目录项，不改任何代码与数据。CMake 在非 MSVC 工具链下也会自动调用它（需要 Python 3）。

## 发布到自己的 GitHub

仓库自带 `.github/workflows/plugin.yml`：推送与 `manifest.json` 版本一致的 `v<version>` 标签（例如 `v1.0.0`）后，GitHub Actions 会在 `windows-2022` 运行器上用 Visual Studio 2022 正式构建（带完整 SEH），运行 `cabbird-plugin validate` 校验并打包，然后自动创建 Release，上传 `ap.appearance-studio-<version>.zip` 与 `pluginmaster.json`。

1. 在 GitHub 新建空仓库 `LYrepo`（公开，不要勾选初始化 README）。
2. 把本工程提交并推送：

   ```bash
   git init
   git add .
   git commit -m "Initial commit: Appearance Studio 1.0.0"
   git branch -M main
   git remote add origin https://github.com/auailva/LYrepo.git
   git push -u origin main
   ```

   （用 HTTPS 推送时，密码处填 GitHub Personal Access Token；或改用 SSH 地址 `git@github.com:auailva/LYrepo.git`。）
3. 推送标签触发发布：

   ```bash
   git tag v1.0.0
   git push origin v1.0.0
   ```

4. 在仓库的 **Actions** 页确认 `Plugin` 工作流成功，再到 **Releases** 页查看自动生成的 `v1.0.0` 发布（包含 ZIP 与 `pluginmaster.json`）。
5. 在 Cabbird 的 **插件 → 第三方插件** 添加独立插件源，地址填：

   ```
   https://github.com/auailva/LYrepo/releases/latest/download/pluginmaster.json
   ```

   之后即可在目录里安装或更新本插件。若希望进入 Cabbird 的预置目录，按上游文档向上游仓库的 `pluginmaster.json` 提交 PR。

仓库根目录的 `pluginmaster.json` 已填好 `auailva/LYrepo` 的地址；Release 中的 `pluginmaster.json` 由 `tools/package.ps1` 按 manifest 与实际仓库地址自动生成，两者内容一致。

## 配置与迁移

- 配置域：`appearance-settings-v1`，当前 schema 版本 **5**。
  - v1–v4 的旧配置（包括 CarolBcsi 分支 `cabbird.appearance-tools` 的同名配置）可直接读取并自动迁移到 v5：只保留主角衣柜、角色皮肤、奇波皮肤、宿舍外观四个开关，原「试用全部角色」「角色满级 / 满临阶 / 满定弦」及等级/临阶/定弦的旧值会先按原规则校验、再被丢弃；
  - 方案 `presets` 在 v4 引入（`values[11]`），v5 起改为 `values[4]`；旧方案里的 11 槽值同样迁移为 4 槽。上限不变：最多 12 个、单个记录 256 KiB、方案记录总量 512 KiB，配置文档整体仍低于 1 MiB 读取上限。
- 仓库/快捷设置保存于插件独立的 state 目录（由宿主 `cabbird.config` / `cabbird.storage` 管理），不直接写盘。

## 目录结构

```
CabbirdAppearanceStudio/
├─ CMakeLists.txt · CMakePresets.json        # 独立工程：默认用仓库内固定 SDK 头
├─ .github/workflows/plugin.yml              # 推送 v<version> 标签自动构建、校验并发布 Release
├─ cmake/                                     # plugin_metadata 模板与精简版打包助手
├─ plugins/AppearanceStudio/                  # 插件源码、manifest、locales、profile
├─ plugins/shared/                            # appearance_layout.hpp、dorm_ownership_ipc.hpp
├─ third_party/cabbird-sdk/ · nlohmann/       # 固定版本的公共 SDK 头与 JSON 库
├─ tools/                                     # package.ps1、build-zig.sh、run-tests.sh 等
├─ tests/settings_test.cpp                    # 配置编解码 / 迁移 / 方案校验单测
├─ tests/host_smoke.cpp                       # 模拟 v1.6.0 宿主的加载/启动/绘制/停止冒烟测试
├─ pluginmaster.json                          # 第三方插件源条目示例
├─ NOTICE · LICENSE
└─ dist/AppearanceStudio/                     # 已构建的插件包（Zig 预览构建）
```

## 测试

```bash
tools/run-tests.sh
```

包含：配置 v1–v4 迁移到 v5 与方案编解码单测、本地化 key/占位符检查、加载 `plugin.dll` 并调用 `CabbirdPluginEntryV1` 验证导出与身份字段的冒烟测试，以及用模拟 Cabbird v1.6.0 宿主（按发布版 ABI 大小构造各服务表）驱动 `on_load / on_start / on_update / on_draw / on_stop` 的加载冒烟测试。游戏内行为仍需在 Windows + 游戏客户端环境中实测。

## 许可

AGPL-3.0-only。游戏及第三方资源归原权利人所有；本项目仅供学习、研究与个人使用，使用风险自负。
