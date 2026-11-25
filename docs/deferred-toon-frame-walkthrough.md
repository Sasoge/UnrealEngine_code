# Level_Day 的一帧怎样渲染

**渲染基线：`e718a1e`，2026-11-25。** 主视图使用桌面延迟渲染、Lumen 和 TSR。以下以便利店旁的圆形道路镜为例，从上一帧留下的数据讲到这一帧呈现。关卡有 11 个 Toon 盒体，此机位的 GPU 抓帧出现 8 个候选区域、2 批主着色、2 组实时 AO 历史和 1 次倒影稳定化。这个数量会随相机、设置和历史兼容性变化。

## 1. 先看一帧的依赖关系

```mermaid
flowchart TD
    V["相机、场景代理、盒体和距离配置"] --> B["深度、速度、GBuffer、材质标记"]
    B --> L["原生光照、阴影、Lumen GI 和反射"]
    B --> R["区域筛选 → 像素归属、权重、距离档"]
    L --> S["原生 HDR SceneColor 和分量纹理"]
    S --> A["实时 AO 空间滤波、二分与确认"]
    S --> F["倒影过滤与分档稳定"]
    H["上一帧各自的有效历史"] --> A
    H --> F
    R --> C["按区域分批着色"]
    A --> C
    F --> C
    S --> C
    C --> T["TSR 重建场景颜色"]
    C --> O["提取描边、稳定遮罩、生成墨色输入"]
    H --> O
    O --> I["TSR 重建独立墨色与覆盖"]
    T --> P["运动模糊、Bloom、色调映射等后处理"]
    P --> E["FinalInk → 输出画面"]
    I --> E
```

箭头表示数据依赖。GPU 可以让图形队列和异步计算队列重叠。盒体的准备工作还会穿插在各批绘制之间。例如这次抓帧里，第二组 AO 的确认在第一批盒体画完后才执行。读图时用依赖找输入，用 GPU 事件看这次实际顺序。

## 2. 从相机到原生光照

| 阶段 | 本帧读取和生成什么 | 对画面有什么影响 |
|---|---|---|
| 建立视图 | 游戏线程上的盒体、共享着色资产和关卡距离组件提供配置。渲染线程使用场景代理和当前视图的数据，包括相机变换、视口和历史状态 | 一个盒体可以决定风格归属；同一栋楼的近端和远端可以处于不同距离档 |
| 可见表面、深度和 Base Pass | 可见几何写深度、材质底色、世界法线、粗糙度等 GBuffer 数据；运动矢量供后续时域阶段使用。Toon 另行导出材质自发光和表面标记 | 底色中的砖缝、亚像素栏杆在这一步已可出现。标记同时区分材质 AO、倒影接收和花叶聚簇描边 |
| 阴影、直接光 | 原生阴影和延迟逐灯着色产生照明。Toon 从相应路径取得有效直接漫反射、受光响应、直接高光和阴影通道等数据 | 受光墙面与背光墙面可进入不同色档；投影、直接高光和环境倒影各有来源 |
| 间接光与反射 | Lumen 更新场景照明，屏幕探针收集间接光，反射路径生成环境镜面结果。合成阶段导出间接漫反射、环境镜面反射、支持路径上的遮蔽前漫反射与 AO 可见度 | 原生 SceneColor 已有光照。道路镜使用不透明反射材质；这次关卡核查未发现为它单独拍摄街景的 Scene Capture |
| 贴花反射标记 | 有标记的贴花可另写接收遮罩，与网格接收标记共同决定哪些像素允许风格化倒影 | 水渍的透明孔洞和部分覆盖要保留。道路镜抓帧显示 `TaggedDecalReceivers (0)`，评估贴花水面的成本需另取水面机位 |

**材质 AO 与实时 AO 的数据路径不同。** 材质 AO 来自 Base Pass 的材质输入，当前实现从 `ToonEmissive.a` 解码。其符号还标记反射接收，绝对值的区间区分聚簇描边；读取方要使用现有解码函数。独立材质 AO 可影响漫反射及直接高光。二分实时 AO 优先读取有效的 Lumen 短程 AO，可回退到天光综合遮蔽，作用于直接及间接漫反射。本文按帧计时的 13 个 AO 事件属于这条实时路径。[表面标记编码](../Engine/Shaders/Private/DeferredToonSurfaceMetadata.ush) · [直接光导出](../Engine/Shaders/Private/DeferredLightPixelShaders.usf) · [间接光合成](../Engine/Shaders/Private/DiffuseIndirectComposite.usf) · [天光与反射路径](../Engine/Shaders/Private/ReflectionEnvironmentPixelShader.usf)

