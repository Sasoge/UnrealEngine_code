# 材质高光颜色节点（数据阶段）

日期：2026-11-06。

## 本轮范围

新增材质图节点 **Toon Specular Color / 高光颜色**，让材质传递逐像素高光配色。支持 `Color` 输入连接颜色常量、Vector Parameter 或纹理 RGB；不连接时使用节点详情中的 Default Color（默认白色）。输入为线性 RGB，限制到 0～1。

本轮只扩展材质、传递和预览数据。**没有改变原生 F0、高光选区、现有高光颜色或加法合成。** 后续再把这个数据接入已讨论的高光目标色/插值合成，避免现在擅自选择染色或固定替换语义。环境镜面反射接入仍暂缓。

## 使用

1. 在材质图搜索 `Toon Specular Color` 或 `高光`，添加节点。
2. 将颜色参数或纹理 RGB 接到 `Color`。这是自定义输出节点，不需要连到主材质的 Base Color 或 Specular。
3. 编译材质；材质实例可以通过相连的 Vector Parameter/Texture Parameter 调整配色。
4. 使用盒体/Toon 调试面板 **33「材质高光颜色」**预览；**34「材质高光颜色有效性」**区分有无输入。

无节点时有效性为 0；有节点且颜色为黑时 RGB 为 0、有效性仍为 1。颜色预览受显示处理影响，不是物理光照，也不随灯光变化；测试时关闭色调映射以验证数值。

## 数据路径与兼容性

`MaterialExpressionToonSpecularColorOutput` → `GetToonSpecularColor0(MaterialParameters)` → Base Pass 的 `GBuffer.CustomData` → 现有 GBuffer D → 盒体调试读取。

- 支持桌面延迟、传统 GBuffer 的不透明/Masked **Default Lit 或 Toon** 材质。这两个模型的 Custom Data 在此路径中可用于颜色 RGB 和有效性 A。
- Clear Coat、皮肤、布料、头发等已有原生 Custom Data 用途，节点给出明确的编译错误，不覆盖它们的参数。
- 透明、Forward、移动、Substrate 不作为有效导出路径；不能把这一版当成通用的所有材质模型输入。
- 不新增 MRT 或颜色 RT，不占用 Base Pass 的第九个槽。默认 GBuffer D 格式下颜色约为每通道 8 位精度；这不是 HDR 发光输入。
- Default Lit 在没有节点时也写零有效性，以防选择性输出留下背景物体的数据。这会增加该目标的写入带宽，不代表零性能开销；原生光照的 Custom Data 解码逻辑保持不变。
- GBuffer 生成版本递增，加载后需要重新编译受影响的材质 Shader。
- C++ 的派生输出标志与 Shader 的 Custom Data 写入规则同步；移除了旧代码中第二次赋值覆盖 Toon 输出标志的问题，确保选择性输出路径也遵循同一规则。
- 调试公开索引 33/34 对应新增内部 ID 45/46，旧索引和序列化 ID 不变。

## 验证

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

本轮仅有数据输出，不应以最终高光是否变色判断节点是否生效；请使用 33/34。
