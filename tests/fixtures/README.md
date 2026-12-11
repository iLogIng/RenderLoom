# Fixtures

这些文件是 renderer 的**输入源码**，不是 golden 输出。文本统一使用简短英文。

## Math（15）

- 基础与排版：`fractions.tex`、`arrays.tex`、`align.tex`
- 符号与逻辑：`greek.tex`、`logic.tex`
- 微积分与级数：`calculus.tex`、`integral.tex`、`series.tex`
- 线性代数与分支：`matrix.tex`、`quadratic.tex`、`cases.tex`
- 文本与格式：`text.tex`、`formatting.tex`
- 行内：`inline.tex`
- CJK 回归：`cjk.tex`

## Mermaid（32 个类型）

```text
agentflow       architecture    block           c4
class           cynefin          er              eventmodeling
flowchart       gantt           gitgraph        ishikawa
journey         kanban          mindmap         packet
pie             quadrant        radar           railroad
requirement     sankey          sequence        state
swimlane        timeline        treemap         treeview
usecase         venn            wardley         xychart
```

其中 `swimlane` 使用 flowchart 语法和 swimlane layout；`railroad` 使用 EBNF 记法；
其余为 Mermaid 13 检测到的独立类型。

## Golden

golden 位于 [`../golden/`](../golden/)；更新必须显式执行：

```bash
cmake --build --preset dev --target test_golden
./build/dev/tests/test_golden --update
```

不要手工编辑 golden。
