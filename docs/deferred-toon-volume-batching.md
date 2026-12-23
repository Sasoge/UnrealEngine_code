# 多盒体合批与 AO 复用

2026-11-15；基线 `5c47904`。本轮减少多个 DeferredToonVolume 重复执行的全屏着色和相同 AO 滤波，不调整已有配色、分档和描边算法。

主着色合批仅启用于 **SM6**。SM5 使用原有逐盒体 Shader，仍可享受 AO 复用和无效盒体剔除；旧编译器的合批 Shader 编译过慢且有严重 GPU 性能回退，因此不编译、不执行该变体。

## 渲染流程

1. 按原有 Priority、Object ID、稳定路径规则收集并排序盒体，保留原来的 MaxVisible 上限。
2. 正常输出时剔除混合权重为零、世界包围盒完全在视锥外的盒体。调试视图不做此剔除，避免失去全屏诊断。
3. 只获取一次未经盒体处理的 OriginalSceneColor；需要硬 AO 时，视图内共用几何和连续空间滤波。
4. 准备每个盒体自己的参数和作者纹理。区域使用各自的 AO 阈值与反射参数查找兼容结果。
5. 连续最多四个盒体进入一次主着色 Draw。每个像素共用 GBuffer、世界位置及中心光照采样，按原顺序逐个计算盒体，颜色和描边归属在寄存器中传递。
6. 超过四个时继续下一批；最后的单个盒体沿用单盒体 Shader。全部盒体完成后，仍只执行原有的描边流程。

这不是把多个盒体参数平均成一个风格。不同曲线、阴影纹理、盒体坐标、混合权重和优先级都保留。Scene Color Tint 等依赖上一层结果的模式仍读取前一个盒体的颜色；Direct Light Grade 的残差提取始终读取原始 SceneColor，避免重复扣减。

单批输出 SceneColor 和原有描边 MRT，省去每个盒体之间的全屏读写、临时纹理和清除。部分 ViewRect 的目标清除仍保留，避免视口缩放时出现旧像素。批次内部少了中间 RT 的量化舍入，因此不保证逐位一致。

## AO 和反射稳定的复用

**跨帧**　同一视图内，区域按 AO 阈值查找硬遮罩历史，按反射方式、半径、档数、亮度范围、接收限制和数据来源标志查找反射稳定历史。配色不同的风格也可以使用同一个计算结果。区域数量变化时，只要还有需求，其他区域保留的兼容历史就能继续使用。最后一个请求者退出后，不再登记该组。切镜头、纹理与视口、来源、时域和滤波设置检查仍生效。

**帧内**　`AddAOHardMask` 与 `AddDeferredToonReflectionStabilizationPass` 各有本帧缓存。复用要求使用相同的区域或组件路径、相同计算参数，以及相同的有效前帧对象（也可以都无有效历史）。区域只需发布一次历史并提取一次纹理。旧式叠加和独立诊断仍按组件查找和登记，与区域分离。AO 有效矩形及反射接收限制仍参与像素验证。

未使用的硬 AO 跳过计算。AO 的空间滤波与几何数据可在不同阈值间共用，阈值不同的二分与时域确认仍分别计算。详见[历史作用域和校验条件](deferred-toon-region-shading-architecture.md)与[镜头往返复测](deferred-toon-frame-walkthrough.md)。

## 代码入口与扩展约束

- `Engine/Source/Runtime/Renderer/Private/PostProcess/PostProcessDeferredToonVolumes.cpp`：剔除、AO 缓存、PrepareVolume、DrawVolumes 和批次调度。
- `Engine/Source/Runtime/Renderer/Private/PostProcess/DeferredToonVolumeBatch.inl`：每盒体 150 个 float4 的 CPU 参数布局。
- `Engine/Shaders/Private/DeferredToonVolumeBatch.ush`：对应的 Shader 读取；数组按需读取，避免每像素展开全部曲线数据。
- `Engine/Shaders/Private/PostProcessDeferredToonVolumes.usf`：共用采样、顺序 EvaluateToonVolume、每盒体纹理绑定。
- `Engine/Shaders/Private/DeferredToonReflectionStyle.ush`：允许合批 Shader 指定对应盒体的反射状态纹理；反射稳定 Pass 保留默认采样入口。

四个盒体通过常量数组和独立纹理槽传参，不依赖 bindless，不创建纹理图集，也不改作者纹理的 mip/wrap。离开盒体的像素在导数及隐式 mip 采样完成后才跳过着色，避免破坏相邻像素的采样导数。添加逐盒体参数时，必须同时更新 CPU 布局、Shader 读取和布局检查。

## 开关与对照

| 控制台变量 | 默认 | 用途 |
|---|---:|---|
| `r.Toon.DeferredVolumes.BatchVolumes` | 1 | 0 恢复逐盒体主着色；AO 复用仍由自己的开关控制 |
| `r.Toon.DeferredVolumes.BatchSize` | 4 | 每批 2～4 个；单盒体始终走原路径 |
| `r.Toon.DeferredVolumes.ShareAO` | 1 | 0 关闭硬 AO 帧内复用和跨风格区域历史共享 |
| `r.Toon.DeferredVolumes.ShareReflectionState` | 1 | 0 关闭反射稳定帧内复用和跨风格区域历史共享 |
| `r.Toon.DeferredVolumes.CullVolumes` | 1 | 正常输出时剔除零权重及视锥外盒体 |

切换共享开关会让相应的区域历史重新建立，计时前等待稳定。关闭共享仍保留上游区域风格分组。全屏原始缓冲调试自动回到逐盒体 Shader，描边诊断可消费合批生成的特征。

