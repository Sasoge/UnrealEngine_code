# AO 滤波按盒体屏幕范围裁剪

日期：2026-11-18。接续 `90d5b21` 的二值清理恒等剔除，本阶段减少连续滤波和历史处理的无效计算。没有改变 AO 阈值、滤波半径、历史权重、原生 Lumen 或材质数据。

## 调度与覆盖

`r.Toon.DeferredVolumes.AORegionCull` 默认 1，0 恢复全视图计算用于对照。不增加组件属性。

1. 在可见盒体筛选之后、共享风格代表合并之前，保留所有原始盒体。
2. 只收集正常输出需要二分 AO 的盒体。使用世界 AABB 的八个角投影到当前输入视口，考虑世界坐标浮点误差和两像素投影保护边界。
3. 将这些屏幕矩形取包围矩形，作为一次共享连续 AO 滤波的覆盖范围。同风格多个盒体不会只保留代表盒体的空间范围；旧式叠加盒体也参与汇总。
4. 相机平面穿过盒体、无效或非有限投影保守回退全视图。全屏输入诊断保持全视图，不会只显示盒内数据。

这是**矩形范围内计算**，不是逐像素区域归属、分块间接调度或降低采样质量。多个相隔很远的区域之间仍可能包含大量空白；相机在大盒体内、或联合范围铺满画面时，收益很小。各阶段仍分配原尺寸 RT 并绘制全屏；范围外提前输出中性值，跳过昂贵邻域读取和历史重投影，所以没有新增清屏 Pass。

## 邻域保护

以下单位均为 TSR 前输入像素，全部裁到当前 `ViewRect`，支持非零视口原点：

| 阶段 | 计算范围 | 原因 |
|---|---|---|
| Stage 0 原生 AO/几何种子 | 全视图 | 保留连续滤波的原始邻域，几何供下一帧重投影使用 |
| 最终有效范围 | 盒体投影联合矩形外扩 8 | 给相机/覆盖移动预热历史 |
| Stage 6 连续历史、Stage 2 阈值、Stage 3/4 形态学 | 有效范围再外扩 3 | 为形态学和暗部支持提供邻域 |
| Stage 1 纵向滤波 | 上述范围再外扩 1 | 连续历史的 3×3 局部裁剪 |
| Stage 1 横向滤波 | 纵向范围沿 Y 再外扩滤波半径 | 纵向滤波必须读取完整横向结果 |
| Stage 5 最终二分历史 | 最终有效范围 | 只有完整邻域结果可以成为下一帧历史 |

范围外：连续数据写 `(1,1,0,0)`，二值清理写白，最终历史写白且来源为 0。不是丢弃像素，也不让后续读取未初始化的 RT。

## 历史兼容

`FDeferredToonAOHistory.ValidRect` 记录上一帧真正有效的范围。四点历史采样逐点先检查此范围，再执行原有来源、法线、几何平面等校验。滤波保护边缘不被当成完整历史。

覆盖变化时不清掉整组风格历史：交集可继续复用，新进入部分按原来的当前帧/连续暗部确认规则重建。开关裁剪、进入全屏诊断后扩展计算范围，同样不能误读上帧范围外的白色中性数据。8 像素预热不能保证任意快速移动都有历史。

**移动盒体/扩大覆盖的明确取舍：**新覆盖的冷启动状态可能与始终全屏积累的状态不同。连续暗部确认通常需要几帧，但原有滞回死区中的像素可能持续保留另一档，直到信号越过滞回区间或历史被重置，不能承诺等待数帧必定一致。这不是把未计算区的白色当成有效历史。本阶段主要面向城市中固定区域；若需要移动盒体与全屏暖历史保持严格同样的路径依赖结果，可将 `AORegionCull` 设为 0。

共享风格历史身份、原有相机切换/设置/分辨率失效条件保持不变；无新增历史 RT、额外 GPU 回读或编辑器扫描。

## 验证方式

- `Engine.DeferredToon.AOViewportCoverage`：投影、非零视口原点、镜头平面相交、极端坐标、滤波边界和全视图回退。
- `verify_ao_coverage_editor.py`：普通离屏 PIE、临时棋格式材质 AO、静态 SkyLight。SM5/SM6 各对照局部范围、两个共享区域、旧式叠加、边缘混合、旋转缩放、满屏、全屏调试、关闭 AO、无历史和半径 1。关闭 AO 和移除第二区域是非空负对照。
- `-aocoveragetsr`：TSR 67%、黑边视口、移动盒体和相机、停止后的恢复；`-aocoveragecontrol` 在相同序列位置全程使用全屏路径。新覆盖初始化期间允许与始终存在的全屏历史有暂时差异，不能用放宽颜色容差将其描述成完全等价。
- `-aocoveragemotion` 关闭 TSR，保留 AO 连续历史和二分历史，单独检查盒体/相机移动后的覆盖恢复。
- `-aocoverageperf`：1920×1080 输入/输出、无 AA，局部/满屏各三轮交错开关，每轮两次 ProfileGPU。按 ViewFamily 单独统计 Graphics 队列 AO 八个阶段 Draw 的 exclusive 耗时，不把普通 PIE 绘制与显式 DrawFrame 重复相加，不换算游戏 FPS。
- `check_ao_coverage.py DIR [--control DIR]` 检查图像；`check_ao_coverage.py LOG --perf` 汇总耗时。

