# 1. 先做“无 ReSTIR”的直接光 baseline
先别碰 reservoir。

## 你要实现的内容
每个像素：

1. 拿到表面点信息。
2. 采样一个光源候选。
3. 做一次 shadow/visibility 查询。
4. 评估一次直接光贡献。
5. 输出结果。

## 你必须拿到的表面数据
最少要有：

- world position
- world normal
- 深度
- 材质的基础反射参数
- view direction 或从 camera 位置可恢复的信息

Chris Wyman 的 DXR/Falcor 教程里，最基础的 G-buffer pass 就会输出 world position、world normal、diffuse、spec/roughness 和 z-buffer，这正好够你做最小 direct lighting。

## 在 Falcor 里怎么做更顺
你可以用这个思路：

- 先用 raster/G-buffer pass 产生表面信息，再在后续 compute/ray pass 里做阴影查询。

Falcor 官方 PathTracer 也说明了它是全屏 compute + ray tracing 的结构，并且 visibility rays 用的是 TraceRayInline，这和你后面做 direct-light visibility 查询的思路高度一致。

## 这一阶段的验收标准
你必须做到：

- 单光源场景结果正确。
- 多光源场景下，虽然噪声很大，但平均亮度不离谱。
- camera 不动时，长时间 accumulate 后能逼近参考图。

## 参考图怎么做
Falcor 自带 PathTracer 可以作为 direct-light 的高样本参考：文档明确写了，当各类 bounce 设为 0 时，只计算 direct illumination；低 spp 图像还可以通过后续 AccumulatePass 逐步累积。你可以用它来做“真值近似”，但别用它来替你实现 ReSTIR。