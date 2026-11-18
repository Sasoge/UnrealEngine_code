# 盒体独立滤波的无效计算剔除

日期：2026-11-17。接续区域候选分块、完整着色范围剔除、共享风格历史复用（`8447730`）。

## 城市场景定位

这轮先测已保存的 `/Game/CartoonStreet/Levels/Level_Day`，没有改用户资产、材质或盒体配置。使用普通离屏 PIE 帧，不开 Computer Use，不用 HighResShot。测试中的组件绑定临时风格副本；原来共享同一资产的区域仍共享同一临时副本。

固定保存的编辑器相机：位置 `(-59.370069, -8122.702020, 175.015195)`，俯仰 `-14.000099`，偏航 `32707.019585`。RTX 4060 Laptop，SM6/D3D12，1920×1080 输出，TSR 67%，实际输入 1287×724。已保存场景有两个旧式 `OrderedOverlay` 盒体，此视角实际执行一个盒体主着色 Draw；这不是 128 个新区域的规模测试。

`profile_city_layers_editor.py` 分别关闭盒体 AO、反射风格、描边及全部盒体，三轮交错采样，确认对应 Pass 确实消失。第一轮定位的三轮中位数：盒体 AO 滤波约 1.59 ms，反射稳定约 0.72 ms，主着色约 0.33 ms，描边相关具名 Draw 约 0.16 ms。因此这轮先减少独立滤波中的无效工作。

**统计口径：**每个配置预热后在脚本 tick 110/150 采集 ProfileGPU；一次采样可能包含 PIE 绘制和显式 DrawFrame 的两个 ViewFamily，分别统计，不能当一帧相加。Graphics/Compute 分开报告，父 Pass 与子 Pass 不相加。先取配置内样本中位数，再取三轮中位数。这里只是指定 GPU Pass 的耗时，不是游戏帧时间或 FPS。关闭盒体也没有关掉原生光照导出，因此不是原版 UE 对照。

定位证据：`Project/test/Saved/Logs/city-layers-baseline.log`，`Project/test/Saved/Automation/ToonCityLayers-225316/layer-timings.json`。

## 反射：只过滤有接收需求的像素

原来 `DeferredToon Reflection Stabilization` 对全视图有效反射进行 5×5 滤波、GBuffer 读取和历史重投影，最后合成才通过 `ToonReflection` 网格/贴花遮罩排除反射。被排除的像素也支付了完整滤波成本。

新增 `r.Toon.DeferredVolumes.ReflectionReceiverCull`，默认 1，设为 0 可恢复全像素计算作为对照。

- 只在正常风格化合成、启用“仅保留 ToonReflection 组件的反射”、且接收标记数据可用时启用。
- 使用已有的 `DeferredToonReflectionReceiverAt`，同时读取网格标签和贴花覆盖；任何大于 0 的贴花透明度都保留完整处理，不能把半透明边缘粗暴截断。
- 保留接收区域周围一圈输入像素，供下一帧四点双线性历史采样使用。其余无接收需求的像素在读取 GBuffer/邻域之前退出。
- 跳过处仍写入无效历史 `alpha=-1` 和零几何数据，不能把新出现的接收区域接到陈旧分档上；新显露像素使用当前帧计算。
- 接收标记不可用或像素标记未知时保留原有回退，不错误剔除。
- 全屏反射诊断 83/84/85 保持原来的完整计算。覆盖策略加入 `ProviderFlags` 兼容性，切换诊断/正常输出或对照开关时重置反射历史。

没有减少反射滤波核、分档数量、历史权重或原生 Lumen 质量，没有改 Surface Cache/GI 输入，也没有新建 RT。当前仍绘制全屏目标并写必要的无效标记，只跳过昂贵部分。

一圈保护区不是反射命中点运动重建。大幅运动、贴花移动、新显露及标签改变时，仍可能失去部分历史支持并回到当前帧，这是保守行为；不能据静态对照声称已经消除了全部移动闪烁。

## AO：利用二值清理的恒等结果

新增 `r.Toon.DeferredVolumes.AOIdentityCull`，默认 1，设为 0 恢复逐像素完整邻域计算。

只改变 AO Stage 3/4 的执行工作量：

1. Stage 3 对暗集合做腐蚀，运算为邻域 `max`；中心已是 1 时，邻域和支持不足回退都只能得到 1，立即输出白色。
2. Stage 4 恢复有支持的核心后，还会与原始二值遮罩做 `max`，防止暗区扩大；原始遮罩是 1 时，最终结果必为 1，立即输出白色。

这不是调高阈值、缩小 AO 或减少采样质量。需要计算的像素保持原来的 3×3 邻域、表面一致性门限和孤立点清理。连续滤波、时域累计、暗部确认及历史格式没有变化；输出恒等，所以这个开关无需清除 AO 历史。

