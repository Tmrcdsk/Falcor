# 5. 加入 Temporal Reuse，但先不要加 Spatial Reuse

这一步的目标是：理解“上一帧 reservoir 为什么可以拿来当当前像素的额外候选来源”。

## 你要实现的内容
每个像素：

1. 用 motion vector / reprojection 找到上一帧对应像素。
2. 取出它的 reservoir。
3. 把“当前像素本帧的 reservoir”和“上一帧重投影过来的 reservoir”做一次组合 resampling。
4. 得到新的当前像素 reservoir。

## 你必须做的 history validity 检查
至少检查：

- 是否有有效 reprojected pixel
- depth 是否接近
- normal 是否接近
- object/instance ID 是否一致
- 是否 disocclusion

因为教程明确指出，temporal reuse 依赖 motion vectors，且如果你追求严格 correctness，advanced MIS 权重甚至需要访问上一帧的 target function，可能还涉及对上一帧场景做 visibility 查询。

## 这一阶段要特别理解的点
最基础的 temporal reuse 其实会有一个很大的效率问题：它会把上一帧样本和当前新样本看得过于“等权”，这样历史信息衰减太快。教程在 history length 一节明确说了，这样每帧大约会损失一半累计历史；后续需要用 weighted MIS / confidence weights 来改进。

所以你在这一阶段先做一个“朴素 temporal reuse 版”，但代码接口里要预留：

- reservoir 的 confidence / M
- confidence cap
- history age

## 这一阶段的验收标准
你必须观察到：

- 静止镜头下噪声明显下降
- 摄像机轻微移动时，结果大体稳定
- 出现遮挡揭示（disocclusion）时，你的 rejection 逻辑能把明显错误历史踢掉

如果静止时不收敛，说明组合 resampling 或 target function 有问题；如果移动时到处拖影，说明 reprojection / validity 有问题。

## 当前实现切片：历史资源和重投影可见性

本次进入 stage 5 时只完成最小的 M03 前置切片，还没有实现真正的 temporal reservoir merge。

已完成：

- `TemporalResamplingPass` 现在维护上一帧 temporal reservoir/state 的内部历史纹理。
- `TemporalResamplingPass` 读取 `GBufferPass.motionVec`，用 motion vector 找上一帧像素。
- 新增 `reprojectionSuccess` debug 输出，用来观察当前像素是否能找到可用的上一帧 reservoir。
- temporal reservoir 输出仍然逐像素复制 canonical reservoir，保证 current-frame canonical reservoir 和 temporal reservoir 资源边界清楚。
- `scripts/ReSTIRDI.py` 已连接 motion vector，并标记 `TemporalResamplingPass.reprojectionSuccess` 便于调试。
- `ReSTIRTemporalReservoirPassthrough` 覆盖 D3D12/Vulkan，检查第一帧 reprojection mask 全为 0，第二帧至少存在成功重投影像素，并确认 temporal reservoir 仍等于 canonical reservoir。

仍未实现：

- depth / normal / object / disocclusion validity。
- current/history reservoir 的组合 resampling。
- history confidence cap / age 更新策略。
- final shading 使用 temporal reservoir 的路径。
- spatial reuse。

验证结果：

- ReSTIR plugin Release build 通过。
- FalcorTest Release build 通过；第一次沙箱内运行因 Windows SDK 用户目录权限失败，提升权限后通过。
- `ReSTIRReservoirDebugOutputs` 通过 D3D12/Vulkan。
- `ReSTIRInitialCandidatePassIntegration` 通过 D3D12/Vulkan。
- `ReSTIRTemporalReservoirPassthrough` 通过 D3D12/Vulkan。

下一步建议先补齐 temporal validity debug，而不是直接 merge reservoir：先把 depth、normal、object/instance、disocclusion rejection 的每一项都可视化并验证，再做人审后的 reservoir merge。

## 当前实现切片：temporal validity debug

在上一节的重投影可见性基础上，本次补齐了第一版 temporal validity debug。这个切片仍然不做 current/history reservoir merge，只把将来 merge 前必须看清楚的 rejection 条件暴露出来。

已完成：

- `TemporalResamplingPass` 现在除了上一帧 reservoir/state，还会维护上一帧 surface history：
  - `posW`
  - `normW`
  - `depth`
  - `instanceID`
  - `primitiveID`
- 新增并标记以下 debug 输出：
  - `reprojectionSuccess`
  - `depthValidity`
  - `normalValidity`
  - `objectValidity`
  - `disocclusionRejected`
  - `temporalValidity`
- `depthValidity` 当前使用线性深度的绝对/相对阈值。
- `normalValidity` 当前使用世界法线 dot 阈值。
- `objectValidity` 当前要求 instance ID 和 primitive ID 都匹配。
- `disocclusionRejected` 当前表示 reprojection 成功但 depth validity 失败。
- `temporalValidity` 当前表示 reprojection、depth、normal、object 全部通过。
- `ReSTIRTemporalReservoirPassthrough` 覆盖第一帧 mask 全零、第二帧静态场景至少有有效 temporal validity，并继续确认 temporal reservoir 仍等于 canonical reservoir。

仍未实现：

- validity mask 尚未参与 reservoir merge 或 final shading。
- material consistency debug。
- confidence cap / history age 更新策略。
- current/history reservoir 的组合 resampling。
- temporal reservoir merge 的权重和 target function 复评估。
- spatial reuse。

验证结果：

- ReSTIR plugin Release build 通过。
- FalcorTest Release build 通过；沙箱内第一次运行仍因 Windows SDK 用户目录权限失败，提升权限后通过。
- `ReSTIRReservoirDebugOutputs` 通过 D3D12/Vulkan。
- `ReSTIRInitialCandidatePassIntegration` 通过 D3D12/Vulkan。
- `ReSTIRTemporalReservoirPassthrough` 通过 D3D12/Vulkan。

下一步建议先做人工可视化检查：静止镜头下 `temporalValidity` 应该在有效表面上有稳定区域；轻微移动或 disocclusion 时，`depthValidity` / `disocclusionRejected` 应该能揭示被拒绝的历史。通过这一步后，再进入需要人工 review 的 temporal reservoir merge。
