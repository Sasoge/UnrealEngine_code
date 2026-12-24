# 关闭 Lumen 后，Toon 盒体的 GPU 时间花在哪儿？

> 本文记录 2026-12-24 的性能基线。旧 Lumen 接触暗块实验已移除，当前 AO 调度与耗时见[帧流程第 4 节](deferred-toon-frame-walkthrough.md)。
2026-12-24 · `Level_Day_Kogecha` · 基线 `cd289f2` → 优化版 `bc20b7c`

[一帧的渲染流程](deferred-toon-frame-walkthrough.md) · [盒体合批](deferred-toon-volume-batching.md) · [区域着色](deferred-toon-region-shading-architecture.md)

**收益最大的一步是简化首批输入。** 首批没有上一批，却要先创建三张图、填入常量，再把它们读回来。把这一步移到着色器并复用原始场景色，三个机位分别省下 0.125、0.146、0.137 ms。四项优化合计每帧节省 0.178～0.273 ms。没有调低画质、改变关卡配色或关闭描边。

## 1. 先看收益有多大

下表单位均为 ms。盒体小计包括主绘制和为它准备的三次初始清空。整帧取 GPU 图形队列 `Frame` 事件。两列分别统计，不能把整帧差值全部归给盒体。

| 机位 | 盒体中位数 | 节省 | 盒体 P95 | 整帧中位数 | 整帧降幅 |
|---|---:|---:|---:|---:|---:|
| 商店 | 1.826 → 1.649 | 0.178（9.7%） | 2.157 → 1.929 | 15.978 → 15.745 | 1.46% |
| 街道 | 1.821 → 1.602 | 0.219（12.0%） | 2.177 → 1.960 | 16.012 → 15.799 | 1.33% |
| 俯视 | 1.993 → 1.720 | 0.273（13.7%） | 2.341 → 1.997 | 16.828 → 16.532 | 1.76% |

**为什么体感提升有限？** 以街道为例，盒体原来只占整帧约 11.4%。这里省下 12%，折合整帧约 1.37%。另外，独立 Toon AO 仍要 1.313 ms。即使盒体少读几张光照图，上游生成和滤波的开销仍然存在。

### 按实际测试顺序拆开看

每列是该次运行的盒体中位数，括号内为相对上一列的降幅，使用未舍入值计算。

| 机位 | `baseline` | `firstpass` | `p0` | `p1` 最终版 |
|---|---:|---:|---:|---:|
| 商店 | 1.826 | 1.701（−0.125） | 1.664（−0.037） | 1.649（−0.015） |
| 街道 | 1.821 | 1.675（−0.146） | 1.625（−0.050） | 1.602（−0.024） |
| 俯视 | 1.993 | 1.857（−0.137） | 1.768（−0.088） | 1.720（−0.048） |

**测试标签和任务优先级有一处错位。** `firstpass` 同时改了首批描边和原始场景色复用。`p0` 又同时加入区域共享和按距离跳过输入。`p1` 最后加入盒体内重复计算消除和零强度分支。俯视第二步收益最大，符合远景可以跳过更多输入的预期，但现有数据无法单独算出 Quad 指令或距离分支各省多少。商店最后一步的差值只有 0.015 ms，与同一版本前后两段中位数的差值相近，单项收益还需交错复测。

## 2. 四项改动，哪些条件不能省

### P0 · 首批直接写空描边

旧版为首批创建并清空 `OutlineInitial`、`OutlineLayersInitial`、`OutlineTextureInitial`。三次清空合计的中位数分别是 0.087、0.103、0.088 ms。首批只需要知道“当前还没有任何盒体写入描边”，可直接用常量表示。

| 时点 | 场景颜色 | 描边特征 / 光照层 / 纹理标签 |
|---|---|---|
| 首批开始 | 复用 `OriginalSceneColor` | 0 / −1 / −1 |
| 后续批次开始 | 接上一批颜色，扣除原生光照仍取合成前的原图 | 读取上一批的三张实际输出 |
| 本批无覆盖 | 沿用输入颜色 | 保留进入本批时的值 |

