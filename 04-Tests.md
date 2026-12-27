# 样例目录和诊断答案

[入口](00-Start.md) · [文法](01-Features.md) · [自动检查脚本](check.py) · [机器可读答案](Examples/cases.json)

点击编号查看完整程序。把选中的 `.sy` 复制成 `testfile.txt`，先运行编译器。运行题再把输入交给 MARS。表内使用 JSON 字符串的表示方式，外侧双引号无需输入，`\n` 表示换行。`""` 表示无需输入。带「严格」的题运行编译器时加 `--strict-init`。

## 正常运行

| 源文件 | 要抓的错误或观察点 | 输入 | 期望输出 |
|---|---|---|---|
| [01-stream](Examples/01-stream.sy) | 先读 i 再用新下标写数组，最后按字符类型读入 | `"1\n42\nZ\n"` | `"1 42 Z\n"` |
| [02-declare](Examples/02-declare.sy) | 一条声明可有多个输入，旧拼写调用也可用 | `"12\n7\nK\n"` | `"19K"` |
| [03-output](Examples/03-output.sy) | 混合输出字符串、数组、字符及布尔格式 | `""` | `"Hi %d X\n0 1 10 A Hi\n"` |
| [04-swap](Examples/04-swap.sy) | 下标各自求一次，交换同址也不丢值 | `""` | `"932"` |
| [05-assign](Examples/05-assign.sy) | 六种复合赋值共用一次寻址 | `""` | `"1520"` |
| [06-update](Examples/06-update.sy) | 前置交新值，后置交旧值，首实参和 return 都能识别 | `""` | `"423342"` |
| [07-bits](Examples/07-bits.sy) | 按位二元与乘法同级，取反与逻辑非分开 | `"6\n"` | `"2 7 5 5 -7 22"` |
| [08-range](Examples/08-range.sy) | 真输入覆盖负数、反向、单点与左结合 | `"-2\n3\n"` | `"3 0 -2 30"` |
| [09-limits](Examples/09-limits.sy) | 大端点验证按低 32 位求和，检查距离的无符号除法 | `"-2147483648\n2147483647\n"` | `"-2147483648 -3 1 -2147483648"` |
| [10-power](Examples/10-power.sy) | 幂右结合，输入触发真正的循环，检查特殊指数 | `"2\n"` | `"512 1 0 4 1"` |
| [11-choice](Examples/11-choice.sy) | 未选中分支不自增、不读输入，三目可嵌套 | `""` | `"112"` |
| [12-logic](Examples/12-logic.sy) | 短路保留副作用次数，比较值可以赋值 | `""` | `"011110"` |
| [13-match](Examples/13-match.sy) | 选择值一次，首个命中胜出，后面的键和值均跳过 | `""` | `"3366"` |
| [14-branch](Examples/14-branch.sy) | unless 反转控制流，elif 串接，else 属于最近分支 | `""` | `"A15"` |
| [15-for](Examples/15-for.sy) | 循环头声明遮蔽外层名字，continue 去更新段 | `""` | `"95"` |
| [16-empty](Examples/16-empty.sy) | 逗号更新和省略三个段，break 必须生效 | `""` | `"13"` |
| [17-posttest](Examples/17-posttest.sy) | 后测两种循环的 continue 均去判断，退出极性相反 | `""` | `"42"` |
| [18-nesting](Examples/18-nesting.sy) | 内层 break 后必须恢复外层 continue 和 break | `""` | `"3"` |
| [19-times](Examples/19-times.sy) | 次数表达式只运行一次，负数不进循环 | `""` | `"4 12"` |
| [20-arrays](Examples/20-arrays.sy) | 数组长度、常量求和、运行时求和、按值遍历相互组合 | `""` | `"6 3 13 8"` |
| [21-chars](Examples/21-chars.sy) | 字符数组的长度包含空槽，求和零扩展，遍历可提前结束 | `""` | `"ABBA4131"` |
| [22-extreme](Examples/22-extreme.sy) | 比较选择、绝对值、限幅不重复求实参 | `"-5\n"` | `"5 -2 -3 7 -3"` |
| [23-constant](Examples/23-constant.sy) | 常量阶段含进制、幂、三目、匹配、区间及位运算 | `""` | `"4 11 4 5"` |
| [24-strict](Examples/24-strict.sy) | **严格**　严格检查支持间接长度、转义字符与未显式初始化 | `""` | `"683"` |
| [25-call](Examples/25-call.sy) | 多实参和递归检验跨调用值以及第五个参数 | `"3\n"` | `"24 6"` |
| [26-alias](Examples/26-alias.sy) | 无下划线字符输入仍返回 char | `"Q\n"` | `"Q"` |
| [27-shadow](Examples/27-shadow.sy) | 同名用户函数可覆盖运行库别名 | `""` | `"8"` |
| [28-charassign](Examples/28-charassign.sy) | 同类型字符的复合运算使用 i8 | `""` | `"B"` |
| [29-lazy](Examples/29-lazy.sy) | 条件中嵌套短路与惰性选择，未命中函数不得执行 | `""` | `"001"` |
| [30-combo](Examples/30-combo.sy) | 输入、数组、分支、循环与新二元运算综合练习 | `"4\n3\n4\n5\n0\n"` | `"34 12\n"` |
| [31-shifts](Examples/31-shifts.sy) | 加减比移位紧，移位比比较紧，负数两种右移不同 | `"-4\n1\n"` | `"-2 2147483646 8 8 1"` |
| [32-shiftmask](Examples/32-shiftmask.sy) | 常量和运行时均用移位量低五位 | `"33\n"` | `"-4 -4 1 7"` |
| [33-prototype](Examples/33-prototype.sy) | 原型允许前向调用和相互递归，同型原型可重复 | `""` | `"1001"` |
| [34-protoarray](Examples/34-protoarray.sy) | 数组形参签名一致，前向传递地址 | `""` | `"81"` |
| [35-side](Examples/35-side.sy) | 复合赋值先取左侧旧值，区间两端各自只算一次 | `""` | `"8 4 5"` |
| [36-switch](Examples/36-switch.sy) | switch 内 break 仅退出选择，continue 去外层 for 更新 | `""` | `"12"` |
| [37-sort](Examples/37-sort.sy) | 实际综合程序，输入四个数，冒泡排序并输出中间两项的和 | `"8\n0\n-1\n5\n"` | `"-1 0 5 8 \| 5\n"` |
| [38-operands](Examples/38-operands.sy) | 按位运算必须执行右侧，即使左侧足以决定数值 | `""` | `"0 -1 0 2"` |
| [39-values](Examples/39-values.sy) | 验证常量字符与标量条件，嵌套选择只走一条分支 | `""` | `"901"` |
| [40-computed](Examples/40-computed.sy) | 数组长度可用已有实体数组的长度表达式，名字遮蔽后恢复 | `""` | `"963"` |

