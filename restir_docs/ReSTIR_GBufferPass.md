# ReSTIR GBufferPass Design Note

## 目标

这份文档记录 `Source/RenderPasses/ReSTIR/GBufferPass.h` 和 `Source/RenderPasses/ReSTIR/GBufferPass.cpp` 当前的设计目的、实现方式，以及为什么要从最初的“纯色清屏占位 pass”改成现在的“surface-data prepare pass”。

这份说明主要服务两个场景：

1. 后续 review `GBufferPass` 相关代码时，快速知道它为什么长这样。
2. 后续继续往 ReSTIR DI 里加功能时，知道哪些设计是临时兼容，哪些是为后续扩展预留的正式接口。

---

## 为什么要修改

在最初的骨架阶段，`GBufferPass` 只是一个最小占位 pass，唯一作用是输出一张固定颜色纹理，证明：

- `ReSTIR` 这个插件库能被 Mogwai 加载。
- render graph 能串起来。
- 后续几个 pass 的骨架可以先跑通。

但是进入 direct-light baseline 这一步之后，这种“清屏输出”已经不够用了。

ReSTIR DI 的后续阶段至少需要以下表面数据：

- world position
- world normal
- depth
- material base reflectance parameters
- view direction，或者可以从 camera 位置恢复的信息

也就是说，`GBufferPass` 的职责不能再只是“给 graph 一个可见输出”，而必须变成：

`把后续 direct lighting / ReSTIR reuse 需要的最小表面数据准备出来`

所以这次修改的本质，是把 `GBufferPass` 从“框架占位点”升级成“真正的数据准备阶段”。

---

## 为什么没有自己重写一个完整 GBufferRT

Falcor 仓库里已经有两套非常接近我们需求的现成能力：

1. `GBufferRT` / `VBufferRT`
2. `RTXDIPass` 里的 `LoadShadingData.slang` + surface preparation 逻辑

这次没有直接自己重写一套完整的 `GBufferRT`，原因有两个：

1. 现在的目标是为 ReSTIR DI 做最小可用的表面数据准备，而不是复制 Falcor 官方 G-buffer 实现。
2. 现成的 `vbuffer -> shading data` 路径已经是仓库里成熟且贴近 direct-lighting / RTXDI / ReSTIR 方向的方案，复用它更稳，也更容易和后续 pass 对齐。

因此当前 `GBufferPass` 的设计是：

- 图里先跑 `VBufferRT`
- `GBufferPass` 把 `VBufferRT.vbuffer` 当输入
- 在 compute shader 里通过 `LoadShadingData.slang` 恢复表面数据
- 再把后续 ReSTIR 需要的表面属性显式写到多个输出纹理

这比重新造一个几乎等价的 G-buffer 渲染器更轻、更可维护。

---

## 当前接口摘要

`GBufferPass` 的公开接口定义在 `Source/RenderPasses/ReSTIR/GBufferPass.h`。

### 输入

- `vbuffer`

它来自图里的 `VBufferRT.vbuffer`。

### 输出

- `output`
- `posW`
- `normW`
- `depth`
- `diffuseOpacity`
- `specRough`
- `viewW`

这些输出里：

- `posW / normW / depth / diffuseOpacity / specRough / viewW` 是后续 ReSTIR DI 真正需要的 surface data。
- `output` 是当前骨架阶段保留的兼容输出，方便后面的 `InitialCandidatePass` 继续用原来的单输入接口先串起来。

当前 `output` 写的是 `diffuseReflectionAlbedo`，原因是它比单纯清屏更有信息量，同时又不会过早绑定后续 direct-lighting 的实现细节。

---

## 为什么 `GBufferPass.h` 里新增了这些成员

这次在头文件里新增的成员，分别对应下面几个职责。

### `ref<Scene> mpScene`

原因：

- `LoadShadingData.slang` 和材质属性求值都依赖 `Scene`。
- `GBufferPass` 不再是纯 CPU 清屏 pass，而是会在 shader 里读取场景几何和材质信息。

### `ref<ComputePass> mpPrepareSurfaceDataPass`

原因：