## 验证工具

- `profile_city_layers_editor.py`：城市场景各层消融；加 `-filterperf` 切换为 reference / AO 剔除 / 反射剔除 / 全开三轮配对。
- `analyze_city_layers.py LOG`：按每次 ViewFamily 分开解析 Graphics/Compute，检查全部轮次和负对照，输出各层耗时；AO 总数已包含 Stage 3/4，不能与清理子项再相加。
- `verify_filter_cull_editor.py`：普通 PIE、临时材质和几何、静态 SkyLight Cubemap、无 AA；SM5/SM6 验证 AO、带/不带标签的网格、贴花零/部分/全覆盖及孔洞、HardBands、TwoTone 和全屏诊断。
- 同一验证脚本增加 `-filtercontrol`，两相位都关闭优化。`check_filter_cull_images.py DIR --control CONTROL_DIR` 将开关两种路径分别与控制组相同序列位置逐像素比较，不放宽颜色容差。另检查 AO 黑白都非空、贴花覆盖存在部分透明，以及有反射/无反射负对照确实不同。

此前直接比较不同相位的 HardBands 贴花截图出现 14 个像素差异（最大 4/255）。全程旧路径控制组同样出现这些差异；相同序列位置比较为 0，不能把序列差异当剔除误差，也不能通过放宽阈值掩盖问题。

## 后续边界

独立 AO 连续滤波和时域 Pass 仍是全视图处理，反射 RT 分配/写入也保留。下一步若按区域或分块缩小这些 Pass，必须同时设计滤波邻域扩展、新覆盖历史失效、跨区域共享和诊断回退；不能直接拿主着色的像素归属遮罩截断滤波。距离细节控制继续独立设计，不靠降低当前近景质量来制造优化收益。

## 本次实测与验证结果

最终版本包含一圈反射历史保护区。与两个优化开关均为 0 的路径配对，三轮中位数如下；AO 清理是 AO 滤波总数的子项，不重复累加。

| GPU 工作 | 原路径 | 两项剔除开启 |
|---|---:|---:|
| 盒体 AO 滤波全部阶段 | 1.580 ms | 1.403 ms |
| 其中 Stage 3/4 二值清理 | 0.265 ms | 0.097 ms |
| 盒体反射稳定 | 0.717 ms | 0.584 ms |
| AO 全部阶段 + 反射稳定 | 2.297 ms | 1.987 ms |

两项合计节省约 **0.31 ms（13.5%）**。各自开启的负对照也确认：仅开 AO 剔除时，清理约 0.096 ms、反射仍约 0.715 ms；仅开反射剔除时，反射约 0.594 ms、AO 清理仍约 0.265 ms。这里没有通过改阈值、减少分档或降低 Lumen 质量获得收益。

最终性能证据：`Project/test/Saved/Logs/city-filter-cull-final-perf.log`，`Project/test/Saved/Automation/ToonCityLayers-234319/layer-timings.json`。保存的 reference / optimized 城市截图作为 Lumen+TSR 运行检查；两阶段时域相位不同，未声称它们逐像素相同或城市移动画质已经完整验收。包含 Lumen/TSR 的整图队列时间波动明显，不能把它们的差值归因于本改动。

- `UnrealEditor Win64 Development` 构建成功；`Engine.DeferredToon` 五项测试全部通过，日志 `filter-cull-unit.log`。
- SM5/D3D11：主验证 `ToonFilterCull-sm5-232701`，全程原路径控制组 `ToonFilterCull-sm5-233209`。
- SM6/D3D12：主验证 `ToonFilterCull-sm6-233646`，控制组 `ToonFilterCull-sm6-234012`。
- 上述目录均位于 `Project/test/Saved/Automation/`。每个平台 10 组、20 张主验证截图，相同序列位置与控制组**逐像素一致**，详见各主验证目录 `comparison.json`。检查器也通过非空 AO、贴花部分透明、有/无反射负对照。
- Python 脚本语法检查及 `git diff --check` 通过。测试日志仍只有原先两条启动 `Condition failed`；城市启动的三个既有材质编译警告也与基线一致，没有新增本次滤波 Shader 或运行脚本错误。
- 未保存用户关卡/材质，未启动 Computer Use，未增加组件界面参数。

## 2026-11-18 后续

连续 AO 滤波及历史处理已加入保守范围裁剪，见 [AO 范围裁剪记录](deferred-toon-ao-coverage-culling.md)。上文的全视图限制是本阶段基线，不代表后续实现；原尺寸 RT 和 Stage 0 全视图种子仍保留。
