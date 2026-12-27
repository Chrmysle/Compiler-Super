# Compiler Super · 考场入口

先看题面要你加的是语句、表达式、声明还是诊断，再点下表。源文件内每段代码下方有中文解释。按 `Ctrl+P` 输入 `Codegen.c:行号` 也能定位，Mac 使用 `Cmd+P`。改动后行号可能漂移，按函数名或 Token 搜索更稳。

[逐题改法](01-Features.md) · [从 printf 迁移与联动检查](02-Transfer.md) · [读 IR 和 MIPS](03-Backend.md) · [全部样例与答案](04-Tests.md) · [逐文件变更](05-Changes.md)

**先看这三组**　输入和左值看 01、02、06。新算符看 08 至 11。控制流看 14 至 18。只剩几分钟时，先从第一列跳到题面对应条目。

| 题面 | 本版写法 | 第一份样例 |
|---|---|---|
| [01 链式输入 cin](01-Features.md#f01) | `cin >> LVal { >> LVal } ;` | [01-stream](Examples/01-stream.sy) |
| [02 声明输入与库函数别名](01-Features.md#f02) | `int x=cin, y=getint(); char c=getchar();` | [02-declare](Examples/02-declare.sy) |
| [03 流式输出 cout](01-Features.md#f03) | `cout << Item { << Item } ;` | [03-output](Examples/03-output.sy) |
| [04 布尔格式 %b](01-Features.md#f04) | `printf("%b", Exp);` | [03-output](Examples/03-output.sy) |
| [05 交换 swap](01-Features.md#f05) | `swap(LVal, LVal);` | [04-swap](Examples/04-swap.sy) |
| [06 复合赋值](01-Features.md#f06) | `LVal += Exp;  -=  *=  /=  %=  ^=` | [05-assign](Examples/05-assign.sy) |
| [07 前置后置增减](01-Features.md#f07) | `++i   i++   --a[i]   a[i]--` | [06-update](Examples/06-update.sy) |
| [08 按位与、或、异或、取反](01-Features.md#f08) | `a bitand b   a bitor b   a bitxor b   a ^ b   ~a` | [07-bits](Examples/07-bits.sy) |
| [09 闭区间求和](01-Features.md#f09) | `a -> b` | [08-range](Examples/08-range.sy) |
| [10 快速幂与右结合新层](01-Features.md#f10) | `a ** b ** c` | [10-power](Examples/10-power.sy) |
| [11 移位与左结合新层](01-Features.md#f11) | `x shl n   x shr n   x ushr n` | [31-shifts](Examples/31-shifts.sy) |
| [12 最值、绝对值与限幅](01-Features.md#f12) | `a minof b   a maxof b   absval(x)   clamp(x,lo,hi)` | [22-extreme](Examples/22-extreme.sy) |
| [13 关系、逻辑作值和三目](01-Features.md#f13) | `a<b   a&&b   test ? yes : no` | [11-choice](Examples/11-choice.sy) |
| [14 多路匹配表达式](01-Features.md#f14) | `match(x,k1,v1,...,fallback)` | [13-match](Examples/13-match.sy) |
| [15 反条件与多分支](01-Features.md#f15) | `unless (Cond) Stmt [else Stmt]   if (...) ... elif (...) ...` | [14-branch](Examples/14-branch.sy) |
| [16 三段式 for](01-Features.md#f16) | `for (Init; Cond; Step) Stmt` | [15-for](Examples/15-for.sy) |
| [17 后测循环](01-Features.md#f17) | `do Stmt while (Cond);   repeat Stmt until (Cond);` | [17-posttest](Examples/17-posttest.sy) |
| [18 定次循环与数组遍历](01-Features.md#f18) | `times (n) Stmt   foreach (x : a) Stmt` | [19-times](Examples/19-times.sy) |
| [19 数组长度与求和](01-Features.md#f19) | `lenof(a)   sumof(a)` | [20-arrays](Examples/20-arrays.sy) |
| [20 进制与常量限制](01-Features.md#f20) | `0x2A   0B1010   const int n=2**3;` | [23-constant](Examples/23-constant.sy) |
| [21 严格数组初始化数量](01-Features.md#f21) | `Compiler.exe --strict-init` | [24-strict](Examples/24-strict.sy) |
| [22 函数原型、前向调用、互递归](01-Features.md#f22) | `int f(int x);   int f(int x){return x;}` | [33-prototype](Examples/33-prototype.sy) |

## 先跑一遍

在 VS Code 打开解压后的根目录。Windows PowerShell 中依次执行下列命令。已有自己的 testfile.txt 时请另用空白练习目录，下面的复制会替换它。

```powershell
gcc -std=c11 -O2 -Wall -Wextra *.c -o Compiler.exe
# 编译本目录下的八个 C 文件，修改源代码后重新执行。
Copy-Item .\Examples\07-bits.sy .\testfile.txt
# 编译器从当前目录的 testfile.txt 读取待编译程序。
.\Compiler.exe --opt
# 生成优化前后的 IR 和本次 MIPS。
Get-Content .\error.txt
# 正常时应为空，出现行号和错误码时先修源程序。
java -jar .\mars-2026-BUAA.jar --no-copyright --messages-to-stderr mips.txt
# 将课程模拟器放在当前目录或换成已有路径，程序等待时输入整数 6 并回车。
```

样例 07 应打印 `2 7 5 5 -7 22`。macOS 可用 `cc -std=c11 -O2 *.c -o Compiler`，用 `cp Examples/07-bits.sy testfile.txt` 选题，然后运行 `./Compiler --opt`。机房若提示通配符无效，显式列出编译单元。

```powershell
gcc -std=c11 Compiler.c Lexer.c Parser.c Ast.c Semantic.c Symbol.c Codegen.c Mips.c -o Compiler.exe
# 这一条与工程里的 CMake 构建清单一致。
```

### 输出和开关

| 想看什么 | 到哪里看 |
|---|---|
| 错误和符号 | `error.txt`、`symbol.txt`。语法或语义有诊断时不保留 mips.txt |
| 优化前后 | `llvm_before.ll` 与 `llvm_ir.ll`，英文备份为 `ir_before.txt` 与 `ir_after.txt` |
| 汇编 | `mips.txt` 只对应最近一次成功生成。对比两次结果要先复制保存 |
| 分词与树 | 编译时另加 `-DCOMPILER_OUTPUT_LEXER=1 -DCOMPILER_OUTPUT_PARSER=1`，看 `lexer.txt` 和 `parser.txt`。默认不开，存在空 parser.txt 属正常现象 |
| 优化差异 | `--no-opt` 全关，`--opt` 全开，`--list` 列出开关。例如 `--opt --off=fold` |
| 数组数量题 | `--strict-init` 可与优化开关一起用。默认关。若要求无参数启用，改 Compiler.c 的 strictInit 初值后重编 |

### 离线自测

```powershell
python .\check.py --mars .\mars-2026-BUAA.jar
# 每题用全开、全关各跑一次。需要 Python 3、GCC、Java 和课程版 MARS。
python .\check.py --case 01 --mars .\mars-2026-BUAA.jar
# 只测链式输入，可以把 01 换成 E 测所有诊断题。
python .\check.py
# 没有 JAR 时只检查能否生成目标和诊断是否吻合，不能确认汇编运行结果。
```

模拟器与运行库没有打入包。全部文件名用英文，中文按 UTF-8 保存。VS Code 乱码时使用右下角编码菜单的「通过编码重新打开」并选 UTF-8。MD 可按 `Ctrl+Shift+V` 预览，[Print.css](Print.css) 供需要宋体、Times New Roman 和黑字打印样式的 Markdown 渲染器使用，编辑器原始文本沿用本机设置。

### 考场使用边界

1. 这是一份可运行的扩展参考工程。目标文法以现场题目为准。多出来的关键字会占用同名变量，`--` 会改变 `a--b` 的切词，原意是连续负号时写 `a - -b`。另外 `<<`、`>>` 专供流，移位用单词。普通 Exp、Cond、ConstExp 的语法树也有变化。
2. 若只考一道新增题，建议把对应分支移到考场指定的工程，先测原题再测新增题。先核对允许携带和提交的内容。本 ZIP 用于参考。题目若要求提交纯工程，把下列文件直接放在提交 ZIP 根层，压缩包名称、平台配置与特殊产物以当场要求为准。
3. 根层工程清单为 8 个 `.c`、12 个 `.h`、`CMakeLists.txt` 和 `config.json`。纯工程提交时排除 `Examples`、手册、样式、补丁、`check.py`、JAR、可执行文件、测试输入和本地产物。若竞速题另收 IR 或汇编，按指定命名另留档。

```text
Compiler.c Lexer.c Parser.c Ast.c Semantic.c Symbol.c Codegen.c Mips.c
Token.h Lexer.h Parser.h Ast.h Semantic.h Symbol.h Codegen.h Mips.h
Options.h Optimize.h Registers.h Peephole.h
CMakeLists.txt config.json
```

### 预测和练习顺序

依据本地保存的 2022 与 2025 秋期末学生回忆，两个记录都涉及输入、乘除层算符、竞速和结合程序解释后端。2022 回忆还涉及数组初值和寄存器，2025 秋涉及第五个参数。期中回忆提供了 repeat、elif、函数声明、match 与 unless 等练习线索。样本有限，以下只是练习优先级，具体写法和出题组合为自拟。

| 顺序 | 如果题目这么问 | 优先拼哪几段 | 第一组反例 |
|---|---|---|---|
| 1 | 给一个或多个左值输入，常量、数组元素、缺分号要处理 | F01、F02、F06 | `cin >> i >> a[i]`，再写入 const |
| 2 | 加一个有副作用操作数的新符号，要求常量和运行时都可用 | F08、F09、F10、F11 | `2+3 op 4*2`、`f() op g()`、`const int k=...` |
| 3 | 原地修改或新一元表达式，写回并返回指定值 | F05、F06、F07 | `a[i++] += 2`、`f(--i)`、`return --i` |
| 4 | 先匹配再求值，或循环条件真假颠倒 | F13 至 F18 | 未选路径放 get_int，continue 后数次数 |
| 5 | 扩展格式、数组、进制、函数签名，或新增报错 | F04、F19 至 F22 | 漏终止零、重复声明、形参传整数组 |
| 并行准备 | 问某个值为什么在寄存器、第五个参数、优化后少了哪条指令 | [后端实证](03-Backend.md) | 样例 07 和 25 分别跑全开、全关 |