- 当前实现不是 raster pass，也不是简单 blit，而是一个全屏 compute pass。
- 这个 compute pass 专门负责把 `vbuffer` 转成 surface data。

### `uint2 mFrameDim`

原因：

- shader 需要知道当前 frame size 来做像素级访问和越界判断。
- 这个值在 `compile()` 里由 `compileData.defaultTexDims` 更新。

### `bool mGBufferAdjustShadingNormals`

原因：

- Falcor 内部已有一套“是否调整 shading normal”的约定。
- 这里保留这个开关，是为了和已有 G-buffer / RTXDI / PathTracer 的表面数据准备方式保持一致，避免后面法线定义不一致导致结果难比较。

### `void recreatePrograms()`

原因：

- 当 scene 变化、geometry 变化、或者 shader 相关定义变化时，需要强制重建 compute program。
- 这是 Falcor 现有 render pass 的常见做法。

---

## 当前执行流程

`Source/RenderPasses/ReSTIR/GBufferPass.cpp` 当前大致做下面几件事。

### 1. `reflect()`

声明：

- 1 个输入：`vbuffer`
- 多个输出：`output / posW / normW / depth / diffuseOpacity / specRough / viewW`

这样 render graph 才知道要分配哪些纹理，以及哪些 pin 可以被后续 pass 或 Mogwai debug 输出消费。

### 2. `compile()`

把当前 graph 的默认输出尺寸记录到 `mFrameDim`。

这一步没有做复杂逻辑，目的是给 compute shader 一个稳定的 `frameDim`。

### 3. `setScene()`

记录当前场景引用，并把已有 compute program 失效。

原因是场景变了之后：

- shader module 列表可能变
- type conformance 可能变
- 材质和几何相关定义可能变

### 4. `execute()`

执行时的逻辑顺序是：

1. 如果没有 scene，清空所有输出并返回。
2. 如果 scene 的更新标志提示需要重新编译，销毁旧 program。
3. 取输入 `vbuffer`。如果没有连接，就清空输出并打 warning。
4. 从 render graph dictionary 里读取 `kRenderPassGBufferAdjustShadingNormals`。
5. 如果 compute pass 还没创建，就按当前 scene 和 defines 创建。
6. 绑定 scene、绑定 `vbuffer`、绑定所有输出纹理。
7. 运行 `GBufferPass.cs.slang`。

---

## Shader 做了什么

真正从 `vbuffer` 恢复表面数据的逻辑在：

`Source/RenderPasses/ReSTIR/GBufferPass.cs.slang`

它主要做了三件事。

### 1. 复用 `LoadShadingData.slang`

这一步不是重新发明一套 hit 恢复逻辑，而是直接走 `RTXDIPass` 已有的 helper：

- 从 `PackedHitInfo` 恢复当前像素命中的三角形信息
- 获取 `ShadingData`
- 得到 `sd.posW`、`sd.frame.N`、`sd.V`

### 2. 从材质系统里取最小 BSDF 属性

当前取的是：

- `diffuseReflectionAlbedo`
- `specularReflectance`
- `roughness`

这正好对应“最小 direct lighting / minimal ReSTIR DI”需要的基础反射参数。

### 3. 写出显式 surface data 纹理

当前写出：

- `posW = sd.posW`
- `normW = sd.frame.N`
- `depth = length(sd.posW - cameraPos)`
- `diffuseOpacity = diffuseReflectionAlbedo`
- `specRough = (specularReflectance, roughness)`
- `viewW = sd.V`

对于无效像素（背景），会把这些输出全部清成 0。

---

## 为什么 `depth` 当前是线性深度

当前 `depth` 的定义是：

`length(sd.posW - gScene.camera.getPosition())`

也就是相机到着色点的欧氏距离。

这样做的原因是：

- 对后续 direct-lighting / visibility / reservoir reuse 来说，线性深度通常比 NDC depth 更直接。
- 当前阶段的目标是准备 ReSTIR 所需的表面数据，不是复刻传统 z-buffer 语义。

注意：

- 如果后面 temporal reuse 或邻域判定更希望使用 NDC depth、view-space z 或 `linearZ + derivative`，这里可以再扩展一个新输出，而不一定要覆盖当前 `depth` 的语义。