## 3. 盒体选中哪个像素，以多少细节着色

1. **按视图筛盒体。** 普通输出下先考虑启用状态、权重、可见范围和数量上限。区域划分模式合并同一共享风格的覆盖，重叠的不同风格按优先级选取；旧的顺序叠加模式仍走对应路径。关卡里的 Actor 数、这一帧的候选区域数、着色批次数是三个不同的计数。
2. **按 16×16 像素建立候选。** 从深度重建可见表面的世界位置，为每块生成可能相交的区域列表。像素只精查本块候选，再根据盒体坐标、羽化、优先级和覆盖样本写入 `RegionSelection`。硬边重叠时补足覆盖，避免同风格区域之间漏出一条原生场景亮线。
3. **用相机到表面的距离选档。** 关卡距离组件绑定 `/Game/CartoonStreet/Toon/DA_CityDistanceLOD`。自动模式下，有效资产提供三个距离分界；着色器用世界空间中相机与该像素表面的直线距离比较。深度用来重建位置。资产界面单位是米，渲染端使用厘米。资产类默认起点为 15、40、80 米，调关卡时以资产实例值为准。
4. **批量合成。** 本机 SM6 路径中连续最多四个条目合成一批。本次为两次 `Batch x4 RegionCull`。每批读取前一批的颜色，计算原生光照分量的扣除时使用本轮盒体处理之前保存的 `OriginalSceneColor`。这样多个盒体可以连续合成，原始能量基准一致。区域归属还可跳过不需要完整着色的像素组，纹理采样保留计算导数所需的邻近像素。

| 档位 | 当前直接光调色模式的可见结果 |
|---|---|
| 近景 | 按风格配置使用直接漫反射、阴影纹理、实时及材质 AO、直接高光、间接光、环境倒影和描边 |
| 中景 | 简化为直接光色块，在该输出模式下保留直接高光，省去近景的阴影纹理等细节 |
| 远景 | 直接漫反射走远景过滤，概括细碎色块，保留受光与背光区别；轮廓按远景规则筛选 |
| 最远剪影 | 使用距离资产的剪影色按区域权重覆盖场景，压掉内部着色特征；外形由可见几何与背景交界给出 |

远处像素选择简化路径后，前面的几何、原生光照以及同帧近景所需的共享预处理仍可能发生。判断一次 LOD 优化时，同时看档位预览、盒体主着色和上游事件。[距离资产和组件](../Engine/Source/Runtime/Engine/Classes/Engine/DeferredToonDistanceProfile.h) · [区域选择着色器](../Engine/Shaders/Private/DeferredToonRegions.usf) · [完整与简化着色分支](../Engine/Shaders/Private/PostProcessDeferredToonVolumes.usf)

## 4. 实时 AO 如何得到稳定黑块

上一帧留下连续可见度、历史年龄、二分遮罩、连续暗帧计数和几何验证数据。以当前机位为例，11 个盒体中一个阈值是 0.6，其余十个为 0.7。GPU 实际执行 **3 个公共阶段 + 2 组 × 5 个阶段 = 13 次**。下表耗时按同名阶段在一帧内求和，再取六帧中位数。

| GPU 事件与次数 | 输入 → 输出 | ms |
|---|---|---:|
| Stage 0 ×1 | 选择有效 AO 来源，提取可见度，写几何法线、来源及初始统计量 | 0.155 |
| Stage 1 ×2 | 横向再纵向过滤可见度，利用几何一致性保住墙角和遮挡边界 | 0.711 |
| Stage 6 ×2 | 每组从深度与运动矢量重投影，验证最多四个上一帧采样。有效时按当前邻域限制历史，输出稳定可见度、年龄及本帧复用的历史判定 | 0.683 |
| Stage 2 ×2 | 每组用自己的阈值产生亮暗遮罩。可见度 0.65 在阈值 0.6 下为亮、在 0.7 下为暗 | 0.149 |
| Stage 3、4 各 ×2 | 先收缩暗块去掉孤立黑点，再恢复有同表面邻域支撑的暗块 | 0.307 |
| Stage 5 ×2 | 读取 Stage 6 的判定与清理后的遮罩，按滞回、邻域支撑及连续暗帧数确认结果，写入下一帧历史 | 0.408 |

