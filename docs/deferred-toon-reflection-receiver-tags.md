# 环境镜面反射：按组件标签选择接收表面

记录日期：2026-11-09。

## 使用

1. 在水面等需要显示倒影的 **网格组件或 DecalComponent 贴花组件** 上，展开“标签 → 组件标签”，添加 `ToonReflection`。不是 Actor 标签，也不加在盒体或蓝图根组件上。**水渍由贴花实现时只标记水渍贴花，地面网格不要标记**，否则整个地面都会获准反射。
2. 盒体使用“直接光调色”，在“风格化 | 环境镜面反射”中开启“独立调整环境镜面反射”。
3. 开启“仅保留 ToonReflection 组件的反射”，反射强度设为需要的值，例如 1。
4. 调试视图 **82：反射接收标签** 中，网格标记或不透明贴花覆盖为白色，未标记及贴花透明孔洞为黑色，部分透明贴花为灰色。80 仍是原始环境反射，81 检查反射导出可用范围；82 不代表此像素一定有反射能量。

开关默认关闭，已有场景行为保持不变。同一材质可以用于多个组件，只标记需要倒影的组件；无需修改它们的金属度或粗糙度。标签按组件生效，组件内的所有材质槽、ISM/HISM 实例共享该标记，不能用它区分同一组件内部的一片水洼。

贴花内部的水渍轮廓由材质 **Opacity** 决定。如果水渍遮罩只用于改变 Roughness，而 Opacity 恒为 1，接收许可仍覆盖整个贴花投射区域；需要把希望的水渍覆盖也接入 Opacity。筛选不会从粗糙度反推水渍身份。

## 合成语义

这是 **反射接收表面筛选**：未标记的建筑不显示自身环境镜面层，但仍参与 Lumen 场景、天空捕获等，能够出现在标记水面的倒影中。直接灯光高光仍由直接高光参数控制。

沿用原有受限残差分配：从可用残差中完整扣除提取出的原生环境反射，再按以下公式加回：

```text
R_extracted = min(max(R_native, 0), RemainingAfterDirect)
TaggedCoverage = max(网格组件标签 ? 1 : 0, 带标签贴花的覆盖)
ReceiverMask = 筛选关闭或接收数据无效 ? 1 : TaggedCoverage
R_output = R_extracted × 反射强度 × ReceiverMask
Residual = RemainingAfterDirect - R_extracted
```

不能只遮罩加回值而保留原生层，否则“保留其他光照”大于 0 时仍会漏出未标记表面的反射。筛选与“保留其他光照”以及间接漫反射强度独立。盒体边缘羽化、整体效果强度、多个盒体优先级仍沿用现有规则；效果强度不足 1 时会与原画面混合。

## 数据路径

- 游戏线程 `FPrimitiveSceneProxyDesc::InitializeFromPrimitiveComponent` 读取固定组件标签，快照到 `FPrimitiveSceneProxy`，渲染线程不访问 UObject 标签数组。
- `FPrimitiveUniformShaderParametersBuilder` 把标记写入 Primitive Flags 的 `0x80000000u` 位，随原生 Uniform/GPUScene 到达普通网格和 Nanite 材质着色。无新增 GPUScene stride。
- `BasePassPixelShader.usf` 复用 `ToonEmissive` RGBA16F 的 alpha 符号：`A = ±(1 + MaterialAO)`，负号为已标记，0 为无数据。RGB 仍为原始预曝光自发光，AO 精度不变。
- 盒体 Shader 用 `abs(A)` 判有效及解码材质 AO，用 `A < 0` 识别标签。点采样沿用当前可见表面的深度/遮罩结果，不会把被挡住的标签投到前景。
- 编辑器修改组件标签数组后刷新渲染状态。运行时直接修改标签数组后，调用 `MarkRenderStateDirty()` 或重新注册组件才能更新快照；没有每帧遍历组件的轮询。

网格路径不占用 CustomDepth / Custom Stencil（该工程已用于阴影通道），不改用户 Custom Primitive Data，不新增 MRT、纹理或 Pass。贴花路径额外开销见下。开关只影响最后合成，**不会节省 Lumen 原生反射追踪成本**。

## 贴花水渍支持（2026-11-09）

