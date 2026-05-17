# ReSTIR Stage 3 Implementation Note

## 目标

这份文档说明当前仓库里第 3 阶段的 ReSTIR DI 实现，也就是：

- 只做 `Initial RIS / Reservoir`
- 不做 temporal reuse
- 不做 spatial reuse
- 先把“每像素从 `M` 个候选里选出 1 个代表样本”的路径跑通

它的用途有两个：

1. 方便别人 review 当前代码时，快速理解输入输出、数据契约和实现边界。
2. 方便后续继续实现 temporal/spatial/final shading 时，知道哪些接口已经固定，哪些只是当前阶段的最小版本。

---

## 对应代码

当前阶段主要对应下面这些文件：

- `Source/RenderPasses/ReSTIR/InitialCandidatePass.h`
- `Source/RenderPasses/ReSTIR/InitialCandidatePass.cpp`
- `Source/RenderPasses/ReSTIR/InitialCandidatePass.cs.slang`
- `Source/RenderPasses/ReSTIR/GBufferPass.h`
- `Source/RenderPasses/ReSTIR/GBufferPass.cpp`
- `Source/RenderPasses/ReSTIR/GBufferPass.cs.slang`
- `Source/RenderPasses/ReSTIR/ReSTIRData.slangh`
- `scripts/ReSTIRDI.py`

测试文件：

- `Source/Tools/FalcorTest/Tests/Rendering/ReSTIR/ReservoirDebugTests.cpp`
- `Source/Tools/FalcorTest/Tests/Rendering/ReSTIR/ReservoirDebugTests.cs.slang`

---

## 当前阶段完成了什么

### 已完成

- `InitialCandidatePass` 不再是 placeholder，而是一个真正执行 initial candidate generation 的 pass。
- 每个像素会生成 `M` 个 light candidates。
- 每个 candidate 会计算当前像素上的 target weight。
- 使用 weighted reservoir sampling 只保留 1 个代表样本。
- 输出当前阶段需要的 4 个 debug 量：
  - `selectedLightID`
  - `reservoirWSum`
  - `reservoirM`
  - `reservoirW`
- analytic light、emissive light、environment light 三类候选都已接入。
- `candidateCount` 已作为 pass property 和 UI 参数暴露。

### 明确未完成

- 没有 history buffer 读写。
- `TemporalResamplingPass` 还只是骨架。
- `SpatialResamplingPass` 还只是骨架。
- `FinalShadingPass` 还没有基于 reservoir 做真正的最终 resolve。
- 当前没有跨光源族的 MIS，只做了最小可运行的 initial RIS。

---

## 整体数据流

当前 render graph 的关键路径是：

1. `VBufferRT`
2. `GBufferPass`
3. `InitialCandidatePass`

其中：

- `VBufferRT` 负责生成 primary hit 的 visibility buffer。
- `GBufferPass` 负责从 `vbuffer` 恢复 surface data。
- `InitialCandidatePass` 负责：
  - 基于 surface data 和 scene lighting 生成候选
  - 用 reservoir 选出 1 个样本
  - 计算当前阶段的 direct-light baseline 输出
  - 写出 4 张 debug 纹理

当前 graph 里与本阶段直接相关的输出是：

- `InitialCandidatePass.output`
- `InitialCandidatePass.selectedLightID`
- `InitialCandidatePass.reservoirWSum`
- `InitialCandidatePass.reservoirM`
- `InitialCandidatePass.reservoirW`

---

## 输入输出与接口定义

## `InitialCandidatePass` 的输入

`InitialCandidatePass` 当前消耗以下纹理输入：

- `vbuffer`
- `posW`
- `normW`
- `depth`
- `diffuseOpacity`
- `specRough`
- `viewW`

其中：

- `vbuffer` 用于恢复 `ShadingData`
- `posW / normW / viewW` 提供 shading point 的几何上下文
- `diffuseOpacity / specRough` 让 pass 可以获取 material/BSDF 属性
- `depth` 当前阶段主要是保持 surface-data 契约完整，后续 temporal/spatial 会继续使用

## `InitialCandidatePass` 的输出

### `output`

类型：

- `RGBA32Float`

语义：

- 当前阶段的 direct-light baseline 结果
- 计算方式是：
  - `material emission`
  - 加上 `selectedContribution * reservoir.W`

它现在仍然是“当前阶段的 shading resolve”，不是后续完整 ReSTIR DI 的最终结构化输出。