**容易写错的地方**是提前返回。初始化或继承描边必须早于 `ShadingMask == 0`，否则未覆盖区可能丢线。层标签用 −1 表示无效，0 可以是有效档位。实际输出附件仍保留清空，保护视口之外的像素。本轮只去掉三张初始输入，继续保留后续的描边提取、稳定和上墨。

源码入口为 [DrawVolumes 的绑定](../Engine/Source/Runtime/Renderer/Private/PostProcess/PostProcessDeferredToonVolumes.cpp#L890) 和 [MainPS 的初始化](../Engine/Shaders/Private/PostProcessDeferredToonVolumes.usf#L1843)。

### P0 · 四个相邻像素共享区域编号

一个 2×2 像素组跨过两种风格的边界时，四个像素需要知道组内出现过哪些风格，才能保留纹理导数所需的邻居。过去每个像素都显式读四点，进入盒体后还会再读中心区域。

现在 DXC SM6 路径每个像素读取自己的 `RegionSelection`，用 `QuadReadAcrossX`、`QuadReadAcrossY`、`QuadReadAcrossDiagonal` 交换另外三个归属编号。**共享的是哪些风格需要执行，覆盖率和距离权重仍按各自像素计算。** SM5 等路径显式读四点并保留中心值。两种路径都限制在当前视口边界内，避免奇数宽高或偏移视口误读邻区。

源码入口为 [RegionQuadShadingMask](../Engine/Shaders/Private/PostProcessDeferredToonVolumes.usf#L1798)。纹理读取次数减少的比例不能直接换算成显存带宽或 GPU 耗时降幅。

### P1 · 有需要的像素才读取近景输入

| 像素所在档位 | 近景专用输入 | 细杆结构查询 |
|---|---|---|
| 近景或仍有近景权重的过渡带 | 读取 | 保留 |
| 只有中景，或中景向远景过渡 | 跳过 | 保留 |
| 纯远景、剪影 | 跳过 | 常规输出跳过 |

近景专用输入包括间接漫反射、环境镜面反射、天空及 Lumen 的 AO 前颜色、反射贴花遮罩，还有后续批次需要的原始场景色。按权重判断可以避免切换档位时突然变色。混有顺序叠加项的批次保留完整输入，结构调试也保留查询。中景仍需要结构信息来稳定细杆的受光表现。

源码入口为 [NeedsNear 与 NeedsStructure](../Engine/Shaders/Private/PostProcessDeferredToonVolumes.usf#L1874)。

### P1 · 去掉重复计算，保留原生光照扣除

UV 和视深每批计算后传给各盒体。区域模式已经算出覆盖率，直接复用。顺序叠加仍计算边缘抗锯齿和衰减，局部纹理映射仍要计算盒体坐标。

关卡日志里，两个共享配置的盒体把间接漫反射覆盖强度设为 0，另两个本地盒体为 0.035。不能整关关闭这项计算。以单通道、其他光照权重为 1、间接光输入有效为例，假设剩余颜色是 0.30，其中有 0.08 来自原生间接光。

- **开启覆盖，强度为 0**。先扣除 0.08，留下 0.22。跳过颜色恢复、分档、调色、写间接光标签及加回。直接漫反射仍接受 AO。
- **关闭覆盖**。保留原生间接光路径。若没有额外遮蔽，结果仍为 0.30。把两种状态混用会让原本应该压暗的地方漏光。

源码入口为 [覆盖率与局部坐标](../Engine/Shaders/Private/PostProcessDeferredToonVolumes.usf#L1093) 和 [间接漫反射的扣除与加回](../Engine/Shaders/Private/PostProcessDeferredToonVolumes.usf#L1655)。

## 3. 画面有没有变？

| 检查 | 观察结果 | 能说明什么 |
|---|---|---|
| 关闭 AA，比较三机位的 GPU 输出 | 区域选择、盒体 HDR 输出和三张描边图共 15 对，差异像素均为 0 | 这三个静态样本的主着色和描边数据一致 |
| 商店强制每批 2 项、关闭合批、调试视图 22 | 各自对比同设置的旧版，最终 RGB 差异均为 0 | 首批初始化后，多批次传递和调试输出正常 |
| 三机位开启 TSR | 商店、街道、俯视分别有 445、12、952 个像素变化。全图平均绝对差均低于 0.0002，最大单通道差分别为 12、1、44，按 0～255 计 | 整体差异很小，仍需留意局部像素 |
| 独立区域与间接光测试 | D3D11 SM5、D3D12 SM6 各通过 19 组区域对照，另有 9 组 TSR 对照和间接光二分测试通过 | 覆盖混合模式、移动镜头、偏移视口和缩放等情况 |

有一个细节值得保留。关闭 AA 的商店和俯视机位，上游 `SceneColor` 分别已有 2 和 15 个像素不同。因此应逐层定位差异，不能只看最终截图就判断改动发生在哪一层。

### 待复核的 Lumen AO 专项检查

额外开启 Lumen，测试 AO 是否误压暗非漫反射分量。原检查要求暗区内部的 RGB 平均绝对差小于 3，数值范围为 0～255。该测试独立于关闭 Lumen 的性能采样。

| 版本 | 两次采样的 AO 强度 | 暗区像素 | 平均绝对差 |
|---|---|---:|---:|
| 重新编译的基线 | 0 → 1 | 1,811 | 10.73 |
| 优化版 | 0 → 1 | 1,781 | 10.90 |
| 优化版，同设置重复拍摄 | 0 → 0 | 1,873 | 11.37 |

**结论仍未确定。** 旧版也超限，连两次都不启用 AO 的对照也超限。不同帧的光照输入和暗区样本有波动，现有测试不足以证明或排除误伤。保留原阈值。下次应冻结同一帧的原生光照、深度与遮罩，用相同像素集合分别合成 AO 强度 0 和 1，先验证 0 对 0 的误差，再判断 0 对 1。

相关脚本见 [区域着色用例](../Tests/DeferredToon/verify_region_shading_editor.py)、[区域图像检查](../Tests/DeferredToon/check_region_shading_images.py)、[间接光检查](../Tests/DeferredToon/check_indirect_two_tone_images.py) 和 [AO 合成检查](../Tests/DeferredToon/check_ao_composite_order_images.py#L67)。

## 4. 如何复测

### 机位与运行环境

Windows 11，RTX 4060 Laptop，UnrealEditor Win64 Development，D3D12 SM6。用离屏 PIE 打开 `/Game/CartoonStreet/Levels/Level_Day_Kogecha`，隐藏玩家角色，用 `CameraActor3` 依次定位，关闭固定宽高比。各机位水平视场角 90°，滚转 0°。坐标单位为 cm。

| 机位 | X, Y, Z | 俯仰, 偏航 | 测量段主绘制 |
|---|---|---|---|
| 商店 `shop` | 319.948135, −4360.346902, 241.848799 | 20.2°, −52.2° | 1 批 × 3 项 |
| 街道 `street` | −50.754294, −8270.40126, 108.303913 | 12.2°, −35.2° | 1 批 × 2 项 |
| 俯视 `skyline` | 900, −7200, 1470 | −31°, 90° | 1 批 × 3 项 |

输出 2564×1344，实际着色 1585×831。以下是测量时的关键设置，仅用于复测。不要将旧报告的 446 帧或全屏编辑器帧率混入这次离屏比较。

```ini
r.AntiAliasingMethod 4
r.ScreenPercentage 61.8
r.TSR.History.ScreenPercentage 100
ShowFlag.MotionBlur 0
r.DynamicGlobalIlluminationMethod 0
r.Lumen.DiffuseIndirect.Allow 0
r.Lumen.Reflections.Allow 0
r.ReflectionMethod 2
r.SSR.Quality 3
r.DistanceFieldAO 0
r.AmbientOcclusionLevels -1
r.Toon.DeferredVolumes.AOFilterRadius 8
r.RDG.Events 3
r.VSync 0
t.MaxFPS 120
```

### 采样与复算

1. 用同一份项目资产和配置分别运行两个代码版本。用 `-trace=gpu,frame,bookmark` 采集。要看本轮改动，可在引擎根目录执行 `git diff cd289f2 bc20b7c -- Engine/Shaders/Private/PostProcessDeferredToonVolumes.usf Engine/Source/Runtime/Renderer/Private/PostProcess/PostProcessDeferredToonVolumes.cpp`。顺序为商店 → 街道 → 俯视 → 俯视 → 街道 → 商店。切换时临时将 TSR 历史比例设为 120%，等 12 帧再还原为 100%，用来标记测量段。
2. 每段 190 帧，丢弃前 80 帧和最后 10 帧，每机位留下 2 × 100 帧。四个版本合计 2,400 帧。确认每帧只有一次 `DeferredToonVolumes Batch xN RegionCull Structure`。将来若变为多批，先合计该帧所有主绘制事件。
3. 每帧先算 `total = batch + initial`。`initial` 仅含 `OutlineInitial`、`OutlineLayersInitial`、`OutlineTextureInitial` 三次清空，优化后为 0。再对各机位的 200 个 `total` 分别求中位数和 P95。各项中位数直接相加会引入误差。
4. `clear` 为保留的输出清空，`ao` 为独立 AO，均另列。`pp` 是包含多个子阶段的后处理父事件，不能再加到盒体耗时里。分辨率、批次数和开关不一致时先分组，再比较。
5. 计时结束后单独拍图。关闭 AA，用 `r.DumpGPU.Root DeferredToonVolumes*` 和 `DumpGPU` 抓有效视口。另在商店分别测试 `r.Toon.DeferredVolumes.BatchSize 2`、`r.Toon.DeferredVolumes.BatchVolumes 0` 和 `r.Toon.DeferredVolumes.DebugView 22`，每次只改一项。

本机采集目录为 `D:/Codex/2026-12-24/p0p1/`。`timings.csv` 为统计表，`frames.csv` 为逐帧数据，`parity.csv` 为图像差异，`ao-diagnostic.csv` 为 AO 对照。每个版本目录下保留 `probe.py`、`run.log` 和 `run.utrace`。`firstpass` 和 `p0` 是实验标签，Git 对照使用基线与最终版。原始采集文件保存在仓库外。

## 5. 下一轮先测什么

**下一轮优先测 Toon AO 的两次空间滤波。** 从最终版 `p1_detail.csv` 重新提取 600 帧，每帧的六个事件与 `frames.csv` 的 AO 合计逐帧相符。这是在关闭 Lumen 的相同机位测得的 Toon AO 开销，不能用来估算 Lumen 短程 AO 的开销。

| 机位 | 提取输入 0 | 横纵滤波 1 × 2 | 重投影与判档 6 | 清理 3 | 确认与历史 5 | AO 合计 | 滤波占比 |
|---|---:|---:|---:|---:|---:|---:|---:|
| 商店 | 0.106 | **0.546** | 0.290 | 0.040 | 0.158 | 1.141 | 47.8% |
| 街道 | 0.125 | **0.628** | 0.331 | 0.046 | 0.179 | 1.313 | 47.8% |
| 俯视 | 0.143 | **0.710** | 0.381 | 0.053 | 0.210 | 1.508 | 47.0% |

表头数字对应 `DeferredToon AO Stage`。单位为 ms。两次 Stage 1 先逐帧相加再取中位数，占比用该中位数除以 AO 合计中位数。分项各自取中位数，直接相加可能与合计稍有差异。逐帧数据见同一采集目录的 `ao-stages-p1.csv`。

**复测建议。** 保持输出分辨率与时域设置不变，先交错测试滤波半径 8 和 4。对比 Stage 1、AO 合计和整帧的中位数与 P95，同时检查墙角漏光、接触阴影断裂和移动时闪烁。[半径 0 会同时跳过空间滤波和后续历史处理](../Engine/Source/Runtime/Renderer/Private/PostProcess/PostProcessDeferredToonVolumes.cpp#L270)，只能作为整段旁路对照。表中的 0.546～0.710 ms 是两次滤波的现有耗时，实际可节省多少仍需复测。

如果接下来追查盒体收益，固定首批优化，分别只开区域共享、只开距离跳过、两项都开、两项都关。这样才能区分两种改动的收益及其相互影响。