`e718a1e` 把 Stage 5 需要的旧亮暗状态、暗帧数或拒绝原因放进原有 RG16F 临时纹理，和历史年龄一起传给 Stage 5；这张临时纹理到本帧结束即可回收。两组阈值保留各自的历史。改动前后 Stage 6 与 5 合计中位数从 1.34 降到 1.09 ms。整个 AO 链本次为 **2.43 ms**。整链取每帧总和的中位数，和各行中位数之和可能略有差别。

AO 按盒体投影范围的并集和滤波、历史保护边缘限制部分工作。大盒体覆盖全屏时，这项裁剪的收益有限。若想继续合并不同阈值的计算，要分别验证连续可见度历史与离散暗块历史的有效范围、首次进入区域、遮挡解除和切镜头行为。[AO 阶段调度与历史复用](../Engine/Source/Runtime/Renderer/Private/PostProcess/PostProcessDeferredToonVolumes.cpp) · [AO 着色器](../Engine/Shaders/Private/DeferredToonAOFilter.usf) · [各阶段的有效矩形](../Engine/Source/Runtime/Renderer/Private/PostProcess/DeferredToonAOViewport.h)

## 5. 圆镜、水面与最终颜色

**倒影先有原生图像，再做风格化。** `ToonIndirectSpecular` 提供环境镜面颜色和有效性。五档模式对倒影作邻域过滤，保留色相，再对亮度分档。稳定化用历史、表面几何及运动判断何时可以沿用旧档、何时应接受新的明暗。五档表示五个可选亮度，不会产生五次反射追踪。参数和有效历史兼容的区域可以共用一次结果。

启用仅标签反射时，接收标记与贴花遮罩生成另一套 16×16 分块。计算保留相邻一像素的历史采样边界，空块跳过稳定化绘制。它和第 3 节的区域候选分块回答不同的问题：前者筛选哪里需要倒影历史，后者筛选哪里可能属于哪个盒体。这个机位的倒影分块加稳定化约 **0.35 ms**；原生 `LumenReflections` 仍另有成本。全屏倒影诊断和未限制接收者的模式可走全视口路径。[倒影分档](../Engine/Shaders/Private/DeferredToonReflectionStyle.ush) · [历史兼容与分块调度](../Engine/Source/Runtime/Renderer/Private/PostProcess/DeferredToonReflectionStabilization.cpp)

**近景合成时，直接漫反射按受光响应调色。** 在“直接光调色”模式，着色器从原始 HDR 颜色中扣出将被独立加工的原生分量，限制在可用的剩余能量内，再按设定加入处理后的漫反射、高光、倒影及自发光。实时 AO 衰减漫反射，材质 AO 还可衰减直接高光；环境倒影和自发光有各自的合成路径。只有被接收遮罩允许的倒影才加回。最后按盒体覆盖权重与当前场景混合。改变扣除或加回顺序时，重点检查重叠区重复加光、未标记墙面漏反射及间接漫反射强度为零时的 AO。[主合成着色器](../Engine/Shaders/Private/PostProcessDeferredToonVolumes.usf)

## 6. 描边、TSR 和跨帧数据

主着色除 HDR 颜色外，还按需输出描边特征、光照层标签和纹理边界。描边阶段结合深度差、归属、距离档和这些特征，先提边，再按几何与当前边缘支撑稳定覆盖。花叶材质的聚簇标记参与内部边界筛选。当前 TSR 延后上墨路径中，`Outline Composite` 产出独立墨色输入；TSR 重建场景颜色，也在自身历史更新阶段重建墨色与覆盖。常规后处理中进行 Bloom、色调映射等，最后 `DeferredToon FinalInk` 将重建的墨色合成到输出画面。这个顺序同时关系到线的黑度和亚像素稳定性。[主后处理顺序](../Engine/Source/Runtime/Renderer/Private/PostProcess/PostProcessing.cpp) · [描边各阶段](../Engine/Source/Runtime/Renderer/Private/PostProcess/DeferredToonOutline.cpp) · [TSR 墨色重建](../Engine/Shaders/Private/TemporalSuperResolution/TSRUpdateHistory.usf)