旧版仅支持 Primitive 代理。`UDecalComponent` 继承 `USceneComponent`，使用 `FDeferredDecalProxy`，不会经过网格的 Primitive Flags，因此只给水渍贴花添加标签在旧版无效。

新增路径：

1. `FDeferredDecalProxy` 的三个构造入口和 `FDeferredDecalSceneProxyDesc` 保存标签快照，`FVisibleDecal` 将标记带到可见贴花列表。编辑器增删 Component Tags 会刷新渲染状态。
2. `DeferredShadingRenderer.cpp` 在 `ProcessAfterBasePass` 完成后、清除原生 `RECEIVE_DECAL` stencil 前调用 `AddToonReflectionDecalMaskPass`。
3. 仅当盒体需要筛选反射或预览 82，且存在可见的带标签贴花及已编译材质 Shader 时，创建一张 `PF_G8` / R8 的 `DeferredToon.ReflectionDecalMask`，黑色清屏。每个需要的视图一个 Raster Pass，每张带标签贴花增加一次材质绘制；不增加 Base Pass MRT。
4. `FToonReflectionDecalPS` 复用 `DeferredDecal.usf` 的原生投影、深度重建、盒裁剪、UV、材质 Opacity、投影深度淡出和屏幕尺寸淡出。生命周期淡出与原生一致，由材质中的 `DecalLifetimeOpacity` 节点参与 Opacity，未连接时不会自动额外乘一次。只输出覆盖，不写 GBuffer、颜色、AO、自发光或原生反射。
5. 深度/原生 `RECEIVE_DECAL` stencil 检查确保几何表面位置正确，且组件关闭“接收贴花”时不生效。只读原生 stencil，不使用 Custom Stencil，也不修改原生 stencil 值。
6. 多张带标签贴花使用 `max` 取覆盖并集，避免重叠使强度相加。未标记贴花不写该遮罩，也不擦除已有标记；这是接收许可的并集，不是按 Sort Order 排列的水层替换。
7. 盒体以当前可见表面的 UV 点采样，与网格标签取 `max`。完整扣除原生环境反射后再按该遮罩加回，避免 Other Lighting 大于 0 时漏出。

R8 存储约每百万输入像素 1 MB；无需求或无可绘制的带标签贴花时不创建纹理/绘制。多个盒体共享本帧遮罩，没有贴花历史纹理、上一帧复用或额外一帧延迟。此成本不等于 Lumen 的追踪成本。

边界：支持投射到现有不透明 / Masked 传统延迟表面的普通 DBuffer / GBuffer 贴花，不是透明水、SingleLayerWater、Substrate 或 mesh decal 的通用实现。贴花材质尚未编译完时跳过，不能用默认不透明材质把整个包围盒开放。网格的 `Receives Decals` 控制生效；材质 `Decal Response` 与手动 DBuffer 采样仍按 UE 原生逻辑控制实际材质属性，标签不强制材质接收颜色/粗糙度。覆盖 Pass 不重建这些自定义接收逻辑，所以手动改变 DBuffer 响应/Opacity 的材质需要确保许可遮罩与作者希望的水区域一致。

部分透明贴花既可能在原生材质属性混合时减弱倒影，也会在许可合成时按覆盖减弱；这是显式接收覆盖的定义，不是反推未混合的反射。需要边缘锐利的水渍可以在贴花材质中提供硬边 Opacity。

## 范围与限制

- 本版用于现有传统 GBuffer 的不透明 / Masked 表面。使用这种材质的水面平面适用；真正的 SingleLayerWater、透明水、Hair、独立 SSS、Substrate 等不在此导出路径支持范围内，不能保证标签筛选生效，保留原有行为。
- 无有效环境反射导出时沿用原始残差行为。视图 81 为黑时，不应据此宣称反射已被筛掉。视图 91 可辅助检查复用的表面元数据是否有效。
- 不修改原生粗糙度、F0、直接高光、GI 或自发光；材质本身没有反射时，标签不会制造反射。
- 标签本身不重做倒影配色。2026-11-09 新增的[屏幕反射源开关](deferred-toon-reflection-screen-source.md)单独负责源表面配色，接收标签与它可以同时使用。
- 原有按 SceneColor 残差扣除的限制仍在：雾、后续合成及特殊材质下，不保证各导出层完全可逆。

