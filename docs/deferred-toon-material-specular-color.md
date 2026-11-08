# 材质高光颜色与分档插值

更新：2026-11-08。节点与数据导出于 2026-11-06 完成，11-07 接入最终着色，11-08 修正材质 AO 与高光的合成。

## 当前行为

新增材质图节点 **Toon Specular Color / 高光颜色**，让材质传递逐像素高光配色。支持 `Color` 输入连接颜色常量、Vector Parameter 或纹理 RGB；不连接时使用节点详情中的 Default Color（默认白色）。输入为线性 RGB，限制到 0～1。

在「直接光调色 / Direct Light Grade」的硬边单档或硬边多档模式下，有效节点提供高光目标色。低档位在无直接高光的表面着色与目标色之间插值，最高档位值 1、强度 1 时到达目标色。启用独立材质 AO 后，目标色也乘该遮蔽衰减，避免在全遮蔽区漏出高光。无节点的材质保留盒体加法高光；「原生」模式不使用此艺术颜色。原生 BRDF、F0 与高光选区计算不变。

## 使用

1. 在材质图搜索 `Toon Specular Color` 或 `高光`，添加节点。
2. 将颜色参数或纹理 RGB 接到 `Color`。这是自定义输出节点，不需要连到主材质的 Base Color 或 Specular。
3. 编译材质；材质实例可以通过相连的 Vector Parameter/Texture Parameter 调整配色。
4. 使用盒体/Toon 调试面板 **33「材质高光颜色」**预览；**34「材质高光颜色有效性」**区分有无输入。
5. 盒体选择「直接光调色」，高光方式选择「硬边多档」，强度先设为 1。档位值例如 0.3、0.6、1；低于首档阈值自动为 0。此时调材质参数就会改变最终高光。

无节点时有效性为 0；有节点且颜色为黑时 RGB 为 0、有效性仍为 1。颜色预览受显示处理影响，不是物理光照，也不随灯光变化；测试时关闭色调映射以验证数值。

## 着色公式与顺序

```hlsl
// 原生直接高光只从残差中扣除一次，然后完成其他层的着色。
C0 = (GradedDirect + GradedIndirect) * RealtimeAO * MaterialAOAttenuation
   + OtherContribution + EnvironmentContribution + EmissionContribution;
H = MaterialSpecularColor * View.PreExposure * MaterialAOAttenuation;
t = saturate(SelectedSpecularBand * max(HighlightStrength, 0));
WithHighlight = lerp(C0, H, t);
Output = lerp(CurrentSceneColor, WithHighlight, BoxWeight);
```

- `C0` 是当前盒体已完成的合成颜色，含按当前设置保留的间接光、AO、环境反射和自发光，但不含已分离的原生直接高光；不是原始 Base Color，也不是含高光的 SceneColor。
- 强度为 1 时，`t=0/0.3/0.6/1` 分别表示保留 C0、30% 目标色、60% 目标色和完全目标色。档位选择仍是硬切换，不增加空间渐变。
- 强度 0 移除直接高光并保留 C0；大于 1 会让较低档更快达到目标色。权重限制到 1，不向目标色之外外推。
- 有效节点不再乘盒体高光染色、材质底色或灯光/F0 颜色。灯光、法线、粗糙度、F0、视角、可见性仍通过原生高光影响**选区和选档**。
- **满权重是表面颜色替换**，会覆盖 C0 中包含的间接光、环境反射、自发光。中间档对整个 C0 与 H 插值。这是使最亮区到达指定颜色的艺术合成方式；不是保持所有层能量的加法。
- 最终颜色仍受盒体混合/边缘、后续曝光、色调映射、Bloom、抗锯齿影响。目标色精确匹配指全盒体权重下、后处理前的线性颜色。
- 无节点或不支持的像素使用加法：`C0 + StyledSpecular * MaterialAOAttenuation`。材质 AO 无效／关闭时衰减为 1。黑色有效节点仍执行插值，不触发回退。原生高光导出不可用时不凭空产生高光。
- 调试 31 是原生选档值（不含强度和材质 AO）；32 在有节点处显示目标贡献 `H*t`（包含材质 AO 衰减），不会显示同时衰减的 `C0*(1-t)`；33/34 继续检查原始材质颜色及有效性。最终插值请看正常输出。

本次没有增加 RT、Pass、参数布局或公共调试编号。硬边路径增加一次 GBuffer D 采样和一次颜色插值；环境反射中命中场景的风格化集成仍未接入。

## 数据路径与兼容性

`MaterialExpressionToonSpecularColorOutput` → `GetToonSpecularColor0(MaterialParameters)` → Base Pass 的 `GBuffer.CustomData` → 现有 GBuffer D → 盒体调试读取与硬边高光插值合成。

- 支持桌面延迟、传统 GBuffer 的不透明/Masked **Default Lit 或 Toon** 材质。这两个模型的 Custom Data 在此路径中可用于颜色 RGB 和有效性 A。
- Clear Coat、皮肤、布料、头发等已有原生 Custom Data 用途，节点给出明确的编译错误，不覆盖它们的参数。
- 透明、Forward、移动、Substrate 不作为有效导出路径；不能把这一版当成通用的所有材质模型输入。
- 不新增 MRT 或颜色 RT，不占用 Base Pass 的第九个槽。默认 GBuffer D 格式下颜色约为每通道 8 位精度；这不是 HDR 发光输入。
- Default Lit 在没有节点时也写零有效性，以防选择性输出留下背景物体的数据。这会增加该目标的写入带宽，不代表零性能开销；原生光照的 Custom Data 解码逻辑保持不变。
- GBuffer 生成版本递增，加载后需要重新编译受影响的材质 Shader。
- C++ 的派生输出标志与 Shader 的 Custom Data 写入规则同步；移除了旧代码中第二次赋值覆盖 Toon 输出标志的问题，确保选择性输出路径也遵循同一规则。
- 调试公开索引 33/34 对应新增内部 ID 45/46，旧索引和序列化 ID 不变。