---

## 为什么保留 `output`

严格从 ReSTIR 的数据准备角度说，`output` 不是必须的。

保留它的原因只有一个：

`兼容当前已经搭好的骨架链路`

现在的 `InitialCandidatePass / TemporalResamplingPass / SpatialResamplingPass / FinalShadingPass` 还是最小占位版，仍然使用单一的 `input/output` 接口。

如果这时候直接把 `GBufferPass` 改成只输出多张 surface data 纹理，而完全取消单一 `output`，那么：

- graph 需要同步大改
- 后续几个 pass 的接口也必须同时改
- 不利于一步一步推进

所以当前策略是：

- 正式 surface data 输出已经补齐
- 额外保留一个兼容输出 `output`
- 等后续 `InitialCandidatePass` 开始真正消费 `posW / normW / diffuseOpacity / specRough / viewW` 时，再把这条兼容链路逐步移除

这属于“为了迭代平滑保留的临时兼容层”。

---

## 为什么图里要加 `VBufferRT`

当前 `scripts/ReSTIRDI.py` 不再直接让 `GBufferPass` 当第一步自己生成所有数据，而是先加：

- `VBufferRT`
- 再接 `GBufferPass`

原因是当前 `GBufferPass` 的职责已经不是“生成可见性”，而是：

`基于可见性结果恢复 surface data`

这样职责边界更清晰：

- `VBufferRT` 负责 primary hit / visibility buffer
- `GBufferPass` 负责 surface reconstruction
- 后续 ReSTIR pass 负责 light candidate / reuse / shading

这和 Falcor 现有 `RTXDIPass` 的组织方式是同一思路。

---

## Review 时要重点关注什么

如果后面 review 这段代码，建议优先看下面几点。

### 1. 数据语义是否稳定

重点确认：

- `normW` 到底是 `sd.frame.N` 还是 guide normal
- `depth` 到底是线性深度还是 NDC depth
- `diffuseOpacity` 当前 alpha 是否真的应该是 1

这些都是后面 temporal / spatial reuse 会依赖的约定，最好尽早固定。

### 2. 当前是否复用了仓库现有成熟路径

本实现故意复用了：

- `LoadShadingData.slang`
- scene shader modules
- Falcor 的 optional output define 机制

review 时不要轻易把它改成完全自定义的一套，除非后面确实发现 Falcor 现有路径不满足需求。

### 3. `output` 是兼容层，不是最终接口

review 时不要把 `output` 当作后续 ReSTIR 的正式主数据接口。

真正应该被后续 pass 消费的是：

- `posW`
- `normW`
- `depth`
- `diffuseOpacity`
- `specRough`
- `viewW`

---

## 后续扩展建议

后面最自然的扩展顺序是：

1. 让 `InitialCandidatePass` 显式接收 `posW / normW / diffuseOpacity / specRough / viewW`，而不是继续只吃单个 `input`。
2. 如果 temporal reuse 需要，再给 `GBufferPass` 补：
   - motion vectors
   - material ID
   - guide normal
   - emissive
   - linearZ 或 plane distance 类信息
3. 如果要做更鲁棒的 temporal/spatial compatibility test，再考虑补：
   - roughness/material flags
   - instance ID / geometry ID
   - disocclusion mask

换句话说，当前这版 `GBufferPass` 是：

`能支撑 minimal direct-light / ReSTIR DI baseline 的第一版 surface-data pass`

它不是最终形态，但已经从“占位骨架”升级到了“后续各阶段可以真正消费的数据节点”。

---

## 当前结论

这次对 `GBufferPass.h/.cpp` 的修改，本质上是一次职责升级：

- 从“让 graph 有图可跑”
- 变成“给后续 ReSTIR DI 提供最小必需表面数据”

这样做的收益是：

- 后续 direct lighting baseline 可以开始写真实逻辑
- 以后做 temporal / spatial reuse 时不需要再回头重拆 G-buffer 结构
- review 时可以明确区分“兼容层”和“正式 surface data 接口”

如果后面要继续扩展，优先扩的是后续 pass 的输入契约，而不是再把 `GBufferPass` 退回到单输出 debug pass。