### `selectedLightID`

类型：

- `R32Uint`

语义：

- 当前 reservoir 里最终选中的样本 ID 编码

编码约定：

- analytic light: `lightID + 1`
- emissive light: `0x40000000 | triangleID`
- environment light: `0x80000000`
- invalid: `0`

这个编码的目的不是做长期存储格式，而是让 debug 可视化时能快速分辨样本来自哪一类光源。

### `reservoirWSum`

类型：

- `R32Float`

语义：

- reservoir 在本像素上累计接收的权重和
- 对应 `ReSTIRReservoir::wSum`

### `reservoirM`

类型：

- `R32Float`

语义：

- 本像素 reservoir 实际接收的有效样本数
- 对应 `ReSTIRReservoir::M`

注意：

- 它不是简单复制 UI 里的 `candidateCount`
- 某个 candidate 如果采样失败、visibility 失败、`pdf <= 0`、`targetPdf <= 0`，就不会进入 reservoir update

### `reservoirW`

类型：

- `R32Float`

语义：

- reservoir finalize 后得到的最终归一化权重
- 对应 `ReSTIRReservoir::W`

当前公式：

```text
W = wSum / (targetPdf * M)
```

---

## `InitialCandidatePass` 的主机侧接口

当前主机侧公开参数只有一个：

- `candidateCount`

它通过两条路径暴露：

1. `Properties`
2. UI slider

因此：

- 可以在 render graph script 里配置默认值
- 可以在运行时通过 UI 直接调试 `M`

当前默认值是：

- `mCandidateCount = 8`

---

## `ReSTIRData.slangh` 在本阶段的作用

第 3 阶段直接依赖 `ReSTIRData.slangh` 中已经定义好的公共结构：

- `ReSTIRLightSample`
- `ReSTIRReservoir`
- `updateReSTIRReservoir()`
- `finalizeReSTIRReservoir()`

这意味着当前阶段已经不再是“只输出颜色”，而是已经正式开始使用统一的 reservoir 契约。

当前 pass 并没有把完整 `ReSTIRReservoir` 作为跨 pass 资源传下去，但它已经在 pass 内部按正式 reservoir 语义工作。

---

## 实现思路

## 1. 每像素准备 shading 上下文

在 shader 里，`InitialCandidatePass` 首先：

1. 用 `loadShadingData()` 从 `vbuffer` 恢复 `ShadingData`
2. 读取 `posW / normW / viewW`
3. 构造 `MaterialInstance`
4. 取得 material emission 和 BSDF 属性

只有在当前像素是有效表面点时，才会继续做 candidate generation。

---

## 2. 候选来源的组织方式

当前候选来源分成三类：

- analytic lights
- emissive lights
- environment light

`getCandidateSourceCount()` 会统计当前 scene 中实际可用的 source family 数量。

当前实现策略是：

- 先在 source family 之间均匀选择一类
- 再在这一类内部采样一个具体 candidate

这不是最终最优策略，但它有两个优点：

1. 简单，适合作为 initial RIS 的第一版。
2. 三类光源都能进入统一 reservoir 流程，接口更干净。

---

## 3. 三类候选的生成方式

## analytic light

逻辑：

1. 从 active analytic lights 里均匀选一个 light
2. 调用 `sampleLight()`
3. 计算 proposal pdf
4. trace 一条 visibility ray
5. 评估当前像素上的 contribution 和 `targetPdf`

这里有一个重要细节：

- 对于 `Rect / Sphere / Disc` 这类面积型 analytic light，`lightSample.Li` 需要乘上 `lightSample.pdf`
- 对于 `Distant / Point` 这类非面积型 analytic light，不需要额外乘

这个分支是为了避免不同 analytic light 采样接口语义不一致导致的权重错误。

## emissive light

逻辑：

1. 使用 `EmissiveUniformSampler`
2. 采样一个 emissive triangle light sample
3. 计算 proposal pdf
4. 从 shading point 向采样点发 visibility ray
5. 评估 contribution 和 `targetPdf`

当前 `primitiveID` 记录的是 emissive triangle 的 `triangleIndex`。

## environment light

逻辑：

1. 使用 `EnvMapSampler`
2. 采样一个环境光方向
3. 计算 proposal pdf
4. 向无穷远方向发 visibility ray
5. 评估 contribution 和 `targetPdf`

---

## 4. target function 与 candidate weight

当前阶段为了先把 reservoir 跑通，target function 采用的是最小形式：

