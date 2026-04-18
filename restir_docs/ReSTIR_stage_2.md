# 2. 定义你的核心数据结构
这一段如果没想清楚，后面所有 temporal/spatial reuse 都会乱。

## A. LightSample
最少包含：

- light ID / emissive triangle ID
- sampled point on light
- light normal / emission
- 生成该样本时所需的 PDF 信息
- 用于评估 $\hat p$ 的必要字段

你的目标不是把“光”当成一个编号，而是把它当成一个**可在当前 shading point 上重新评估 target function 的候选样本**。
## B. SurfaceData
最少包含：

- world position
- world normal
- depth
- material params
- motion vector（后面 temporal 用）
- instance/object ID 或 primitive ID（后面做 history validity 很有用）

## C. Reservoir
这是 ReSTIR 的心脏。你至少要存：

- y：当前被选中的样本
- wsum：累积选择权重和
- W：最终贡献权重
- M 或“confidence/effective sample count”近似
- 可选：source pixel、age、source frame、cached target value

“Gentle Introduction to ReSTIR”里明确指出，Weighted Reservoir Sampling 适合以流式方式处理样本，不必存所有候选；而历史长度章节又强调，temporal reuse 里不能一直把“当前”和“上一帧”看成等权，通常需要把样本带着某种 **confidence/effective sample count** 往后传，并且实际实现里往往要 cap 这个 confidence 来抑制相关性。

## D. History Buffer
你至少需要两套 ping-pong：

- 当前帧 reservoir buffer
- 上一帧 reservoir buffer

以及配套的：

- previous depth / normal / object ID
- previous motion-reprojectable surface data
