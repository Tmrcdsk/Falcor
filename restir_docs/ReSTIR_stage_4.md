# 4. 给 RIS 加“canonical sample / support coverage”意识

这是很多人第一次做 ReSTIR 时最容易忽略的地方。

教程里明确提醒：**canonical sample 能完整覆盖 target function 的 support，而从邻居或历史重用来的样本不一定能。**比如可见性变了、表面变了、法线差异太大，某些 reused sample 在当前像素根本不该被视为有效候选。

所以你在代码里要养成一个习惯：

- 每一帧、每个像素，都先生成自己的新候选。
- temporal/spatial reuse 只能是在此基础上“再加入更多候选来源”，不能完全替代当前像素自己的 canonical input。

这一点如果没守住，后面 temporal/spatial 一旦遇到遮挡变化，结果就会莫名其妙地偏。
