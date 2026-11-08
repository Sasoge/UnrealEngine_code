# 独立材质遮蔽（AO）

日期：2026-11-08。

## 第一版范围

按用户选择，只增加独立艺术遮蔽层：原始材质 AO 预览、灰度／严格二分、独立强度。**保留原生 GI 和反射中已经使用的材质 AO**，不重写 Lumen 或普通天光的原生合成。

这是材质的 `Ambient Occlusion` 输入，不是屏幕 AO、DFAO 或 Lumen 短程 AO。材质可以用纹理、常量或程序表达式提供 AO；输入本身也可以动画，不应称为必然静态。新路径不使用我们添加的实时 AO 空间滤波、重投影与历史累计；后续常规 TAA/TSR 仍可能作用于最终画面。

## 使用

输出模式为“直接光调色”，展开“风格化 | 材质遮蔽（AO）”：

- **关闭**：默认值，不增加材质遮蔽，旧场景的着色保持不变。
- **材质灰度**：使用原始 AO（0 完全遮蔽，1 无遮蔽）。
- **严格二分**：AO 小于阈值时遮蔽，等于或大于阈值时无遮挡。强度为 1 时是 0/1；强度小于 1 时仍是两个离散等级。
- **强度**：0 不添加压暗；1 完整应用选定遮罩。独立于“间接漫反射强度”和“保留其他光照”，两者为 0 时仍可作用于直接漫反射。

调试面板与组件的“表面数据”组新增：14 原始材质 AO、15 实际衰减、16 数据有效性。15 包含模式与强度，关闭或强度 0 时全白；16 白色表示数据有效。无数据时原始／实际衰减回退白色，不把未提供误认为完全遮蔽。公开编号与内部 Shader ID（47/48/49）不同，已有编号不改。

## 提取与合成

`BasePassPixelShader.usf` 的 `GetMaterialAmbientOcclusion(PixelMaterialInputs)` 求得原始标量。不能直接把解码后的 `GBufferAO` 当作原始材质 AO：某些配置会改写为弯曲法线／镜面遮蔽、位掩码或间接光照相关编码。

复用已有 `FSceneTextures::ToonEmissive`（RGBA16F）：

```text
RGB = 现有预曝光材质自发光（不变）
A   = 1 + saturate(MaterialAO)，范围 [1,2]
A   = 0 表示未提供
```

Alpha 不乘预曝光。自发光仍以 `A > 0.5` 判有效；材质 AO 用 `saturate(A - 1)` 解码，另外拒绝 Unlit 和后续覆盖像素的 SingleLayerWater。RGB 消费方式不变。不新增 MRT 槽、纹理或全屏 Pass；盒体复用已经采样的自发光值，增加少量标量运算。

在 `PostProcessDeferredToonVolumes.usf` 的 DirectLightGrade 合成中：

```text
M = 灰度模式 ? MaterialAO : step(Threshold, MaterialAO)
A_material = 有效且启用 ? lerp(1, M, Strength) : 1
Diffuse = (GradedDirect + GradedIndirect) * A_realtime * A_material
Surface = Diffuse + Residual + EnvironmentReflection + Emission
Final = 现有直接高光合成(Surface)
```

这里的 `A_realtime` 是现有综合遮蔽二分的衰减，不更改其来源和降噪。材质 AO 不压暗另行合成的高光、环境镜面、自发光或未拆分残差。材质高光端点插值仍在最后，满高光权重会显示材质高光目标色。

单独开启材质 AO 时，也会把有效的原生间接漫反射从残差中提取出来接受遮蔽；未开启间接独立调色时，这部分仍按“保留其他光照”缩放，不使用隐藏的间接颜色／强度参数。未接入独立输出的 Lightmap 等贡献仍属于残差，不能视为已完整处理。

## 保留的原生行为与限制

- 原生 GI 内的材质 AO 没有移除。新层是额外艺术压暗，强度 0 只取消新层，不表示移除场景中全部材质 AO。
- 非 Lumen“天光综合遮蔽”本来就可能含材质 AO，不能叫纯实时几何 AO。与新层同时开启可能重复增强遮蔽，需要分别调强度。
- 数据依赖现有自发光 MRT 的支持范围：桌面传统延迟 GBuffer 的受支持 Lit/Masked 表面；沿用原生深度与 Opacity Mask 覆盖。不为 Unlit 提供材质遮蔽。
- 透明、天空、Hair、SingleLayerWater、需要独立 SSS 的路径、Substrate、移动、Forward，以及 MRT/UAV 槽不足而禁用导出的配置，不提供该独立输入；用视图 16 判断。
- 原生材质未连接 AO 时为 1（无遮挡）。输入经过 saturate 与 FP16 存储，1 附近的量化步长约 1/1024；阈值附近可能有该精度误差。
- 不改变材质原始 BaseColor、Lumen 场景、Surface Cache 或反射输入。当前主视图的额外压暗不会自动出现在屏幕外反射命中中。

## 验证入口

- `Tests/DeferredToon/verify_material_ao_editor.py`：`/Game/NewMap` 临时材质与离屏截图，不保存关卡／材质资产。
- `Tests/DeferredToon/check_material_ao_images.py`：检查 AO=0/.25/.5/1、未连接默认值、公开／组件调试入口、不同 GI／曝光下原始值稳定、灰度和二分的强度、阈值等号规则、Unlit 排除和自发光不受压暗。
- 复用 `verify_emissive_editor.py` / `check_emissive_images.py` 回归已有自发光通路，包含 Nanite、Masked、Unlit、水体拒绝与曝光。

2026-11-08 验证记录：

- UnrealEditor Win64 Development / UHT 编译通过；Python 单元测试 7 项通过。
- `Engine.DeferredToon.DebugViewIndices` 编辑器自动化通过，旧公开索引／存档 ID 保持兼容。
- D3D12/SM6 自发光回归 21 张截图通过：中性设置 MAE 0.0165/255，半强度 MAE 0.3952/255。包含 Nanite、Masked、Unlit、HDR 与水体拒绝。旧脚本假定地面不发光；本次发现测试地图地面已有自发光，已将测试背景临时设为不发光并保留天空材质，解决 fixture 对用户资产状态的依赖。
- 材质 AO 最终 29 个截图检查通过：常量输入、阈值等号、灰度／二分强度、间接强度 0、GI／曝光切换、Unlit 和自发光排除，以及“间接独立调色关闭”的原生间接漫反射合成。有效比较区域：球体 2713 像素、立方体 4635 像素。后 4 项先显式固定为 ColorGrade 透传，再通过 `-materialaogionly` 单独复验，避免关卡保存的 TwoTone 设置影响比较。
- 日志：`Project/test/Saved/Logs/MaterialAOValidation.log`、`MaterialAOGIValidation.log`、`MaterialAOEmissiveRegression.log`；截图分别在 `Saved/Automation/DeferredToonMaterialAO` 与 `Saved/Automation/Emissive`。
- 启动日志仍有之前已存在的两条 `LogAutomationTest: Error: Condition failed`（在测试脚本执行前）；本轮未见 Shader 编译、RDG 或 Fatal 错误。未把本轮 SM6 验证扩展为 SM5／静态光照／所有材质完整通过。