## 诊断题

错误按源程序行号排序，每行只输出一项。错误题保留原始行号，注释在文件末尾。出现诊断后无需运行 MARS。

| 源文件 | 触发条件 | error.txt |
|---|---|---|
| [E01-const](Examples/E01-const.sy) | 输入不可写常量 | `"2 h\n"` |
| [E02-missing](Examples/E02-missing.sy) | 缺分号定位上一记号 | `"2 i\n"` |
| [E03-unknown](Examples/E03-unknown.sy) | 自减未声明名字 | `"2 c\n"` |
| [E04-array](Examples/E04-array.sy) | 整数组不可自增 | `"2 e\n"` |
| [E05-mix](Examples/E05-mix.sy) | 交换两端必须同型 | `"2 e\n"` |
| [E06-update](Examples/E06-update.sy) | 字符不能自减 | `"2 e\n"` |
| [E07-match](Examples/E07-match.sy) | 匹配缺默认值 | `"2 d\n"` |
| [E08-foreach](Examples/E08-foreach.sy) | 遍历接收者不可为常量 | `"2 h\n"` |
| [E09-scope](Examples/E09-scope.sy) | for 循环外的变量不可见 | `"2 c\n"` |
| [E10-break](Examples/E10-break.sy) | 离开循环后恢复深度 | `"2 m\n"` |
| [E11-bin](Examples/E11-bin.sy) | 非法二进制尾数 | `"2 a\n"` |
| [E12-hex](Examples/E12-hex.sy) | 非法十六进制前缀 | `"2 a\n"` |
| [E13-format](Examples/E13-format.sy) | 格式数量也统计布尔格式 | `"2 l\n"` |
| [E14-type](Examples/E14-type.sy) | 布尔格式要求整数 | `"2 e\n"` |
| [E15-fixed](Examples/E15-fixed.sy) | 长度运算拒绝标量 | `"2 e\n"` |
| [E16-static](Examples/E16-static.sy) | 静态声明不可运行时输入 | `"2 e\n"` |
| [E17-arg](Examples/E17-arg.sy) | 限幅必须有三个参数 | `"2 d\n"` |
| [E18-paren](Examples/E18-paren.sy) | 缺右括号仍可恢复 | `"2 j\n"` |
| [E19-bracket](Examples/E19-bracket.sy) | 下标缺右方括号 | `"2 k\n"` |
| [E20-assign](Examples/E20-assign.sy) | 复合赋值也查只读 | `"2 h\n"` |
| [E21-bit](Examples/E21-bit.sy) | 按位乘法层只允许整数 | `"2 e\n"` |
| [E22-choice](Examples/E22-choice.sy) | 三目未选一臂也查类型 | `"2 e\n"` |
| [E23-loop](Examples/E23-loop.sy) | 次数不能是字符 | `"2 e\n"` |
| [E24-void](Examples/E24-void.sy) | 空返回值不能输出 | `"2 e\n"` |
| [E25-strict](Examples/E25-strict.sy) | **严格**　严格模式同时检测少填、超长、空列表与终止零 | `"3 o\n4 o\n5 o\n6 o\n"` |
| [E26-param](Examples/E26-param.sy) | 形参数组只有地址，拒绝推断长度 | `"1 e\n"` |
| [E27-prototypes](Examples/E27-prototypes.sy) | 带数组标记的签名冲突 | `"2 e\n"` |
| [E28-undefined](Examples/E28-undefined.sy) | 原型在文件结束仍没有定义 | `"1 c\n"` |
| [E29-duplicate](Examples/E29-duplicate.sy) | 重复函数体报重定义 | `"2 b\n"` |
| [E30-shift](Examples/E30-shift.sy) | 移位不接受字符 | `"2 e\n"` |
| [E31-global](Examples/E31-global.sy) | 全局初始化不能读输入 | `"1 p\n"` |
| [E32-const](Examples/E32-const.sy) | 变量做 const 初值 | `"2 p\n"` |
| [E33-length](Examples/E33-length.sy) | 变量不能决定声明数组长度 | `"2 p\n"` |
| [E34-effect](Examples/E34-effect.sy) | 常量位置检查未选中的副作用 | `"2 p\n"` |
| [E35-empty](Examples/E35-empty.sy) | 内建参数表为空时给出数量诊断 | `"2 d\n"` |
| [E36-constarray](Examples/E36-constarray.sy) | 编译期求和只接受常量数组 | `"2 p\n"` |

