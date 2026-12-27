# 具体改动与移植依赖

[入口](00-Start.md) · [按文法定位](01-Features.md) · [怎样仿写](02-Transfer.md) · [完整文本差异](Changes.patch)

以已支持 `++` 的 Increment 源码为比较起点。22 项工程文件中改动 10 项。`++`、基础 printf、while、switch、英文 IR 留档、寄存器分配与竞速开关来自原工程。本版单独扩展了 `--` 和新文法。差异文件提供两侧上下文，开头 `+` 表示加入，`-` 表示移除，`@@` 提供对应行段。不要把差异标记当 C 代码粘贴。

## 只需要一个功能时

| 想带走的部分 | 最小联动范围 |
|---|---|
| cin | Token、关键词与 `>>`、语句分支、writable、address、writeAt。可直接复用 get_int 和 get_char |
| bitxor | Token、Lexer、parseMulExp、analyzeExpr、constant、expression、二元 IR 辅助、Mips.translate 与 arithmetic。fold 可在跑通后补 |
| 三目 | `?`、Exp、常量与语义判断、chooseIR、scratch、writeAt、readAt、condition。`:` 原来已有 |
| 新循环 | Token、Lexer、parseStmtPart、analyzeStmt、statement。for 再带 parseClause、assignmentStart、walk 和环境管理 |
| 数组内建 | Symbol.isParameter、形参登记、fixedArray、isExpStart、parseUnaryExp、analyzeExpr、constant、expression，求和另看 sumIR 和 indexedIR |
| 函数原型 | parseFuncDef、Symbol.pendingDefinition、visitNode、analyzeFunction、semanticAnalyze、functions、function。collect 只收定义 |
| 严格初值 | Compiler.c、Codegen.h、Codegen.c 同步改接口和命令行。前置诊断会阻止生成，混合报错题须将长度求值前移 |

## 文件目录

### Token.h

新增关键字和运算符枚举。保留原有自增记号 BET。

[Token.h · 扩展记号 L23](Token.h#L23)

### Lexer.c

加入 24 个关键字，长符号优先，支持二进制和十六进制字面量。

[Lexer.c · 关键字 L25](Lexer.c#L25) → [Lexer.c · tokenTypeName L86](Lexer.c#L86) → [Lexer.c · readNumber L446](Lexer.c#L446) → [Lexer.c · pairType L609](Lexer.c#L609) → [Lexer.c · nextToken L646](Lexer.c#L646)

### Parser.c

新增左结合移位层、右结合幂、三目、内建、输入输出、赋值、循环、函数声明。旧 parseStmt 保留为包装入口。

[Parser.c · isExpStart L763](Parser.c#L763) → [Parser.c · parseUnaryExp L522](Parser.c#L522) → [Parser.c · parsePowExp L639](Parser.c#L639) → [Parser.c · parseMulExp L656](Parser.c#L656) → [Parser.c · parseShiftExp L1498](Parser.c#L1498) → [Parser.c · parseExp L726](Parser.c#L726) → [Parser.c · parseVarDef L822](Parser.c#L822) → [Parser.c · parseClause L943](Parser.c#L943) → [Parser.c · parseStmtPart L996](Parser.c#L996) → [Parser.c · parseFuncDef L1432](Parser.c#L1432)

### Symbol.h

增加形参和待定义状态。数组形参不能直接推出长度。

[Symbol.h · 形参 L49](Symbol.h#L49) → [Symbol.h · 函数原型 L53](Symbol.h#L53)

### Semantic.c

检查可写性、常量来源、操作数类型、循环深度、数组属性、库别名、原型兼容性。

[Semantic.c · initRuntime L176](Semantic.c#L176) → [Semantic.c · writable L336](Semantic.c#L336) → [Semantic.c · fixedArray L365](Semantic.c#L365) → [Semantic.c · analyzeExpr L383](Semantic.c#L383) → [Semantic.c · checkConstantSource L704](Semantic.c#L704) → [Semantic.c · registerVarDef L739](Semantic.c#L739) → [Semantic.c · analyzeFunction L794](Semantic.c#L794) → [Semantic.c · analyzePrintf L955](Semantic.c#L955) → [Semantic.c · analyzeStmt L1094](Semantic.c#L1094) → [Semantic.c · semanticAnalyze L1364](Semantic.c#L1364)

### Codegen.h

将诊断表与严格初值选项传给生成器，其他调用方也要更新参数。

[Codegen.h · 接口 L12](Codegen.h#L12)

### Codegen.c

实现常量与运行时两条路径，补充寻址读写、控制流、输入声明、数组与原型。

[Codegen.c · constantChar L362](Codegen.c#L362) → [Codegen.c · constant L407](Codegen.c#L407) → [Codegen.c · readAt L801](Codegen.c#L801) → [Codegen.c · writeAt L810](Codegen.c#L810) → [Codegen.c · scratch L817](Codegen.c#L817) → [Codegen.c · binaryIR L826](Codegen.c#L826) → [Codegen.c · rangeSum L857](Codegen.c#L857) → [Codegen.c · powerIR L880](Codegen.c#L880) → [Codegen.c · chooseIR L927](Codegen.c#L927) → [Codegen.c · matchIR L952](Codegen.c#L952) → [Codegen.c · extremeIR L994](Codegen.c#L994) → [Codegen.c · sumIR L1012](Codegen.c#L1012) → [Codegen.c · expression L1045](Codegen.c#L1045) → [Codegen.c · condition L1347](Codegen.c#L1347) → [Codegen.c · print L1415](Codegen.c#L1415) → [Codegen.c · initializerCount L1558](Codegen.c#L1558) → [Codegen.c · declaration L1572](Codegen.c#L1572) → [Codegen.c · statement L1825](Codegen.c#L1825) → [Codegen.c · function L2301](Codegen.c#L2301) → [Codegen.c · functions L2506](Codegen.c#L2506) → [Codegen.c · codegenWrite L2541](Codegen.c#L2541)

### Optimize.h

按位和移位的常量折叠。要放在零除数检查之前。

[Optimize.h · fold L39](Optimize.h#L39)

### Mips.c

接通 and、or、xor、shl、ashr、lshr 六条 IR 操作。

[Mips.c · translate L1220](Mips.c#L1220) → [Mips.c · arithmetic L895](Mips.c#L895)

### Compiler.c

处理 --strict-init，新增诊断时不保留无效目标。

[Compiler.c · configure L218](Compiler.c#L218) → [Compiler.c · generateTarget L266](Compiler.c#L266) → [Compiler.c · main L311](Compiler.c#L311)

## 单独加入的资料

- 6 份 Markdown，从 `00-Start.md` 开始。行号以包内未修改的源码为准。
- `Examples/` 放 76 个有注释的 `.sy` 样例和一份 `cases.json`。扩展名与工程的 `.c` 分开，避免构建时混入样例。
- `check.py` 在临时目录重编并测两种配置。缺少模拟器时明确显示仅生成与诊断检查。
- `Changes.patch` 只记录上述 10 个源码文件的改动。当前包已经应用全部变更，不需要再执行补丁。
- `Print.css` 供选择打印样式。工程配置与手册不依赖联网资源。
