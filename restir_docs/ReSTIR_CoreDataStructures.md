# ReSTIR DI 核心数据结构说明

## 目标

这份文档对应当前第二阶段引入的核心数据结构，主要代码位于：

- `Source/RenderPasses/ReSTIR/ReSTIRData.slangh`
- `Source/RenderPasses/ReSTIR/GBufferPass.cpp`
- `Source/RenderPasses/ReSTIR/GBufferPass.cs.slang`

它的目的不是解释完整 ReSTIR 数学推导，而是帮助后续阅读代码的人快速回答这几个问题：

1. 当前工程里 ReSTIR DI 的“核心数据”到底有哪些。
2. 每个结构体里的字段分别代表什么。
3. 这些字段现在已经在哪里被生产，后面又准备在哪里被消费。
4. 哪些字段是当前阶段真正会用到的，哪些字段是为后续 temporal/spatial reuse 预留的。

当前阶段仍然遵循“最小可行实现”原则：

- 先把数据契约定清楚。
- 先把最关键的字段落到代码里。
- 不提前引入过多压缩、打包、MIS 或复杂 reservoir 变体。

---

## 为什么第二阶段要先定义数据结构

在 ReSTIR DI 里，真正复杂的不是“写一个公式”，而是让每一帧、每一个 pass 都在传递同一种语义的数据。

如果这一步不先做清楚，后面很容易出现这些问题：

- `InitialCandidatePass` 产出的“候选样本”语义不完整，后面 temporal reuse 无法复算 target function。
- `GBufferPass` 输出的信息不够，history validity 判断会变成拍脑袋。
- reservoir 里保存了某些值，但后面 `FinalShadingPass` 根本不知道这些值是“采样 PDF”还是“目标 PDF”。

所以第二阶段真正要做的事，不是“直接把 temporal/spatial 写出来”，而是先定义好：

- Light sample 长什么样
- Surface data 长什么样
- Reservoir 最少需要保存什么
- History buffer 至少要传递什么

这一步是后面所有 ReSTIR pass 的共同语言。

---

## 当前代码里的公共头：`ReSTIRData.slangh`

当前第二阶段的核心结构都集中在：

- [ReSTIRData.slangh](../Source/RenderPasses/ReSTIR/ReSTIRData.slangh)

这样做的原因是：

- `InitialCandidatePass`
- `TemporalResamplingPass`
- `SpatialResamplingPass`
- `FinalShadingPass`

后面都会共享这些结构定义。  
如果把它们散落在各个 pass 自己的 shader 里，后面一改字段语义就会失控。

---

## 1. `ReSTIRLightType`

定义位置：

