# 天光综合遮蔽与实时 SSAO

2026-12-25 更新。下面的设置适用于「直接光调色」。材质 AO 单独取材质输入。Lumen GI 保留原生短程遮蔽，盒体仍可调最终间接漫反射和环境反射。

## 选择入口

| 目标 | 盒体或共享配置 | 生效条件 |
|---|---|---|
| 原生屏幕 AO 分档 | 实时 AO（SSAO）→ 稳定硬边 | 非 Lumen GI、有真实 SSAO 输入且实时强度大于零 |
| 改变天光原有遮蔽 | 独立遮蔽（AO）→ 统一控制（天光） | 有普通动态天光，实时 SSAO 分档未生效 |
| 用天光可见度做硬色块 | 独立遮蔽（AO）→ 遮蔽二分（天光） | 同上。先恢复遮蔽前间接光，再在调色后压暗直接和间接漫反射 |
| 保持旧天光染色 | 旧版天光设置（兼容） | 旧天光独立开关、强度和颜色沿用原值 |

「统一控制」中强度 1 保留原生天光遮蔽，0 恢复遮蔽前天光漫反射，中间值在两者之间插值。「遮蔽二分」的强度指定选区内压暗的比例。关闭独立间接调色时，原先的其他光照权重仍对间接光有效。

## 调试

使用公开控制台索引 `r.Toon.DeferredVolumes.DebugView`。视图 55 预览原生 SSAO，51 显示当前分档遮罩。50、52、53、54 分别显示天光可见度、天光遮蔽前的 RGB、有效性和来源。54 橙色代表天光，黑色代表无数据。天光有效性为黑时，实时 SSAO 仍可能有效。原天光 60～62 保留。

## 合成与数据契约

`ToonIndirectDiffuse` 保存原生间接漫反射，`ToonSkyDiffuseBeforeAO` 保存动态天光遮蔽前的颜色和可见度。仅对实际导出的视图检查间接光覆盖及天光 alpha。可见度 0 是完全遮蔽，负数才是无效。没有有效天光输入时保持原合成。实时 SSAO 的独立流程见[帧流程第 4.4 节](deferred-toon-frame-walkthrough.md)。

使用保存的实际前后 RGB 恢复光照。可见度仅是遮蔽诊断量，考虑多次反弹补偿等因素，不能当作最终 RGB 的精确乘法因子。

设最终间接漫反射为 `N`、在场景残差中可提取的量为 `E=min(N, Residual)`、遮蔽前量为 `U`，每颜色通道的预算比例为 `K=E/N`（`N` 接近零时取 1），则：

```text
AdjustedIndirect = max(E + (U - N) * K * (1 - Strength), 0)
```

之后按原有间接调色和残差规则合成，从残差中只扣除一次 `E`。不除以 AO，不叠乘重复 AO。雾、SSS 等后续混合可能使局部分解不完全精确，保留现有残差预算限制。

实验输入注册表追加稳定编号：18 `IndirectOcclusion`、19 `IndirectDiffuseBeforeOcclusion`；分别返回统一可见度和去预曝光的遮蔽前 RGB，不可用时采用中性默认值。已有输入编号不变。

## 迁移和验证

旧天光开关及其 Blueprint setter 保留。移除的 `SetOverrideLumenShortRangeAO`、`SetLumenShortRangeAOStrength` 没有等价替代，外部项目如有调用应移除节点。实时 SSAO 和 Lumen 短程遮蔽的数据含义不同，不自动复制强度。

在 `/Game/NewMap` 使用 `verify_indirect_diffuse_editor.py -ToonUnifiedAO` 和 `check_unified_ao_images.py`。本轮覆盖 Lumen 原生结果、强制 SSAO 旁路、天光旧设置与统一控制、缺失数据、重新启用 Lumen、预曝光和 TSR。Lumen 下 53、54 均为黑。

## 历史验证（旧双来源实现）

2026-10-17 的历史结果仅适用于当时版本。

- UnrealEditor Win64 Development / UHT 编译成功。
- 既有 Python 源码契约及分档回归共 106 项通过。
- D3D12 / SM6 离屏渲染 31 组截图完成，图片检查输出 `UNIFIED_AO_IMAGE_PASS`。
- 中性强度与原生模式的 8 位截图平均绝对误差：Lumen 0.3605、天光 0.1386；包含动态采样噪声。
- 汇总视图与原始提供方、同强度旧版与统一合成、Other Lighting Weight、缺失数据、来源切换、预曝光及 TSR 尺寸检查通过。缺失来源和有效性预览为黑，重新启用 Lumen 后恢复青色来源。
- 运行日志仍有此前已存在的两条启动期 Automation `Condition failed`，没有本次 Shader 编译失败或 Fatal；本次截图及图片断言均完成。

覆盖目标为普通不透明 GBuffer 场景；尚未逐项验证所有材质、平台、多视口及旧资产持久化迁移。兼容模式的运行时 setter 和渲染结果已验证，旧资产迁移另有版本判断。测试未保存任何工程资产。