```text
targetPdf = luminance(contribution)
```

然后 candidate 进入 reservoir update 时使用：

```text
candidateWeight = targetPdf / proposalPdf
```

这就是本阶段的 initial RIS 权重定义。

这里要明确两件事：

1. `targetPdf` 现在不是论文里最完整的最终版本，而是一个可运行、可解释、可 debug 的最小选择。
2. 后续如果要改 target function，优先保持 `ReSTIRLightSample.targetPdf`、`wSum`、`W` 的语义一致，不要直接改 debug 输出定义。

---

## 5. reservoir update 逻辑

每个像素在 pass 内部创建一个空 reservoir：

- `sourcePixel = pixel`
- `sourceFrame = frameIndex`
- `age = 0`

然后循环 `candidateCount` 次：

1. 采样一个 candidate
2. 如果 candidate 无效则跳过
3. 计算 `candidateWeight`
4. 调用 `updateReSTIRReservoir()`
5. 如果这个 candidate 成为当前 reservoir 的新样本，同时缓存它的 `candidateContribution`

这一步有意保持“流式”实现：

- 不先存完整候选列表
- 直接边生成边更新 reservoir

这样做是因为 reservoir sampling 的价值本来就是：

- 用常数级存储保留“代表样本”
- 不需要保留所有候选

---

## 6. reservoir finalize 与当前阶段 resolve

循环结束后，如果 reservoir 里有有效样本，则：

1. 用 `reservoir.y.targetPdf` 调用 `finalizeReSTIRReservoir()`
2. 得到最终 `reservoir.W`
3. 用

```text
selectedContribution * reservoir.W
```

累加到输出颜色

因此当前阶段最终颜色的来源是：

```text
output = materialEmission + selectedContribution * reservoir.W
```

注意这里的 `selectedContribution` 只是在当前 pass 内缓存的、与当前 reservoir 选中的样本对应的贡献值。
它还没有被结构化写到跨 pass 资源里。

---

## 主机侧实现说明

## scene / sampler 生命周期

`InitialCandidatePass.cpp` 当前负责：

- scene 绑定
- emissive sampler 的创建与更新
- env map sampler 的创建与更新
- scene updates 触发时的 program 重建

重建触发条件包括：

- `RecompileNeeded`
- `GeometryChanged`
- `LightCollectionChanged`
- `EmissiveMaterialsChanged`
- `EnvMapChanged`
- `RenderSettingsChanged`

这样做是因为 current pass 已经深度依赖 scene lighting state，不再是单纯的纹理变换 pass。

## `frameIndex`

`frameIndex` 每帧递增，作为 `TinyUniformSampleGenerator(pixel, frameIndex)` 的种子一部分。

这保证了：

- 同一像素在不同帧会生成不同候选
- 配合 `AccumulatePass` 时图像可以随帧数收敛

---

## shader 路径处理

为了让开发环境和测试环境都能稳定加载源码 shader，当前 `ReSTIR` pass 主机代码做了一个路径回退策略：

- 优先尝试 `getProjectDirectory() / Source / ...`
- 如果源码路径不存在，再回退到运行时相对路径

这样做的原因是当前 `ReSTIR` 插件还没有像部分官方 pass 那样把 shader 全量复制到 `bin/shaders`，而测试环境又默认不是 dev mode。

另外，`GBufferPass.cs.slang` 和 `InitialCandidatePass.cs.slang` 现在都通过同目录相对路径 include：

- `#include "ReSTIRData.slangh"`

避免运行时 shader 搜索路径差异导致找不到头文件。

---

## 测试与验收

## 单元测试

已经有一个纯 reservoir 合约测试：

- `ReSTIRReservoirDebugOutputs`

它验证的是：

- `selectedLightID`
- `wSum`
- `M`
- `W`

在固定输入下是否满足 reservoir helper 的数学定义。

这个测试证明“reservoir 本身的定义和 helper 实现”是对的。

## 集成测试

已经有一个真实 render graph 集成测试：

- `ReSTIRInitialCandidatePassIntegration`

它会：

1. 加载 `tutorial.pyscene`
2. 运行真实的
   - `VBufferRT`
   - `GBufferPass`
   - `InitialCandidatePass`
3. 分别在 `M = 1 / 4 / 8 / 16` 下读回四张 debug 纹理

它验证的不是某一帧固定图像，而是行为约束：