## 验证方法

测试工程 `Project/test/test.uproject`，离屏普通 PIE 帧，无 Computer Use，禁用 RenderDoc 自动注入，不保存关卡或材质。隐藏 Slate 窗口可能停止自动绘制，因此测试显式调用仅开发自动化可用的 `Toon.Test.DrawFrame`；不能把 Python tick 数直接当成已渲染帧数。

- `Tests/DeferredToon/check_volume_batch_layout.py`：核对 84 个打包字段及容量。
- `Tests/DeferredToon/verify_volume_batch_editor.py`：1/2/4/8/9 盒体，重叠和边缘混合、不同纹理、不同输出模式、描边归属、静止/移动、TSR 67%。`-batchcull` 检查剔除；`-outlinecity -batchao` 检查相同/不同阈值的 AO 复用；`-outlinecity -batchperf` 采样主着色性能。
- `Tests/DeferredToon/analyze_volume_batch.py`：普通截图差异和 Graphics 队列每视图 Pass 耗时。ProfileGPU 可能同时录到强制绘制与 Slate 绘制，需要按完整 PostProcessing 样本数归一化；不能把它们直接相加作为一帧成本，也不能把 async compute 与 graphics 时间相加。

## 实测结果

硬件：RTX 4060 Laptop 8 GB、i7-13700H。最终四槽 SM6，城市固定相机，960×540、100% ScreenPercentage、关闭 AA/运动模糊，三轮交替开关合批；每阶段先预热。表中是每轮采样归一化后的中位数，**仅主着色 Pass**，不包括 AO、描边、清除及原生渲染。

| 有效盒体数 | 逐盒体主着色 | 合批主着色 | Draw 数变化 |
|---:|---:|---:|---:|
| 1 | 0.302 ms | 0.305 ms | 1 → 1（同一 Shader 路径，采样波动） |
| 2 | 0.528 ms | 0.367 ms | 2 → 1 |
| 4 | 1.052 ms | 0.659 ms | 4 → 1 |
| 8 | 1.975 ms | 1.379 ms | 8 → 2 |

主着色约节省 30% / 37% / 30%，这些百分比不是整帧提升。日志：`Project/test/Saved/Logs/volume-batch-four-perf.log`；统计：`Project/test/Saved/Automation/batch-perf-results.json`。笔记本时钟与系统负载会波动，需在实际游戏分辨率再测。

AO 对照（相同城市相机、四个开启硬 AO 的盒体）中，相同阈值的每视图处理阶段从 23 降到 8，采样约 2.003 ms → 0.761 ms；不同阈值仍为 23 阶段。遮罩截图中相同阈值开关复用的变化像素约 0.062%，不同阈值约 0.003%；Lumen 输入本身有随机波动，不宣称逐位相等。该采样日志为 `volume-batch-ao-final.log`，发生在缩小主 Shader 容量之前，AO 缓存代码在此后未改变。

最终四槽 SM6 受控场景：单盒体开关合批完全一致；2/4/8/9 盒体静态 RGB 的平均 8-bit 误差为 0.154～0.231，99% 通道误差不超过 2、最大 6。混合输出模式亦通过对照。TSR 67% 静止平均误差约 0.121，移动采样约 0.12～0.26；少数轮廓像素有更大差异，因此不承诺零误差或新增抗闪烁收益。文件：`volume-batch-four-sm6-final.log`、`Automation/ToonVolumeBatch-fixture-193921`、`Automation/batch-sm6-results.json`。

城市完整颜色图即使单盒体、同一 Shader 在不同时间截取也有较大差异，故只用于效果检查和性能采样；像素一致性以受控场景为准。运行日志保留了测试脚本之前就出现的两条 `LogAutomationTest: Condition failed`，不把它们描述为本轮零错误；本轮对照未出现新的 Shader 编译或 RDG 验证错误。

SM5 最终回退检查：`volume-batch-sm5-fallback.log` 完成所有阶段，无 Batch Draw；1/2/4/8/9 盒体和混合输出模式的静态开关对照完全一致。该测试验证兼容回退，不宣称 SM5 获得主着色合批收益。完整项目 `UnrealEditor Win64 Development` 构建成功。

剔除检查：`volume-batch-cull-final.log`，包含零权重、远离视锥和全零权重组合；三组开关截图完全一致。全零时主着色 Draw 降为 0；调试模式仍处理四个盒体，不被剔除。测试关卡、材质与资产均未保存。

## 迭代中未采用的实现

- 大结构 StructuredBuffer 超过 D3D 单元素步长限制；改用常量 float4 行。
- 每像素展开完整参数数组会引入大量开销；改为按需读取。
- 八个盒体强行合成一批在城市测试中不如分为两批，并显著增加 SM5 首次编译和初始化负担。最终单批上限为四个；不以 Draw 数最少作为唯一目标。
- SM5/FXC 四槽展开版也出现严重性能回退（两盒体主着色超过 120 ms）；普通循环尝试仍有异常长的编译。因此最终 SM5 回退原有主着色路径，不将 SM6 的优化未经验证地用于旧编译器。

## 范围与限制

目标是降低多盒体的重复成本，不保证所有场景恢复 60 FPS。原生 Lumen、TSR、光照导出 MRT、不同反射历史和不同 AO 设置的成本仍存在。收集上限、序列化数据、作者资产及材质接口均未改动。分屏、VR、移动平台、全部材质与全部空间变换组合不在本轮实测范围内。
