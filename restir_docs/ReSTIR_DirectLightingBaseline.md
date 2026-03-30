# ReSTIR Direct-Lighting Baseline Design Note

## 目标

这份文档记录当前 “无 ReSTIR” 直接光 baseline 的设计和实现，主要对应以下代码：

- `Source/RenderPasses/ReSTIR/InitialCandidatePass.h`
- `Source/RenderPasses/ReSTIR/InitialCandidatePass.cpp`
- `Source/RenderPasses/ReSTIR/InitialCandidatePass.cs.slang`

文档的用途有两个：

1. 方便后续 review 时快速理解当前 baseline 在做什么，以及为什么这么做。
2. 方便后续继续往 ReSTIR DI 扩展时，明确哪些接口已经是正式数据契约，哪些只是当前阶段的最小实现。

---

## 当前阶段要解决的问题

在进入 ReSTIR 之前，需要先有一条可验证的 direct-light baseline。它的职责不是做 reservoir，也不是做 temporal/spatial reuse，而是先证明下面这条最小路径是对的：

1. 从 G-buffer 拿到表面数据。
2. 采样一个或多个光源候选。
3. 做 visibility/shadow 查询。
4. 评估一次 BSDF 直射贡献。
5. 输出到屏幕并可积累收敛。

如果这一步不先成立，后面即使把 ReSTIR 的 reservoir 和 reuse 写进去，也很难区分：

- 是 ReSTIR 算法有问题
- 还是最基础的 direct lighting 就没有对齐

所以这一步的本质是先把 “实验台” 做成一条可信的 reference pipeline。

---

## 为什么 `InitialCandidatePass` 不再是占位 pass

最开始的 `InitialCandidatePass` 只是骨架里的一个 passthrough 占位点，目的只是把 graph 串起来。

但进入 stage 1 之后，它必须升级成真正的 direct-light baseline pass，因为在 ReSTIR DI 里：

- initial candidate generation 本来就是整个算法的第一步
- 后续 temporal reuse 和 spatial reuse 都默认它前面已经有一个合理的候选分布

换句话说，哪怕当前还不做 reservoir，`InitialCandidatePass` 也已经应该承担“候选光采样 + 可见性测试 + 直接光评估”的职责。  
这也是为什么这次没有新建一个叫 `DirectLightingPass` 的额外阶段，而是直接把 `InitialCandidatePass` 先做成 baseline。

---

## 当前 baseline 的输入输出

### 输入

当前 pass 消费 `GBufferPass` 输出的最小表面数据：

- `vbuffer`
- `posW`
- `normW`
- `depth`
- `diffuseOpacity`
- `specRough`
- `viewW`

这些输入的意义在 `ReSTIR_GBufferPass.md` 里已经解释过。这里再次强调它们的重要性：

- `vbuffer` 用来恢复 `ShadingData`
- `posW / normW / viewW` 提供 shading point、法线和视线方向
- `diffuseOpacity / specRough` 让后续 BSDF 评估和 debug 更稳定
- `depth` 当前主要为后续 temporal/spatial reuse 预留

### 输出

- `output`

当前 `output` 表示“每像素一次 direct-light baseline 结果”。  
它还不是最终 ReSTIR 的 resolve 结果，但它已经可以作为：

- 和 `PathTracer` 对比的参考输出
- `AccumulatePass` 的输入
- `ToneMapper` 的输入

---

## 为什么主机侧要新增 Scene / Env / Emissive 相关状态

`InitialCandidatePass.h` 里当前最重要的几个成员是：

- `ref<Scene> mpScene`
- `ref<ComputePass> mpDirectLightingPass`
- `std::unique_ptr<EnvMapSampler> mpEnvMapSampler`
- `std::unique_ptr<EmissiveLightSampler> mpEmissiveSampler`
- `uint2 mFrameDim`
- `uint32_t mFrameIndex`

它们分别承担以下职责。

### `mpScene`

原因：

- 当前 pass 已经不再是纯纹理拷贝，而是真正依赖 scene 数据的 compute + ray query pass。
- shader 里既要恢复材质和几何信息，也要访问 lights、env map、camera。

没有 scene 绑定，这个 pass 就不可能完成 direct-light 评估。

### `mpDirectLightingPass`

原因：