## 错误字母与适用范围

| 字母 | 本版对应情况 | 首查位置 |
|---|---|---|
| a | 包括非法进制、前缀缺数、超出存储上限 | Lexer.readNumber、addError |
| b、c | 重名或重复定义、未定义名字。仅有原型缺定义也按 c 练习 | scopeFindLocal、scopeLookup、semanticAnalyze |
| d、e | 实参数量或类型错误。内建的个数、数组形参和标量限制也在这里 | analyzeCall、analyzeExpr、fixedArray |
| f、g | void 带值返回、非 void 函数末尾缺 return | analyzeStmt、analyzeFunction |
| h | 写入只读目标 | writable 或赋值路径 |
| i、j、k | 缺分号、右小括号、右中括号 | Parser.expect、previousLine |
| l | printf 占位符个数不符 | analyzePrintf |
| m、n | 非法循环或选择跳转、重复选择标签 | analyzeStmt、analyzeSwitch |
| o | 自拟的严格数组初值数量错误，开关开启且前端无其他错误时检查 | initializerCount、declaration |
| p | 自拟的常量位置依赖运行时操作 | checkConstantSource |

**测试边界**　运行题共有 40 个，诊断题共有 36 个。check.py 的 152 项包括每题的两种优化配置。MARS 执行其中 80 项，其余 72 项核对诊断。Clang 另外运行 40 份样例各自的优化前后 IR。不可把重复运行次数当作不同试题数。

**已知限制**　继承一维数组和本课的类型约束，原型参数要写名字。不提供完整 C 的转换、赋值表达式和任意坏语法恢复。原文法没有规定的语法错误可能直接停止。数组越界、除数为零、非正数组长度等不保证有标准诊断。使用字符串输出时需自行确保字符数组以零结束。未验证考场 Windows 真机或线上 Judge。