- `reservoirM` 非负、有限、为整数、且不超过 `candidateCount`
- `reservoirWSum` 非负且有限
- `reservoirW` 非负且有限
- `reservoirM == 0` 时，其余 debug 输出必须归零
- `reservoirM > 0` 时，必须有有效 `selectedLightID`
- 随着 `M` 增大，`reservoirM` 和 `reservoirWSum` 对每像素都单调不减
- 在多光源场景下，analytic 和 emissive 两类编码都必须真实出现
- `M = 1` 与 `M = 16` 之间，必须有一批像素发生 `selectedLightID` 变化

这组测试已经在：

- D3D12
- Vulkan

两种后端下通过。

---

## 对 reviewer 最重要的几个问题

review 当前阶段代码时，建议优先确认下面这些点。

## 1. `candidateCount` 是否只是调试参数，还是正式接口

答案是：

- 它已经是正式接口

因为：

- 它在 `Properties` 里暴露
- 它在 UI 里暴露
- 集成测试也依赖它来验证 prefix RIS 行为

后续即使改更复杂的 sampling policy，也不应该随意取消这个参数。

## 2. debug 输出是否只是临时可视化

答案是：

- 它们不仅是可视化，也是当前阶段的 correctness contract

后续如果改 reservoir 逻辑，这 4 个量仍然应保持同样语义：

- `selectedLightID`：当前代表样本是谁
- `reservoirWSum`：累计权重和
- `reservoirM`：有效样本数/有效样本计数
- `reservoirW`：最终归一化权重

## 3. 当前 `output` 是不是未来最终接口

答案是：

- 不是

它现在是“第 3 阶段可直接看图的 baseline resolve”。
后续真正的 ReSTIR DI 很可能会把更完整的 reservoir/state 继续往下传，而不是只传颜色。

## 4. 三类光源是否已经统一成正式 candidate 语义

答案是：

- 是

虽然实现细节不同，但进入 reservoir 之前，它们都已经统一成：

- 一个 `ReSTIRLightSample`
- 一个 `proposal pdf`
- 一个 `targetPdf`
- 一个 `candidateWeight`

这正是后续 temporal/spatial reuse 能继续建立在当前实现之上的原因。

---

## 后续扩展建议

按当前实现继续往后做，推荐顺序是：

1. 让 `InitialCandidatePass` 输出可跨 pass 传递的 reservoir/state，而不是只输出颜色和 debug 纹理。
2. 实现 `TemporalResamplingPass`：
   - history 读取
   - reprojection
   - history validity
   - reservoir merge
3. 实现 `SpatialResamplingPass`：
   - 邻域采样
   - 几何/材质一致性判定
   - reservoir merge
4. 实现真正消费 reservoir 的 `FinalShadingPass`

开发时建议保持下面几个契约不变：

- `ReSTIRLightSample` 的字段语义
- `ReSTIRReservoir` 的 `wSum / M / W` 语义
- `selectedLightID` 的调试编码
- `candidateCount` 作为可配置接口存在
- `targetPdf` 表示“当前像素上的目标分布重要性”，不要把它混成 proposal pdf

---

## 一句话总结

第 3 阶段当前已经完成的不是“最终版 ReSTIR DI”，而是：

`把 initial candidate generation + reservoir selection 这一层正式落成代码，并把它做成了可 review、可调试、可继续扩展的接口层。`

这意味着后续 temporal/spatial/final shading 的工作，可以建立在一个已经被单元测试和集成测试验证过的基础之上，而不是继续在 placeholder pass 上叠逻辑。
 
---

## Cross-pass canonical reservoir export

The M03 preparation step exports the selected current-frame reservoir from `InitialCandidatePass` as explicit full-resolution textures. This is still part of the initial RIS/canonical sample stage; it does not implement history lookup or temporal reuse.

### InitialCandidatePass outputs

`InitialCandidatePass` now writes these reservoir/state textures in addition to the visible color output and the existing four debug outputs:

- `canonicalLightData`: `RGBA32Uint`
  - `x = y.lightType`
  - `y = y.lightID`
  - `z = y.instanceID`
  - `w = y.primitiveID`
- `canonicalSamplePosDistance`: `RGBA32Float`
  - `xyz = y.posW`
  - `w = y.distance`
- `canonicalSampleNormalPdf`: `RGBA32Float`
  - `xyz = y.normalW`
  - `w = y.pdf`
- `canonicalSampleRadianceTarget`: `RGBA32Float`
  - `xyz = y.radiance`
  - `w = y.targetPdf`