| 谁保留历史 | 第 N 帧交给第 N+1 帧的内容 | 读历史时重点检查 |
|---|---|---|
| Toon AO | 共享前帧几何；每个兼容组的确认遮罩、连续可见度、历史年龄、暗帧计数和有效矩形 | 来源、阈值、滤波参数、视口、运动、法线和表面距离；拒绝后从当前观测重建 |
| Toon 倒影 | 分档状态及几何历史；兼容区域可引用同一份 | 反射模式、分档与稳定参数、接收范围、视口及几何匹配；新露出的水面不能沿用背景的档位 |
| Toon 描边 | 稳定遮罩、几何、特征与设置标识 | 帧是否连续、设置与视口是否匹配、重投影位置还有没有当前边缘支撑 |
| TSR | TSR 自己的颜色历史；延后上墨启用时另存墨色历史及设置标识 | 相机切换、视口或历史尺寸、墨色设置和历史拒绝；颜色与墨色归属要随同一运动移动 |

`RegionSelection`、候选分块、AO 空间滤波中间量和盒体批次颜色都是本帧产物。只有显式提取到视图历史的数据才进入后续帧。给模块加缓存时，需要同时写明**谁可以共享、哪些像素有效、何时失效**。[视图历史结构](../Engine/Source/Runtime/Renderer/Private/SceneRendering.h) · [TSR 历史保存](../Engine/Source/Runtime/Renderer/Private/PostProcess/TemporalSuperResolution.cpp)

## 7. 道路镜性能基线与复测

**采样条件。** `/Game/CartoonStreet/Levels/Level_Day`，独立游戏进程，DX12、SM6、RTX 4060 Laptop GPU、i7-13700H；关闭垂直同步和动态分辨率。输出 2560×1440，TSR 67%，有效内部分辨率 1716×965，部分纹理按 1716×968 对齐分配。普通画面 CSV 第 120–238 帧的整帧中位数 **19.66 ms（约 50.9 FPS）**，P95 **21.15 ms**，GPUTime 中位数 **19.20 ms**。60 FPS 的预算为 16.67 ms，该机位还差约 3.0 ms。

| GPU 事件或阶段 | 队列 | 本帧执行情况 | GPU 时间中位数 |
|---|---|---|---:|
| BasePass / ShadowDepths | Graphics | 两个独立父事件 | 0.70 / 0.65 ms |
| LumenSceneLighting / LumenScreenProbeGather | Compute | Lumen 场景光照 / 屏幕探针 | 1.43 / 3.35 ms |
| LumenReflections | Graphics | 原生环境反射 | 1.17 ms |
| Region Tile Candidates / Region Selection | Graphics | 8 个区域 | 0.19 / 0.22 ms |
| DeferredToon AO | Graphics | 13 次，见第 4 节 | 2.43 ms |
| Reflection Receiver Tiles / Stabilization | Graphics | 各 1 次 | 0.03 / 0.32 ms |
| DeferredToonVolumes Batch x4 | Graphics | 2 次合计 | 1.01 ms |
| Outline Edges / Stabilize / Composite | Graphics | 各 1 次 | 0.35 / 0.20 / 0.05 ms |
| TemporalSuperResolution | Graphics / Compute | 分别统计两条队列 | 4.54 / 1.71 ms |
| Tonemap / DeferredToon FinalInk | Graphics | 输出分辨率 | 0.18 / 0.14 ms |

取样来自 `ao-reproject-new.log` 的 GPU 帧 279、310、343、374、408、439。同名 Toon 绘制按独占时间在各帧内先求和，再取中位数；UE 父事件使用包含子项的时间。表中只列主要事件，纹理清理、其他渲染阶段以及队列重叠都会影响整帧。**不能把两条队列相加，也不能把表中数字再加到 PostProcessing 父事件上。** 本机原始日志在 `%TEMP%/city-silhouette-v1/`，逐帧 CSV 在 `Project/test/Saved/Profiling/CSV/`；这些本机产物可能清理，基线数值已保存在本文。

### 怎样复现同一机位

1. 用上述关卡启动独立游戏。控制台依次执行以下命令，确认调试窗口已退出临时预览。记录硬件、版本、屏幕百分比和实际渲染尺寸。编辑器窗口、PIE 与独立游戏分别记录。
2. 固定机位后让历史预热，先以 `csvprofile start` / `csvprofile stop` 采集普通画面的连续帧；再开 GPU 事件，多次执行 `ProfileGPU` 并取中位数。退出对照测试后恢复临时开关。若要测试冷启动或移动，要另标相机路径和历史状态。
3. 同样设置跑旧版和新版。先比较目标 Pass，再比较 FrameTime、GPUTime、P95；将视觉对照放在单独一段运行，防止调试模式改变裁剪范围或合成路径。