测试不保存用户地图或材质，不启动 Computer Use。城市 Lumen 运动、VR、多视图和快速跨区域的最终画质，不能只凭静态夹具替代验收。

## 结果

`UnrealEditor Win64 Development` 构建通过。`Engine.DeferredToon` 六项自动测试通过，日志 `Project/test/Saved/Logs/AOCoverageUnit.log`。

SM6/D3D12 和 SM5/D3D11 各 10 组开关截图**逐像素一致**，关闭 AO、移除第二区域和全屏黑白诊断的非空检查也通过。数据分别位于 `Project/test/Saved/Automation/ToonAOCoverage-sm6-204328`、`ToonAOCoverage-sm5-204605`，各目录包含 `comparison.json`。对应日志 `AOCoverageSM6.log` / `AOCoverageSM5.log`。

RTX 4060 Laptop GPU、SM6、1920×1080、无 AA，三轮配对的 AO 全阶段中位数如下。包含未裁剪的 Stage 0，以及所有全尺寸 RT 输出成本：

| 覆盖布局 | 全视图参考 | 范围裁剪开启 |
|---|---:|---:|
| 单个局部盒体 | 1.811 ms | 0.948 ms |
| 大盒体覆盖全视图 | 1.810 ms | 1.814 ms |

局部夹具节省约 **0.864 ms / 47.7%**。满屏差异只有约 0.004 ms，不视为收益。证据 `Project/test/Saved/Logs/AOCoveragePerf.log`、`Project/test/Saved/Automation/ToonAOCoverage-sm6-205539/timings.json`。不是用户城市 FPS 提升。

保存的城市相机另外用原有样式、Lumen、TSR 67%、1920×1080 输出做三轮配对，未改地图或材质。此时大盒体的保守联合范围覆盖全视图，AO 为 **1.360 → 1.365 ms**，基本不变。不能把局部夹具的 48% 套用到该视角。证据 `Project/test/Saved/Logs/AOCoverageCity.log`、`Project/test/Saved/Automation/ToonCityLayers-205752/layer-timings.json`；其他层和重叠 GPU 队列的时间不用于推算本改动的 FPS 收益。

自由时域序列的运动检查：`ToonAOCoverage-sm6-204940` 对照 `ToonAOCoverage-sm6-205247`。原路径相同序列位置自身也有差异：静态平均约 0.061/255、最大 8/255；移动相机取样最高平均约 0.180/255、最大 38/255。因此本轮严格图像检查没有通过，记录为非确定性运行检查，不能描述成运动画质逐像素等价。

另外尝试冻结随机序列并逐 tick 指定 8 相位抖动，但旧路径重复实验仍不一致，不能作为精确对照，也没有把这组实验开关保留为正式测试方法。证据 `ToonAOCoverage-sm6-210037/motion-differences.json`，控制目录 `ToonAOCoverage-sm6-210232`，日志 `AOCoverageTSRFixed.log` / `AOCoverageTSRFixedControl.log`。TSR 运动像素一致性仍未证明，不能将这里的失败掩盖为放宽容差后的通过。

关闭 TSR 的移动实验确实隔离出覆盖历史的路径差异：`ToonAOCoverage-sm6-210516` 对照全程旧路径 `ToonAOCoverage-sm6-210802`。初始输出逐像素一致，移动盒体后新覆盖区域出现 28 个不同的二分像素，静止后仍存在；相机移动后的最终输出及恢复输出重新逐像素一致。这证实了上述滞回限制，原严格 `move-box` 暖历史对照判为失败，没有放宽容差。详细数据 `motion-control-differences.json`。正式脚本额外加入盒体移动后的切镜头，对双方都从新历史开始的结果做精确对照。

所有运行只出现此前已有的两条启动 `Condition failed`；城市三个既有材质编译警告与基线一致。没有新增本次 Shader、RDG 或 Python 运行错误。没有使用 Computer Use，没有保存用户资产。

最终无 TSR、保留 AO 历史的运动验证：`ToonAOCoverage-sm6-211211` 对照 `ToonAOCoverage-sm6-211411`，初始输出、盒体移动后双方切镜头重置历史、随后移动相机以及停止恢复，均在相同序列位置逐像素一致。`comparison.json` 记录 `control_max=0`；日志 `AOCoverageMotionFinal.log` / `AOCoverageMotionFinalControl.log`。这说明共同历史起点下没有边界裁剪误差，不能据此否认移动盒体时新区域与暖历史的已知差异，也不能替代 TSR 运动验收。