- `canonicalReservoirWeights`: `RGBA32Float`
  - `x = reservoir.wSum`
  - `y = reservoir.W`
  - `z = reservoir.M`
  - `w = reservoir.cachedTargetPdf`
- `canonicalReservoirMetadata`: `RGBA32Uint`
  - `x = reservoir.age`
  - `y = reservoir.sourceFrame`
  - `z = uint(reservoir.sourcePixel.x)`
  - `w = uint(reservoir.sourcePixel.y)`

Invalid pixels use `createEmptyReSTIRReservoir()`. Their light type is `Invalid`, weight fields are zero, and invalid source pixels are stored through the unsigned representation of `-1`.

The existing debug outputs remain the correctness contract for quick inspection:

- `selectedLightID`
- `reservoirWSum`
- `reservoirM`
- `reservoirW`

The new canonical textures are the cross-pass data contract. The debug outputs are retained because they are compact and easier to inspect in tests and Mogwai.

### TemporalResamplingPass pass-through contract

`TemporalResamplingPass` now consumes the canonical reservoir textures and forwards them unchanged to stage-specific temporal outputs:

- `canonicalLightData -> temporalLightData`
- `canonicalSamplePosDistance -> temporalSamplePosDistance`
- `canonicalSampleNormalPdf -> temporalSampleNormalPdf`
- `canonicalSampleRadianceTarget -> temporalSampleRadianceTarget`
- `canonicalReservoirWeights -> temporalReservoirWeights`
- `canonicalReservoirMetadata -> temporalReservoirMetadata`

This pass-through is intentional. The pass does not yet:

- allocate previous-frame history,
- reproject through motion vectors,
- run depth/normal/object validity checks,
- merge canonical and history reservoirs,
- modify `age`, `sourceFrame`, `sourcePixel`, `wSum`, `W`, or `M`.

This keeps the current-frame canonical reservoir separate from the future temporally reused reservoir while giving later M03 work a concrete resource boundary to consume.

### Render graph wiring

`scripts/ReSTIRDI.py` connects the six canonical outputs from `InitialCandidatePass` into `TemporalResamplingPass` and marks both canonical and temporal reservoir resources as graph outputs for debugging.

The current graph path is therefore:

```text
InitialCandidatePass.canonical* -> TemporalResamplingPass.canonical*
TemporalResamplingPass.temporal* -> graph debug outputs
```

Color still follows the existing pass-through chain:

```text
InitialCandidatePass.output -> TemporalResamplingPass.output -> SpatialResamplingPass.output -> FinalShadingPass.output
```

### Validation

Validated commands:

```powershell
& 'D:\vs\MSBuild\Current\Bin\amd64\MSBuild.exe' 'E:\GithubProject\Falcor\build\windows-vs2022\Source\RenderPasses\ReSTIR\ReSTIR.vcxproj' /t:Build '/p:Configuration=Release;Platform=x64' /m
```

Result: passed.

```powershell
& 'D:\vs\MSBuild\Current\Bin\amd64\MSBuild.exe' 'E:\GithubProject\Falcor\build\windows-vs2022\Source\Tools\FalcorTest\FalcorTest.vcxproj' /t:Build '/p:Configuration=Release;Platform=x64' /m
```

Result: passed after rerunning outside the sandbox because MSBuild needed access to `C:\Users\Lin\AppData\Local\Microsoft SDKs`.

```powershell
build\windows-vs2022\bin\Release\FalcorTest.exe --test-case ReSTIRReservoirDebugOutputs
```

Result: passed on D3D12 and Vulkan.

```powershell
build\windows-vs2022\bin\Release\FalcorTest.exe --test-case ReSTIRInitialCandidatePassIntegration
```

Result: passed on D3D12 and Vulkan. The test now also checks that canonical light type and `wSum/W/M` match the established debug outputs.

```powershell
build\windows-vs2022\bin\Release\FalcorTest.exe --test-case ReSTIRTemporalReservoirPassthrough
```

Result: passed on D3D12 and Vulkan. This test checks that temporal reservoir outputs match the canonical inputs while temporal merge is still disabled.

### Next recommended task

Start the smallest M03 temporal reuse slice:

1. Add previous-frame history storage for the temporal reservoir/state.
2. Use motion vectors to compute the previous-frame pixel.
3. Add a reprojection-success debug output.
4. Validate history resource lifetime before adding reservoir merge.