- 当前实现是一个全屏 compute pass，不是 raster pass。
- baseline 需要在 shader 里统一处理：读取 G-buffer、采样光源、trace visibility ray、评估 BSDF。

### `mpEnvMapSampler`

原因：

- 环境贴图如果只作为 miss background，而不作为 surface hit 时的 direct light 参与采样，结果会系统性偏暗。
- Falcor 已经有成熟的 `EnvMapSampler`，它会为 env map 构建 importance sampling 所需的数据。

这次直接复用它，而不是自己手写一套 environment importance sampling。

### `mpEmissiveSampler`

原因：

- 仅采 analytic lights + env light 仍然可能比 `PathTracer` 偏暗，因为 emissive mesh lights 也属于 direct illumination 的一部分。
- Falcor 对 emissive geometry 已经有现成的 `ILightCollection` 和 `EmissiveLightSampler` 体系。

当前 baseline 选择的是 `EmissiveUniformSampler`，原因是：

- 它足够简单，适合现阶段先把功能补齐
- 它是无偏的，可以先保证均值正确
- 后面若需要进一步降噪或贴近 `PathTracer` 的默认行为，可以再切到 `LightBVHSampler`

### `mFrameIndex`

原因：

- 当前 baseline 每帧都要为光采样生成随机数。
- 如果没有 frame index，Accumulation 下每帧重复同一样本，图像不会收敛。

它本质上是当前 baseline 的“逐帧随机种子”。

---

## 当前主机侧执行流程

`InitialCandidatePass.cpp` 的执行路径可以概括为：

1. 如果当前没有 scene，清空输出并返回。
2. 检查 scene update flags；如果 geometry、light collection、emissive materials、env map 或 render settings 变了，则重建程序和采样器。
3. 检查必需输入纹理是否都已连到 graph。
4. 如果启用了 emissive lights，先请求 `ILightCollection`，再创建或更新 `mpEmissiveSampler`。
5. 如果启用了 environment light，创建或更新 `mpEnvMapSampler`。
6. 创建 compute program，并把下面这些 define 传进 shader：
   - `GBUFFER_ADJUST_SHADING_NORMALS`
   - `USE_ENV_BACKGROUND`
   - `USE_ENV_LIGHT`
   - `USE_EMISSIVE_LIGHTS`
   - `_EMISSIVE_LIGHT_SAMPLER_TYPE`（通过 `mpEmissiveSampler->getDefines()`）
7. 绑定 scene、G-buffer 输入、frame size、frame index、env/emissive samplers。
8. 派发全屏 compute。

这里最关键的一点是：

`InitialCandidatePass` 已经不再是“只依赖纹理输入输出”的 pass，它已经开始依赖 scene 的 lighting state。  
这和后面真正的 ReSTIR DI 实现是一致的。

---

## 当前 shader 做了什么

`InitialCandidatePass.cs.slang` 里当前的逻辑是：

1. 通过 `loadShadingData()` 从 `vbuffer` 恢复 `ShadingData`
2. 读取 `posW / normW / viewW`
3. 构造 material instance，获得 BSDF properties
4. 把 material emission 计入输出
5. 分别计算三类 direct-light contribution：
   - analytic lights
   - emissive lights
   - environment light
6. 把所有贡献累加到 `output`

---

## 为什么 analytic / emissive / env 要分开写

当前 shader 没有直接照搬 `PathTracer` 的 “light type 选择 + MIS” 全套逻辑，而是把三类 direct sample 写成三个独立函数：

- `sampleAnalyticDirect()`
- `sampleEmissiveDirect()`
- `sampleEnvDirect()`

这样做的原因是当前阶段的目标是：

- 先保证三类 direct-light 都被覆盖
- 先把 baseline 的能量补齐
- 让代码结构尽量直观，便于后续改造成 ReSTIR 的 initial candidate generation

也就是说，这一版优先的是“清晰”和“正确”，不是“最终采样策略的一致性”。

---

## 三类光各自为什么要这样处理

### 1. Analytic light

当前实现：

- 从 scene 的 analytic light 列表中均匀随机选一个 light
- 调用 `sampleLight()`
- 用 `lightCount` 做补偿
- trace 一条 visibility ray
- 用 `mi.eval(sd, dir, sg) * Li` 做贡献评估

这样做的原因是：