## 验证

自动化入口：`Tests/DeferredToon/verify_reflection_receivers_editor.py`，检查器：`check_reflection_receiver_images.py`。Lumen 默认运行；`-indirectsplitsm5` 分支使用无 GI 的稳定天空立方体反射输入，也可结合 `-sm5` 验证。

检查项包括组件标签与 Actor 标签区分、编辑器增删标签刷新、原始反射来源不变、未标记物体仍出现在倒影、Other Lighting 为 0/1 的合成、默认关闭兼容、材质 AO / 自发光符号编码回归、Nanite 标签及元数据。测试不保存用户关卡或材质，临时 Nanite 测试副本在结束时清理。

贴花回归入口：`Tests/DeferredToon/verify_reflection_decals_editor.py` 和 `check_reflection_decal_images.py`。检查材质透明孔洞/35% 覆盖、投影盒对照、透明度 0/0.5/1、标签增删、动态材质、重叠贴花不增亮、隐藏、移出投射范围、接收组件关闭贴花、网格/贴花许可并集、原始反射不变及 Other Lighting 为 0/1 时的覆盖合成。全部只做临时修改。临时父材质先完成初始化，再创建动态实例，避免测试把尚未就绪的材质代理当成有效覆盖。

### 2026-11-09 网格标签版本验证结果（7593d31）

- `UnrealEditor Win64 Development` 完整编译成功（6051 项）。
- D3D12 SM6 / Lumen：26 张对照图通过。439122 个有效接收区域像素中，标签保留与未筛选的平均误差为 0.133 / 255；无标签与反射强度 0 的平均误差为 0.018 / 255。差异来自 Lumen 时域输入变化；原始材质 AO / 自发光的标签开关对照误差均为 0。
- D3D12 SM5 / 无 GI 天空反射：22 张对照图通过；标签保留与未筛选的平均误差为 0.012 / 255，无标签与反射强度 0 的平均误差为 0。材质 AO / 自发光原始值的标签开关对照误差均为 0。两条路径合计 48 张截图。
- 实测 Actor Tags 不生效，Component Tags 增删立即更新；普通网格及 Nanite 标记可用；未标记红球与绿方块仍出现在地面倒影中，前景未标记对象不会继承后方地面标签。
- `Engine.DeferredToon.DebugViewIndices` 通过（51 个视图）；现有 Python 分档测试 7 项通过。
- 日志保留工程启动时既有的两条 `LogAutomationTest: Error: Condition failed`；本轮命名自动化测试及 GPU 脚本均成功，没有 Shader 编译错误或渲染崩溃。

### 2026-11-09 贴花修复验证结果

- `UnrealEditor Win64 Development` 增量编译成功（123 项；单输出 Shader 编译环境修正后再编译 5 项成功）。
- D3D12 SM6 / Lumen：31 张贴花对照图通过。检查区域含 5547 个全覆盖内部像素、16115 个部分覆盖内部像素、6722 个透明孔洞/外侧像素。标签增删、动态材质、重叠并集、投影恢复的误差均为 0。
- Lumen 覆盖合成平均误差为 0.0292 / 255（Other Lighting=1）及 0.0293 / 255（Other Lighting=0）；透明孔洞误差为 0。未标记与反射强度 0 对照误差为 0.0176 / 255。原始反射时域变化平均误差为 0.1347 / 255，材质 AO 与自发光对照误差为 0。
- D3D12 SM5 / 无 GI 天空反射：31 张贴花对照图通过；覆盖合成平均误差为 0.0142 / 255（Other Lighting=1）及 0.0141 / 255（Other Lighting=0）；透明孔洞、未标记与反射强度 0、材质 AO、自发光对照误差均为 0。两条路径合计 62 张截图。
- 本轮为 `/Game/NewMap` 离屏 GPU 对照，不保存关卡/材质，不启用 Computer Use；未宣称已验证城市场景中每个水渍材质的自定义接收逻辑。启动日志仍有前述两条既有 `Condition failed`，本轮脚本与图像检查成功，无新增 Shader 编译错误或渲染崩溃。
