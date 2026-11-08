# 环境镜面反射：按组件标签选择接收表面

记录日期：2026-11-09。

## 使用

1. 在水面等需要显示倒影的 **网格组件** 上，展开“标签 → 组件标签”，添加 `ToonReflection`。不是 Actor 标签，也不加在盒体或蓝图根组件上。
2. 盒体使用“直接光调色”，在“风格化 | 环境镜面反射”中开启“独立调整环境镜面反射”。
3. 开启“仅保留 ToonReflection 组件的反射”，反射强度设为需要的值，例如 1。
4. 调试视图 **82：反射接收标签** 中，标记且有有效表面数据的像素为白色，其余为黑色。80 仍是原始环境反射，81 检查反射导出可用范围；82 不代表此像素一定有反射能量。

开关默认关闭，已有场景行为保持不变。同一材质可以用于多个组件，只标记需要倒影的组件；无需修改它们的金属度或粗糙度。标签按组件生效，组件内的所有材质槽、ISM/HISM 实例共享该标记，不能用它区分同一组件内部的一片水洼。

## 合成语义

这是 **反射接收表面筛选**：未标记的建筑不显示自身环境镜面层，但仍参与 Lumen 场景、天空捕获等，能够出现在标记水面的倒影中。直接灯光高光仍由直接高光参数控制。

沿用原有受限残差分配：从可用残差中完整扣除提取出的原生环境反射，再按以下公式加回：

```text
R_extracted = min(max(R_native, 0), RemainingAfterDirect)
ReceiverMask = 筛选关闭或接收数据无效 ? 1 : (组件含 ToonReflection ? 1 : 0)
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

不占用 CustomDepth / Custom Stencil（该工程已用于阴影通道），不改用户 Custom Primitive Data，不新增 MRT、纹理或 Pass。开关只影响最后合成，**不会节省 Lumen 原生反射追踪成本**。

## 范围与限制

- 本版用于现有传统 GBuffer 的不透明 / Masked 表面。使用这种材质的水面平面适用；真正的 SingleLayerWater、透明水、Hair、独立 SSS、Substrate 等不在此导出路径支持范围内，不能保证标签筛选生效，保留原有行为。
- 无有效环境反射导出时沿用原始残差行为。视图 81 为黑时，不应据此宣称反射已被筛掉。视图 91 可辅助检查复用的表面元数据是否有效。
- 不修改原生粗糙度、F0、直接高光、GI 或自发光；材质本身没有反射时，标签不会制造反射。
- 不重做倒影中的风格化配色，不接入屏幕内倒影取色，仍遵循 [反射风格化开发顺序](deferred-toon-reflection-stylization-plan.md)。
- 原有按 SceneColor 残差扣除的限制仍在：雾、后续合成及特殊材质下，不保证各导出层完全可逆。

## 验证

自动化入口：`Tests/DeferredToon/verify_reflection_receivers_editor.py`，检查器：`check_reflection_receiver_images.py`。Lumen 默认运行；`-indirectsplitsm5` 分支使用无 GI 的稳定天空立方体反射输入，也可结合 `-sm5` 验证。

检查项包括组件标签与 Actor 标签区分、编辑器增删标签刷新、原始反射来源不变、未标记物体仍出现在倒影、Other Lighting 为 0/1 的合成、默认关闭兼容、材质 AO / 自发光符号编码回归、Nanite 标签及元数据。测试不保存用户关卡或材质，临时 Nanite 测试副本在结束时清理。

### 2026-11-09 验证结果

- `UnrealEditor Win64 Development` 完整编译成功（6051 项）。
- D3D12 SM6 / Lumen：26 张对照图通过。439122 个有效接收区域像素中，标签保留与未筛选的平均误差为 0.133 / 255；无标签与反射强度 0 的平均误差为 0.018 / 255。差异来自 Lumen 时域输入变化；原始材质 AO / 自发光的标签开关对照误差均为 0。
- D3D12 SM5 / 无 GI 天空反射：22 张对照图通过；标签保留与未筛选的平均误差为 0.012 / 255，无标签与反射强度 0 的平均误差为 0。材质 AO / 自发光原始值的标签开关对照误差均为 0。两条路径合计 48 张截图。
- 实测 Actor Tags 不生效，Component Tags 增删立即更新；普通网格及 Nanite 标记可用；未标记红球与绿方块仍出现在地面倒影中，前景未标记对象不会继承后方地面标签。
- `Engine.DeferredToon.DebugViewIndices` 通过（51 个视图）；现有 Python 分档测试 7 项通过。
- 日志保留工程启动时既有的两条 `LogAutomationTest: Error: Condition failed`；本轮命名自动化测试及 GPU 脚本均成功，没有 Shader 编译错误或渲染崩溃。