- [ReSTIRData.slangh:33](../Source/RenderPasses/ReSTIR/ReSTIRData.slangh#L33)

当前代码使用的是作用域枚举：

- `enum class ReSTIRLightType : uint32_t`

当前定义了四种类型：

- `ReSTIRLightType::Invalid`
- `ReSTIRLightType::Analytic`
- `ReSTIRLightType::Emissive`
- `ReSTIRLightType::Environment`

注意这里和最开始文档草稿里的旧写法不同。现在代码里不再使用：

- `ReSTIRLightTypeInvalid`
- `ReSTIRLightTypeAnalytic`
- `ReSTIRLightTypeEmissive`
- `ReSTIRLightTypeEnvironment`

而是统一使用带作用域的写法，并在写入 `uint lightType` 字段时显式转换，例如：

- `sample.lightType = uint(ReSTIRLightType::Invalid);`

### 设计意图

这不是“为了枚举好看”，而是为了明确一个事实：

`ReSTIR 的候选样本不是统一来源的。`

在当前 baseline 里，直接光已经来自三类源：

- analytic light
- emissive mesh light
- env light

所以后面 reservoir 里保存的 `y` 不能只靠一个 `lightID` 来解释，必须先知道：

- 这是哪一类光
- 后面应该按哪一类方式重新评估

### 使用规范

- `ReSTIRLightType` 在逻辑上是枚举，在存储上当前按 `uint` 保存。
- 推荐写法是：
  - 比较时：`sample.lightType == uint(ReSTIRLightType::Analytic)`
  - 写入时：`sample.lightType = uint(ReSTIRLightType::Environment)`
- `Invalid` 只用于空 reservoir / 无效样本初始化。
- 后面任何 pass 如果读到 `Invalid`，都应把它视为“当前 reservoir 中没有合法候选”。
- 不要把 `Environment` 强行塞进 `lightID`；环境光本质上没有 scene analytic light 的索引语义。

---

## 2. `ReSTIRLightSample`

定义位置：

- [ReSTIRData.slangh:46](../Source/RenderPasses/ReSTIR/ReSTIRData.slangh#L46)

这是第二阶段最重要的结构之一。

### 核心思想

不要把它理解成“一个灯的编号”。  
要把它理解成：

`一个已经被采样出来、并且后面可以在当前 shading point 上重新评估 target function 的候选样本。`

这也是 ReSTIR DI 和传统“只存 light index”思路的关键区别。

### 当前字段说明

#### `uint lightType`

候选样本的类型，对应 `ReSTIRLightType`，实际按 `uint` 存储。

作用：

- 决定后续如何解释这个样本
- 决定后续 shading / reuse 时走哪条逻辑

#### `uint lightID`

解析光的 ID。  
只对 `Analytic` 有明确语义。

当前约定：

- 对 analytic light：保存 scene light index
- 对其它类型：填 `kInvalidReSTIRID`

#### `uint instanceID`

为几何相关光源保留的实例 ID。

当前阶段它主要是“预留字段”，因为：

- emissive light 后面可能不止需要 triangle ID
- 有些场景下同一个 primitive index 放在不同 instance 上语义不一样

最小实现里它暂时不是主字段，但保留它可以避免后面重构 sample identity。

#### `uint primitiveID`

当前主要对应 emissive triangle 的 primitive ID。

作用：

- 标识 geometry-backed light sample
- 后面若需要重算 emissive hit 的 PDF 或做 light identity 判断，这个字段会直接用到

#### `float3 posW`

采样到的光源空间点在世界空间的位置。

作用：

- 让后续 shading / visibility 能直接用这个点重新构造连线
- 对 emissive light 尤其重要

注意：

- 对 environment light，这个点不一定有实际几何意义
- 所以后面消费时不能默认所有 light sample 都有“真实光点”

#### `float distance`

从 shading point 到样本的距离，或者一个大距离哨兵值。

作用：

- 构造 visibility ray
- 后面 shading 时避免重复计算

当前约定：

- analytic / emissive：是真实距离
- environment：通常可用“大到近似无穷”的值

#### `float3 normalW`

光源点的法线。

作用：

- 对 emissive geometry 样本，后面可能用于重新计算几何项或方向相关判断

对 analytic/env 来说，它可能没有强语义，因此消费时必须先看 `lightType`。

#### `float pdf`

生成该候选样本时使用的 PDF。

作用：

- 恢复无偏权重
- 后面 reservoir update / target 归一化都要用到

重要约定：

- 这里存的是“生成样本时的采样 PDF”
- 它不是 target PDF
- 也不是最终 reservoir 的 `W`

#### `float3 radiance`

样本携带的 radiance 项。

它的目标是让候选样本足够自描述，后面在 shading 时不必再反查太多外部状态。

当前阶段这是一个“未来会更重要”的字段：

- 现在还没在完整 reservoir 流程里用起来
- 但后面一旦开始把 baseline 的 candidate 真正写进 reservoir，这个字段就会变得直接可用

#### `float targetPdf`

缓存的目标分布估计值。

对应文档里说的“用于评估 p-hat 的必要字段”。

为什么不能只存 `pdf`：

- `pdf` 是“你怎么采到它的”
- `targetPdf` 是“它对于当前 shading point 有多重要”

ReSTIR 的 reservoir 更新和最终 `W` 都更接近围绕后者组织。

### 使用规范

- `ReSTIRLightSample` 应该足够自描述，能支持后续在当前 shading point 上重评估。
- 不要把它退化成只存 `lightID` 的轻量结构，那样 temporal/spatial reuse 很快就不够用了。
- 但当前阶段也不要过早往里塞过多缓存字段，例如复杂 MIS 权重、多个 BSDF term 分解等。

---

## 3. `ReSTIRSurfaceData`

定义位置：

- [ReSTIRData.slangh:65](../Source/RenderPasses/ReSTIR/ReSTIRData.slangh#L65)

这个结构体对应“当前像素的最小表面信息”。

### 设计意图

当前阶段没有引入单独的 packed surface buffer。  
而是先让这个结构体和 `GBufferPass` 实际输出的纹理语义保持一致。

这样好处是：

- 结构定义清楚
- 生产者已经存在
- 后面 temporal/spatial 可以直接按这些字段消费

### 当前字段说明

#### `float3 posW`

世界空间位置。

作用：

- shading point 的核心定位信息
- 后面 spatial neighbor / temporal reprojection 都会用到

#### `float depth`

当前是线性深度，具体实现是 camera 到 `posW` 的距离。

作用：

- 后面做 history validity
- 后面做邻域一致性判断

注意：

- 这里当前不是 NDC depth
- 后面如果算法更适合 view-space z，可以新增字段，不建议直接偷偷改语义

#### `float3 normalW`

世界空间法线，当前来自 `sd.frame.N`。

作用：

- BSDF 评估
- temporal/spatial validity

#### `uint instanceID`

几何实例 ID。

作用：

- temporal history validity
- 避免“同屏位置接近但实际不是同一物体”的错误复用

这个字段是第二阶段很关键的补充，因为它不再让 history validity 只靠深度和法线。

#### `float4 diffuseOpacity`

基础反射参数之一。当前 alpha 位先保留了 opacity 位置，但最小实现里主要使用 diffuse albedo。

作用：

- 后面 shading / material consistency 检查

#### `uint primitiveID`

primitive ID。

作用：

- 比 `instanceID` 更细粒度地标识表面
- temporal validity 时很有用

如果后面你发现只靠 `instanceID` 还不够稳定，这个字段会非常关键。

#### `float4 specRough`

当前编码：

- `xyz` = specular reflectance
- `w` = roughness

作用：

- 后面 shading
- 若后面做更严格的 history compatibility，也能用来检查材质是否显著变化

#### `float3 viewW`

视线方向。

作用：

- 后面 shading 时避免重新从相机位置和 `posW` 恢复
- 有助于保持和当前 baseline 的输入一致

#### `float2 motionVector`

运动矢量。

这是第二阶段明确要求补上的字段，因为 temporal reuse 后面一定会用到。

当前语义：

- 由 `VBufferRT.mvec` 提供
- 在 `GBufferPass` 中透传为 `motionVec`

#### `uint valid`

有效位。

作用：

- 给后续 history / reprojection 一条简单明了的早退路径

### 当前生产位置

这些字段当前不是停留在定义层面，已经由：

- [GBufferPass.cpp](../Source/RenderPasses/ReSTIR/GBufferPass.cpp)
- [GBufferPass.cs.slang](../Source/RenderPasses/ReSTIR/GBufferPass.cs.slang)

实际输出为纹理。

对应的新增 G-buffer 输出有：

- `motionVec`
- `instanceID`
- `primitiveID`

### 使用规范

- `ReSTIRSurfaceData` 是后续 temporal/spatial validity 的基础。
- 当前阶段不要急着把它压缩成过度复杂的 packed layout。
- 如果后面新增字段，优先先明确语义，再考虑打包优化。

---

## 4. `ReSTIRReservoir`

定义位置：

- [ReSTIRData.slangh:83](../Source/RenderPasses/ReSTIR/ReSTIRData.slangh#L83)

这是 ReSTIR 的核心结构。

### 当前字段说明

#### `ReSTIRLightSample y`

当前被 reservoir 选中的样本。

这是 reservoir 的“内容本体”。

#### `float wSum`

累计进入 reservoir 的权重和。

作用：

- 实现 weighted reservoir sampling
- 后续计算最终 `W`

#### `float W`

最终贡献权重。

当前 helper `finalizeReSTIRReservoir()` 里采用的最小公式是：

- `W = wSum / (targetPdf * M)`

这是当前阶段最容易理解的形式。

#### `float M`

有效样本数 / confidence 的最小近似。

为什么不是只存整数计数：

- 原始论文和很多工程实现里，temporal reuse 都不会简单把“历史样本”和“当前样本”永远等权对待
- 后续经常会对 confidence 做 clamp，或者让它变成非严格整数意义的“effective sample count”

所以这里一开始就把它定义成 `float`，避免后面重构字段类型。

#### `float cachedTargetPdf`

缓存 target PDF。

作用：

- 后面 shading 时避免重复计算
- 后面 debug 时更容易检查 reservoir 是否正常

#### `uint age`

样本年龄，以帧计。

作用：

- temporal debug
- 后面若要做 age clamp / stale history reject，这个字段直接可用

#### `uint sourceFrame`

来源帧编号。

作用：

- debug reservoir 来源
- 后面如果要更明确地区分“当前生成”与“历史传播”也很方便

#### `int2 sourcePixel`

来源像素。

作用：

- debug
- temporal tracing

### 为什么当前 reservoir 字段刻意保持“显式而不压缩”

原因很简单：

- 当前阶段重点是把语义讲清楚
- 不是做极致带宽优化

如果现在就把 reservoir 打包成一堆位域和 `uint4`，后面读代码会非常痛苦。  
所以这一步故意偏“教学友好”。

---

## 5. `ReSTIRHistoryData`

定义位置：

- [ReSTIRData.slangh:95](../Source/RenderPasses/ReSTIR/ReSTIRData.slangh#L95)

这个结构很简单：

- `reservoir`
- `surface`

### 设计意图

它表达的是一个重要原则：

`history 不是只保存 reservoir 本身，还必须保存与之配套的 surface context。`

因为后面 temporal reuse 至少需要回答：

- 上一帧这个 reservoir 是从哪个 surface 来的
- reprojection 过来以后，这个 surface 还能不能复用

只保留 reservoir 而没有 surface data，history validity 会非常脆弱。

---

## 6. 初始化和 helper 函数

定义位置：

- [ReSTIRData.slangh:101](../Source/RenderPasses/ReSTIR/ReSTIRData.slangh#L101)

当前提供了几组最小 helper：

- `createInvalidReSTIRLightSample()`
- `createInvalidReSTIRSurfaceData()`
- `createEmptyReSTIRReservoir()`
- `updateReSTIRReservoir()`
- `finalizeReSTIRReservoir()`

### 为什么现在就提供 helper

因为这样可以尽早统一“空样本/空 reservoir”的约定，避免后面各个 pass 自己写各自的初始化逻辑。

### `updateReSTIRReservoir()`

当前逻辑是最标准的 weighted reservoir sampling 更新形式：

1. 累加 `wSum`
2. 累加 `M`
3. 以 `weight / wSum` 的概率替换当前样本

这里的 `randomUniform` 由调用方提供，是为了：

- 保持 helper 简单
- 不把随机数生成器强绑定到这个公共头里

### `finalizeReSTIRReservoir()`

当前只做最小工作：

- 缓存 `targetPdf`
- 根据 `wSum / (targetPdf * M)` 计算 `W`

这已经足够支持下一阶段开始真正把 candidate 写进 reservoir。

---

## 7. 当前代码里这些结构是怎么接到 GBuffer 的

第二阶段不是只写了 `ReSTIRData.slangh`，还同步把 `SurfaceData` 真正落到了 GBuffer 输出上。

### `GBufferPass` 新增输入

在：

- [GBufferPass.cpp:38](../Source/RenderPasses/ReSTIR/GBufferPass.cpp#L38)

新增了可选输入：

- `mvec`

原因：

- temporal reuse 后面一定要做 reprojection
- 所以 motion vector 现在就应该进入 surface-data 契约

### `GBufferPass` 新增输出

在：

- [GBufferPass.cpp:43](../Source/RenderPasses/ReSTIR/GBufferPass.cpp#L43)

新增了：

- `motionVec`
- `instanceID`
- `primitiveID`

这三项正好对应 `ReSTIRSurfaceData` 里后续 temporal validity 最重要的新字段。

### shader 里如何写这些字段

在：

- [GBufferPass.cs.slang:55](../Source/RenderPasses/ReSTIR/GBufferPass.cs.slang#L55)

当前流程是：

1. 先创建一个 `ReSTIRSurfaceData`
2. 从 `ShadingData` 填基础表面信息
3. 从 `HitInfo(vbuffer[pixel])` 解出：
   - `instanceID`
   - `primitiveID`
4. 如果有 `mvec` 输入，则透传 motion vector
5. 再把这些字段分别写回当前 GBuffer 输出纹理

这说明：

`ReSTIRSurfaceData` 不是纸面结构，而是已经和当前 render graph 中的真实纹理输出对齐了。`

---

## 8. `ReSTIRDI.py` 里相关接口约定

当前 graph 脚本里已经把这些新增字段接通并标记输出：

- [ReSTIRDI.py:14](../scripts/ReSTIRDI.py#L14)

新增连接：

- `VBufferRT.mvec -> GBufferPass.mvec`

新增调试输出：

- `GBufferPass.motionVec`
- `GBufferPass.instanceID`
- `GBufferPass.primitiveID`

这一步很重要，因为它让你可以在 Mogwai 里直接检查：

- motion vector 是否存在
- instance/primitive ID 是否合理

这对后面调 temporal reuse 非常关键。

---

## 9. 当前阶段的使用边界

虽然结构已经定义好了，但要明确：

### 已经正式成立的部分

- `LightSample / SurfaceData / Reservoir / HistoryData` 的字段语义
- `SurfaceData` 中 motion vector / instanceID / primitiveID 已经真实落地
- reservoir 的最小 helper 已可供后续 pass 使用

### 还没有真正进入生产使用的部分

- reservoir 还没有真正作为 pass 间主数据传递
- `InitialCandidatePass` 还没有输出 `ReSTIRLightSample` 或 `ReSTIRReservoir`
- temporal/spatial pass 还没有真正消费 `HistoryData`

也就是说，这一阶段的重点是：

`把语义和接口先钉住，而不是一次性把所有算法都写完。`

---

## 10. 后续扩展建议

按照当前代码结构，后面最自然的演进方式是：

1. 让 `InitialCandidatePass` 先从“输出颜色”升级为“输出候选样本 / reservoir 信息”。
2. 让 `TemporalResamplingPass` 开始真正使用：
   - `motionVec`
   - `instanceID`
   - `primitiveID`
   - `ReSTIRReservoir`
3. 让 `SpatialResamplingPass` 再消费相邻像素的 reservoir。
4. 最后由 `FinalShadingPass` 基于最终 reservoir 做 shading resolve。

如果后面要继续优化，可以考虑：

- 对 `ReSTIRLightSample` 做更紧凑的打包
- 对 `ReSTIRReservoir` 的 debug 字段做裁剪
- 把 `SurfaceData` 从多纹理形式收束成专门 buffer

但这些都建议放到算法真正跑起来以后再做。

---

## 一句话总结

当前第二阶段完成的不是“把 ReSTIR 写出来”，而是：

`先把 ReSTIR DI 后面所有阶段都要共享的最小数据语言定义清楚，并让其中最关键的 surface 信息已经在工程里真实存在。`

这一步决定了后面 temporal/spatial reuse 能不能写得清楚、稳、可调试。