## 数据导出阶段验证（2026-11-06）

`UnrealEditor Win64 Development` C++ 编译与完整链接通过；D3D12 / SM6 的 21 组 GPU 截图及检查脚本通过。测试时通过命令行开启 `r.SelectiveBasePassOutputs=1`，日志确认生效，没有写入项目配置。测试入口：

- `Tests/DeferredToon/verify_material_specular_color_editor.py`：使用 `/Game/NewMap` 临时材质，不保存关卡或用户材质；检查颜色常量、缺失、有效黑色、默认白色、钳制、参数实例、Masked、原生照明和高光档位保持。
- `Tests/DeferredToon/check_material_specular_color_images.py`：验证上述 GPU 截图。
- `Engine.DeferredToon.DebugViewIndices`：验证公开索引和历史序列化 ID 的兼容性。

结果：

- 颜色常量、0～1 钳制、默认白色、缺失/有效黑色、同一父材质的实例配色和动态更新均通过。
- Masked 球体的孔洞不会输出有效颜色；未设置颜色的前景球体不会继承背景颜色。
- 添加节点前后的高光档位图完全一致，且包含非零高光区域；关闭灯光后，材质高光颜色数据保持原样。
- 原生画面对照存在少量逐帧变化：不改材质连续截图的 RGB 最大误差为 5/255、平均误差为 0.007141/255；加入节点后的最大误差为 4/255、平均误差为 0.006456/255。验证以未改材质的重复截图为噪声基线，没有声称最终原生画面逐像素完全一致。
- 调试索引自动化通过，检查 47 个映射及原有序列化值；本轮 Shader/Python 验证无编译或执行错误。启动阶段仍有原有的两条 `LogAutomationTest: Error: Condition failed`（执行本轮测试脚本前）。
- 当前 GPU 验证针对传统 GBuffer 的 Default Lit 普通网格。Toon、Nanite、SM5 和纹理驱动 RGB 未逐项进行本轮画面对照，不将本结果当成所有路径的验收。未做帧耗对比；额外写入带宽仍需在实际场景评估。

复现 GPU 检查（运行前关闭交互编辑器，脚本退出时不保存资产）：

```powershell
& ./Engine/Binaries/Win64/UnrealEditor.exe ./Project/test/test.uproject /Game/NewMap -d3d12 -RenderOffscreen -unattended -nop4 -nosplash -NoSound '-ini:Engine:[/Script/Engine.RendererSettings]:r.SelectiveBasePassOutputs=True' '-ExecutePythonScript=D:/UnrealEngine-release/Tests/DeferredToon/verify_material_specular_color_editor.py'
python Tests/DeferredToon/check_material_specular_color_images.py
```

验证脚本临时关闭 SMRT 随机软阴影采样；在原生材质对照阶段另行关闭灯光投影，并拍摄不改材质的重复截图作为逐帧波动基线，随后恢复投影检查高光档位。Masked 用例使用普通背景和单独的遮罩球体，避免孔洞后方的另一张有效材质掩盖覆盖范围变化。

## 插值着色验证（2026-11-07）

`UnrealEditor Win64 Development` 完整构建通过（105.38 秒）。D3D12 / SM6 的 24 组 GPU 截图与数值比较通过，入口为：

```powershell
Engine/Binaries/Win64/UnrealEditor.exe Project/test/test.uproject /Game/NewMap -d3d12 -RenderOffscreen -unattended -nop4 -nosplash -NoSound -ExecutePythonScript=Tests/DeferredToon/verify_material_highlight_blend_editor.py
python Tests/DeferredToon/check_material_highlight_blend_images.py
```

使用 `/Game/NewMap`，临时改动不保存关卡或材质。测试固定球体缩放以确保每档都有样本；关闭色调映射、Bloom 和抗锯齿后，对独立截图的底图、材质端点及档位值按公式比较。只在盒体完全生效的像素比较数值，避开边界混合；本次四档分别有 4723、99、45、38 个样本，正常插值的最大误差为 8 位通道的 0.6 个单位。

- 验证 0 / 0.3 / 0.6 / 1 的实际输出、修改底色后的插值，以及保留其他光照后的合成基底。
- 验证盒体颜色与颜色来源不影响有效材质节点；黑色节点仍按有效目标色插值。
- 验证强度 0、0.5、1、3 的行为和权重上限，以及预曝光倍率 1 / 4 的一致性。
- 验证调试 32 的目标贡献项、硬边单档、无光时无高光、无节点的旧加法回退，以及原生模式有无节点的一致性。

检查脚本输出 `MATERIAL_HIGHLIGHT_BLEND_PASS`。引擎启动日志仍有此前已存在的两条 `LogAutomationTest: Error: Condition failed`；本轮没有 Shader 编译失败或运行崩溃。新增合成测试使用 Default Lit 夹具，未对城市场景、所有材质类型和 SM5 做完整视觉验收。