```text
r.SetRes 2560x1440w
Toon.Test.ViewportSize 2560 1440
r.VSync 0
t.MaxFPS 0
r.DynamicRes.OperationMode 0
r.ScreenPercentage 67
r.AntiAliasingMethod 4
r.LockView 467 -4245 154 40 -79 0
```

`Toon.Test.ViewportSize` 来自本工程编辑器测试模块。本次用源码版 `UnrealEditor.exe -game -RenderOffscreen -ForceRes -ResX=2560 -ResY=1440 -d3d12 -sm6` 运行。打包版本可在游戏设置中指定输出分辨率，并从 TSR 事件名核对实际输入、输出尺寸。[测试视口命令](../Engine/Source/Editor/DetailCustomizations/Private/Tests/DeferredToonAOTemporalCapture.cpp)

GPU 抓帧使用 `r.ProfileGPU.ShowUI 0`、`r.RDG.Events 3`、`r.EmitDrawEvents 1`，然后执行 `ProfileGPU`。测普通帧时间时恢复 `r.EmitDrawEvents 0`。此前 AO 遮罩回归的第二个机位为 `r.LockView 495 -4230 165 37 -71 0`。用调试面板切换视图时，以下数字使用面板的公开编号。[调试视图编号表](../Engine/Source/Runtime/Engine/Public/DeferredToonDebugViews.h)

## 8. 改动后怎样判断

| 要改什么 | 性能上看什么 | 画面上如何对照 |
|---|---|---|
| 盒体筛选、优先级、距离档 | 候选区域数、Region Selection、批数与主着色总时间；分别测大盒体全覆盖和多个小区域 | 用 `r.Toon.DeferredVolumes.RegionDetailDebug 1` 看实际档位，恢复 0。俯视城市、跨盒体接缝、沿同一栋楼前后移动，检查漏色和整栋跳档 |
| 实时 AO 合并、降采样、裁剪 | 分开看 0/1 与 6/2/3/4/5 的次数和耗时；保留 0.6 与 0.7 两组作对照 | 50 原始 AO、51 二分遮罩、54 来源。比较静止、相机刚移动和重新收敛三种状态，观察墙角碎点、拖影、突然露出的墙面；14/15 属于材质 AO |
| 倒影分档和标签 | 分开看 LumenReflections、Receiver Tiles、Stabilization；固定分辨率、反射面积和五档配置 | 80 原生倒影、82 接收遮罩、83 风格化倒影、84 档位、85 历史。圆镜和贴花水面各测一次，检查标签边缘、视角变化和未标记墙面 |
| 黑线、花叶、远处抖动 | 分开看 Outline 三阶段、TSR 与 FinalInk | 120 合并遮罩、121 深度边、122 直接漫反射色块边、131 未稳定遮罩、132 历史接受范围。对照天空前的栏杆、远楼轮廓和树冠；10 材质底色若已闪烁，先查上游 |
| 原生光照或材质导出 | 看 BasePass、Lights、Lumen 和导出资源的有效像素，再看盒体合成 | 在 10 底色、20 有效直接光、30 直接高光、40 间接漫反射、80 环境反射中找出差异首次出现的一层 |

之后更新本文时，在下表追加代码版本、机位、画质、变化的事件次数、耗时和视觉验证。保留旧基线，以便回查某次节省究竟来自计算复用、覆盖面积变化还是画质取舍。

| 代码版本 | 已验证的变化 | 同机位结果 |
|---|---|---|
| `e597781` | 五档倒影复用兼容历史，带标签接收者按分块绘制 | 8 次稳定化降到 1 次；当次独立 A/B 为 4.23–4.33 → 0.35–0.36 ms（新版含分块筛选），整帧约 23.2 → 20.0 ms |
| `e718a1e` | 两个 AO 阈值各自复用 Stage 6 重投影，Stage 5 读取已验证的离散状态 | 两个时域阶段合计 1.34 → 1.09 ms；整帧变化落在波动内。三张 1440p 遮罩按输出亮暗分类每张差 1–3 像素 |