- 这是 Falcor 现有 direct-lighting 代码里最常见的最小实现
- 无偏，且足够接近后面 ReSTIR initial candidate 的“从 light candidates 里先拿一个样本”的思路

### 2. Emissive light

当前实现：

- 用 `EmissiveLightSampler` 在 emissive triangles 上采样一个候选
- 使用 `Le / pdf` 恢复无偏估计
- 从 shading point 到 sampled light point trace visibility ray
- 用 `mi.eval(sd, dir, sg)` 评估 BSDF

这样做的原因是：

- emissive geometry 在 Falcor 里不是 analytic light，不能靠 `gScene.getLight()` 覆盖
- 如果省略这部分，和 `PathTracer` 的 direct-light 参考图比较时通常会偏暗

### 3. Environment light

当前实现：

- 使用 `EnvMapSampler` 对环境贴图做 importance sample
- 使用 `Le / pdf` 恢复无偏估计
- 对 sampled direction 发一条到远处的 visibility ray
- 若无遮挡则累加 BSDF 贡献

这样做的原因是：

- 把 env map 只当背景显示是不够的
- surface hit 时如果不显式采 env，结果也会系统性偏暗

---

## 为什么当前 baseline 会和 `PathTracer` 还有轻微差异

即使补上 analytic + emissive + env，当前 baseline 和 `PathTracer` 的单帧表现仍可能不完全一样。  
主要原因不是“漏光源”，而是“采样策略不同”。

`PathTracer` 更接近下面这种做法：

- 在 env / emissive / analytic 三类光之间随机选一种
- 对选中的一种采样
- 再用 selection probability 做补偿

而当前 baseline 是：

- analytic 采一次
- emissive 采一次
- env 采一次

这两种方案在均值上都可以是无偏的，但：

- 单帧噪声分布不同
- 收敛速度不同
- 视觉观感可能不同

当前选择“三类分开采一次”的原因是它更直观，也更适合作为后续 ReSTIR initial candidate 的过渡实现。

---

## 为什么这一步对后续 ReSTIR 很重要

后续真正实现 ReSTIR 时，`InitialCandidatePass` 会继续演化成：

- 生成初始候选 light sample
- 维护 reservoir
- 输出候选相关的权重和 metadata

但不管后面 reservoir 怎么加，下面这些逻辑都不会消失：

- 表面数据恢复
- direct-light 候选采样
- visibility ray
- BSDF / radiance 评估

因此，这一版 baseline 不是临时 throw-away code，而是后续 ReSTIR DI 的直接前身。

---

## Review 时建议重点关注什么

### 1. 输入输出语义是否稳定

重点确认：

- `InitialCandidatePass` 后续是否继续以当前这组 G-buffer 输入为正式接口
- `output` 当前是否只承载 baseline radiance，而不是其它 debug 含义

### 2. scene lighting 状态和 sampler 生命周期是否合理

重点确认：

- env map 变化时是否正确重建 `EnvMapSampler`
- emissive materials / light collection 变化时是否正确更新 sampler
- scene render settings 开关和 shader defines 是否一致

### 3. 当前 sampling strategy 是不是“阶段性策略”

要明确当前实现是“为了对齐 direct-light baseline”：

- 没有 MIS
- 没有 reservoir
- 没有 temporal reuse
- 没有 spatial reuse

review 时不要把它误认为最终版 ReSTIR 采样策略。

---

## 后续扩展建议

最自然的演进顺序是：

1. 把 `InitialCandidatePass` 的输出从单纯 `output` 扩展为真正的 candidate/reservoir 结构。
2. 把 analytic / emissive / env 三类采样统一到一套“候选 light record”表示里。
3. 再引入 temporal reuse。
4. 再引入 spatial reuse。
5. 最后把 `FinalShadingPass` 改成真正消费 reservoir，而不是只传递 baseline radiance。

如果后面需要更贴近 `PathTracer` 的 direct-light 参考实现，可以优先考虑：

- 把三类独立采样改为“light-type selection + compensation”
- 引入 MIS
- 把 `EmissiveUniformSampler` 换成 `LightBVHSampler`

---

## 一句话总结

这次修改的本质不是“给骨架随便塞一点光照”，而是：

`把 InitialCandidatePass 从占位节点升级成后续 ReSTIR DI 可以直接继承的 direct-light baseline。`

它解决的是后续所有 reservoir/reuse 阶段都依赖的基础正确性问题。
