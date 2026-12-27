# 22 组文法与功能改法

[返回入口](00-Start.md) · [联动说明](02-Transfer.md) · [实测后端](03-Backend.md) · [诊断速查](04-Tests.md)

同一行的代码链接按实现顺序排列。多个题目共用的词法入口在 [Token.h · 新增枚举 L23](Token.h#L23) → [Lexer.c · 关键字 L25](Lexer.c#L25) → [Lexer.c · tokenTypeName L86](Lexer.c#L86) → [Lexer.c · pairType L609](Lexer.c#L609) → [Lexer.c · nextToken L646](Lexer.c#L646)。改关键字先查关键词表，改双字符先查 pairType，单字符在 nextToken 的 switch。语义和生成函数的入口分别在 [Semantic.c · analyzeExpr L383](Semantic.c#L383) → [Semantic.c · analyzeStmt L1094](Semantic.c#L1094) → [Codegen.c · expression L1045](Codegen.c#L1045) → [Codegen.c · statement L1825](Codegen.c#L1825)。

下文写法均以本包实际行为为准。往届记录仅用于挑选方向。符号、类型、结合性、执行顺序和报错字母要按本次题面核对。

## F01

**链式输入 cin**　`cin >> LVal { >> LVal } ;`

每次算一个地址，读取并立即写回。int 读一行整数，char 走字符输入，空白也可能被读到。

**怎么做**　语法照 printf 的循环挂孩子，语义照赋值查只读，生成照赋值取地址。`address` 得到的 `addr.ch` 决定 `i8` 或 `i32`。

**改哪里**　[Lexer.c · 关键字 L25](Lexer.c#L25) → [Lexer.c · pairType L609](Lexer.c#L609) → [Parser.c · 输入输出 L1001](Parser.c#L1001) → [Semantic.c · writable L336](Semantic.c#L336) → [Semantic.c · 输入 L1100](Semantic.c#L1100) → [Codegen.c · 输入 L1833](Codegen.c#L1833) → [Mips.c · syscallId L741](Mips.c#L741)

**题面换写法**　只准一个目标就去掉链式循环。若所有目标都读整数，让 in 固定为 `{0,0,reg(c)}`，调用 get_int，交给 writeAt 截断。题面要求先读再求下标时需先从声明查宽度。

**直接跑**　[01-stream](Examples/01-stream.sy) · [E01-const](Examples/E01-const.sy) · [E02-missing](Examples/E02-missing.sy) · [E19-bracket](Examples/E19-bracket.sy)

## F02

**声明输入与库函数别名**　`int x=cin, y=getint(); char c=getchar();`

`=cin` 仅供自动局部标量。库函数写法 `get_int()`、`get_char()` 以及无下划线的别名均可用，用户同名函数可覆盖别名。

**怎么做**　`=cin` 将词直接挂在 VarDef 尾部，分配地址后发调用。别名沿用普通函数节点，在外层库表登记签名并映射到现有 IR 名。

**改哪里**　[Parser.c · parseVarDef L822](Parser.c#L822) → [Semantic.c · registerVarDef L739](Semantic.c#L739) → [Semantic.c · initRuntime L176](Semantic.c#L176) → [Codegen.c · 声明输入 L1705](Codegen.c#L1705) → [Codegen.c · 输入别名 L2612](Codegen.c#L2612)

**题面换写法**　若题面只改输入函数拼写，保留普通调用路径即可。若要求 `int x << input;`，从 parseVarDef 的赋值分隔符分流，留意同一声明里的第二个变量。

**直接跑**　[02-declare](Examples/02-declare.sy) · [26-alias](Examples/26-alias.sy) · [27-shadow](Examples/27-shadow.sy) · [E16-static](Examples/E16-static.sy) · [E31-global](Examples/E31-global.sy)

## F03

**流式输出 cout**　`cout << Item { << Item } ;`

Item 可为字符串、整数、字符或以零结尾的字符数组。逐项求值、立即打印，不自动加入分隔符。

**怎么做**　字符串取解码后的 value 和 valueLength。普通 Exp 看 Value.array 和 Value.ch 选择 put_string、put_char、put_int。

**改哪里**　[Parser.c · 流语句 L1001](Parser.c#L1001) → [Semantic.c · 输出 L1116](Semantic.c#L1116) → [Codegen.c · 输出 L1849](Codegen.c#L1849) → [Codegen.c · stringOutput L1385](Codegen.c#L1385)

**题面换写法**　题目加 endl 时可在 Item 分支新增一个关键字，生成 put_char(10)。若要先算完全部表达式再输出，仿 print 的两次遍历。

**直接跑**　[03-output](Examples/03-output.sy) · [21-chars](Examples/21-chars.sy) · [E24-void](Examples/E24-void.sy)

## F04

**布尔格式 %b**　`printf("%b", Exp);`

`%b` 仅接收 int，零打印 0，非零打印 1。按这份练习约定解释。

**怎么做**　两次查找 dcsb，一次计数一次验证类型。print 再识别一次，发 icmp ne 和 zext，最后走 put_int。

**改哪里**　[Semantic.c · analyzePrintf L955](Semantic.c#L955) → [Codegen.c · print L1415](Codegen.c#L1415) → [Codegen.c · 规范化 L1535](Codegen.c#L1535)

**题面换写法**　若题面让 %b 输出二进制串，格式识别仍可复用，改输出算法。注意 0、负数、位宽和前导零。

**直接跑**　[03-output](Examples/03-output.sy) · [E13-format](Examples/E13-format.sy) · [E14-type](Examples/E14-type.sy)

## F05

**交换 swap**　`swap(LVal, LVal);`

两个目标同型且可写。先从左到右算地址，再读两个旧值，最后交叉写回。

**怎么做**　读旧值和写回分别走 readAt、writeAt。写完第一个再读第二个可能丢掉数据，尤其要测同址与自增下标。

**改哪里**　[Parser.c · 交换 L1022](Parser.c#L1022) → [Semantic.c · writable L336](Semantic.c#L336) → [Semantic.c · 同型检查 L1108](Semantic.c#L1108) → [Codegen.c · 交换 L1867](Codegen.c#L1867)

**题面换写法**　若改三元轮换，先缓存三个地址和三个旧值，按题意确定旋转方向，再依次写。

**直接跑**　[04-swap](Examples/04-swap.sy) · [37-sort](Examples/37-sort.sy) · [E05-mix](Examples/E05-mix.sy) · [E18-paren](Examples/E18-paren.sy)

## F06

**复合赋值**　`LVal += Exp;  -=  *=  /=  %=  ^=`

语句级写操作，左右为同型标量。依次求址、读旧值、算右侧、写回。char 除余按无符号字节处理。

**怎么做**　普通语句和 for 子句共用 assignmentStart。原试读 LVal 失败时恢复游标、错误数并释放试读树。

**改哪里**　[Lexer.c · pairType L609](Lexer.c#L609) → [Parser.c · assignmentStart L937](Parser.c#L937) → [Parser.c · parseClause L943](Parser.c#L943) → [Semantic.c · 赋值 L1174](Semantic.c#L1174) → [Codegen.c · 复合赋值 L1890](Codegen.c#L1890)

**题面换写法**　若要求表达式 `x=(a+=2)`，还要加入低优先级表达式入口并返回写入值。不能直接复用只返回 void 的 statement。

**直接跑**　[05-assign](Examples/05-assign.sy) · [28-charassign](Examples/28-charassign.sy) · [35-side](Examples/35-side.sy) · [E20-assign](Examples/E20-assign.sy)

## F07

**前置后置增减**　`++i   i++   --a[i]   a[i]--`

沿用已有 ++，扩展 --。仅允许可写 int 标量和 int 元素。两者都写回，前置交新值，后置交旧值。

**怎么做**　前置的左值在 UnaryOp 右侧，后置的左值是首孩子。只对真正的 LVal 调一次 address。

**改哪里**　[Parser.c · isExpStart L763](Parser.c#L763) → [Parser.c · parseUnaryExp L522](Parser.c#L522) → [Parser.c · parseUnaryOp L789](Parser.c#L789) → [Semantic.c · writable L336](Semantic.c#L336) → [Codegen.c · 后置 L1135](Codegen.c#L1135) → [Codegen.c · 前置 L1164](Codegen.c#L1164)

**题面换写法**　若可用于 char，同时改 writable 的 onlyInt 和加载、运算、存储、返回宽度。用 `f(--i)` 和 `return --i` 专门验首词。

**直接跑**　[06-update](Examples/06-update.sy) · [35-side](Examples/35-side.sy) · [E03-unknown](Examples/E03-unknown.sy) · [E04-array](Examples/E04-array.sy) · [E06-update](Examples/E06-update.sy)

## F08

**按位与、或、异或、取反**　`a bitand b   a bitor b   a bitxor b   a ^ b   ~a`

二元同乘除层左结合，两个 int 都求值。^ 和 bitxor 共用一种词。~ 是前缀，按位取反。

**怎么做**　运行时发 and、or、xor。取反异或 -1。常量求值和优化折叠分开补。逻辑短路仍由 condition 生成。

**改哪里**　[Parser.c · parseMulExp L656](Parser.c#L656) → [Parser.c · parseUnaryOp L789](Parser.c#L789) → [Semantic.c · 白名单 L543](Semantic.c#L543) → [Codegen.c · 常量 L581](Codegen.c#L581) → [Codegen.c · 运行时 L1272](Codegen.c#L1272) → [Optimize.h · fold L39](Optimize.h#L39) → [Mips.c · translate L1220](Mips.c#L1220) → [Mips.c · arithmetic L895](Mips.c#L895)

**题面换写法**　若题面改成 NAND，先 and，再 xor -1。若要用单个 & 和竖线，先看本课原语法里单字符是否要报错，保留 && 与双竖线。

**直接跑**　[07-bits](Examples/07-bits.sy) · [38-operands](Examples/38-operands.sy) · [E21-bit](Examples/E21-bit.sy)

## F09

**闭区间求和**　`a -> b`

左右均 int，乘除同级左结合。含两端，反向区间取 0，结果按低 32 位。

**怎么做**　常量先扩到 int64_t。运行时用无符号距离 d，首尾配对数为 d 减去 d 无符号除二的商。若 d 偶数，再补中点。最后用左右有序标志筛掉空区间。

**改哪里**　[Lexer.c · pairType L609](Lexer.c#L609) → [Parser.c · parseMulExp L656](Parser.c#L656) → [Semantic.c · 白名单 L543](Semantic.c#L543) → [Codegen.c · 常量 L591](Codegen.c#L591) → [Codegen.c · rangeSum L857](Codegen.c#L857)

**题面换写法**　若改成反向也求和，先按有符号比较取较小与较大端点。若要求区间积，借 powerIR 的循环槽，注意末值达到 INT_MAX 时不要再自增。

**直接跑**　[08-range](Examples/08-range.sy) · [09-limits](Examples/09-limits.sy) · [35-side](Examples/35-side.sy)

## F10

**快速幂与右结合新层**　`a ** b ** c`

一元比幂紧，幂比乘除紧。`2**3**2` 为 512，`-2**2` 为 4。负指数返回 0，零次幂包括 0 的零次幂返回 1。

**怎么做**　读完左侧和 ** 后递归读同层右侧。运行时保存底数、指数和累积结果，按最低位决定是否乘，底数平方，指数减半。

**改哪里**　[Parser.c · parsePowExp L639](Parser.c#L639) → [Parser.c · parseMulExp L656](Parser.c#L656) → [Semantic.c · 幂层 L506](Semantic.c#L506) → [Codegen.c · 常量 L598](Codegen.c#L598) → [Codegen.c · powerIR L880](Codegen.c#L880)

**题面换写法**　若改成左结合，把递归改成 while 包左树。若一元负号应比幂松，要一起改负号操作数的解析入口与幂的底数入口，防止相互空递归。

**直接跑**　[10-power](Examples/10-power.sy) · [23-constant](Examples/23-constant.sy)

## F11

**移位与左结合新层**　`x shl n   x shr n   x ushr n`

加减比移位紧，移位比比较紧。shl 左移，shr 算术右移，ushr 逻辑右移。位数取低五位，两个操作数都是 int。

**怎么做**　parseRelExp 的首项和后续右项都换入口。先生成 and 31，再用 shl、ashr、lshr，MIPS 依次用 sllv、srav、srlv。

**改哪里**　[Parser.c · parseShiftExp L1498](Parser.c#L1498) → [Parser.c · parseRelExp L1518](Parser.c#L1518) → [Semantic.c · 移位 L545](Semantic.c#L545) → [Codegen.c · 常量 L570](Codegen.c#L570) → [Codegen.c · 移位 L1261](Codegen.c#L1261) → [Optimize.h · fold L39](Optimize.h#L39) → [Mips.c · 可变移位 L988](Mips.c#L988) → [Mips.c · translate L1220](Mips.c#L1220)

**题面换写法**　若题面要符号移位，先解决 << 与 cout 分隔符冲突。可规定流内移位必须加括号，或用解析上下文在最外层停下。

**直接跑**　[31-shifts](Examples/31-shifts.sy) · [32-shiftmask](Examples/32-shiftmask.sy) · [E30-shift](Examples/E30-shift.sy)

## F12

**最值、绝对值与限幅**　`a minof b   a maxof b   absval(x)   clamp(x,lo,hi)`

minof、maxof 与乘除同级。入参都是 int，依次求值。限幅按 min(max(x,lo),hi) 定义。绝对值遇 INT_MIN 保留原位模式。

**怎么做**　用带符号比较得到 0 或 1，再算 `y+(x-y)*pick`。这种写法适合两边都必须执行的运算。

**改哪里**　[Parser.c · parseUnaryExp L522](Parser.c#L522) → [Parser.c · parseMulExp L656](Parser.c#L656) → [Semantic.c · intValue L356](Semantic.c#L356) → [Codegen.c · extremeIR L994](Codegen.c#L994) → [Codegen.c · 常量限幅 L459](Codegen.c#L459)

**题面换写法**　若改为变参 min(a,b,c)，遍历直接的 Exp，每次把当前最小值和新实参交给 extremeIR。若要求短路，必须改控制流。

**直接跑**　[22-extreme](Examples/22-extreme.sy) · [E17-arg](Examples/E17-arg.sy) · [E35-empty](Examples/E35-empty.sy)

## F13

**关系、逻辑作值和三目**　`a<b   a&&b   test ? yes : no`

比较和逻辑产生 int 的 0 或 1。条件允许标量，三目两臂限 int，按右结合解析。语义都查，运行只走所需路径。

**怎么做**　普通表达式去掉多余的单孩子包装，保留字符与数组类型。逻辑值用两路常量 phi，任意三目值则在分支内写临时槽，汇合后读。

**改哪里**　[Parser.c · parseExp L726](Parser.c#L726) → [Parser.c · parseCond L1655](Parser.c#L1655) → [Parser.c · parseConstExp L1286](Parser.c#L1286) → [Semantic.c · analyzeExpr L383](Semantic.c#L383) → [Codegen.c · condition L1347](Codegen.c#L1347) → [Codegen.c · chooseIR L927](Codegen.c#L927) → [Codegen.c · constantChar L362](Codegen.c#L362)

**题面换写法**　若允许两臂都是 char，同步修改语义返回类型、scratch 宽度、constantChar 和读写。只把语义放开会错误生成 i32。

**直接跑**　[11-choice](Examples/11-choice.sy) · [12-logic](Examples/12-logic.sy) · [29-lazy](Examples/29-lazy.sy) · [39-values](Examples/39-values.sy) · [E22-choice](Examples/E22-choice.sy)

## F14

**多路匹配表达式**　`match(x,k1,v1,...,fallback)`

采用自拟的逗号写法，选择值、键、值、默认值均为 int。至少一对键值和一个默认值。只执行首次命中的结果。

**怎么做**　首值存一次，每一键生成命中和继续两个块。命中写入公共结果槽并跳到末尾，没有命中才执行默认项。

**改哪里**　[Parser.c · isExpStart L763](Parser.c#L763) → [Parser.c · parseUnaryExp L522](Parser.c#L522) → [Semantic.c · 匹配检查 L417](Semantic.c#L417) → [Codegen.c · matchIR L952](Codegen.c#L952) → [Codegen.c · 常量匹配 L478](Codegen.c#L478)

**题面换写法**　若给的文法是带花括号的 PrimaryExp，按题面调整节点名和入口。若要求重复键报错，仿 analyzeSwitch 的标签检查，明确是否只允许常量键。

**直接跑**　[13-match](Examples/13-match.sy) · [29-lazy](Examples/29-lazy.sy) · [E07-match](Examples/E07-match.sy)

## F15

**反条件与多分支**　`unless (Cond) Stmt [else Stmt]   if (...) ... elif (...) ...`

unless 条件为假进入第一段。elif 只作为分支链的后继，内部按嵌套 Stmt 表示。

**怎么做**　把真假目标反过来调用 condition，短路和副作用自然保留。elif 由允许该词的递归入口接收，else 仍然绑定最近可接收的分支。

**改哪里**　[Parser.c · parseStmtPart L996](Parser.c#L996) → [Semantic.c · analyzeStmt L1094](Semantic.c#L1094) → [Codegen.c · 反条件 L1984](Codegen.c#L1984) → [Codegen.c · condition L1347](Codegen.c#L1347)

**题面换写法**　若换成 `when`，仿 if 的入口。若题目要求各 elif 是同一个节点的直接孩子，生成层要按条件、语句成对循环处理。

**直接跑**　[14-branch](Examples/14-branch.sy) · [30-combo](Examples/30-combo.sy)

## F16

**三段式 for**　`for (Init; Cond; Step) Stmt`

三段均可空。初始化允许声明，初始化和更新允许逗号分隔赋值或表达式。声明变量只在本次循环作用域可见。

**怎么做**　ForInit 和 ForStep 用不同节点名，初始化只走一次。continue 去 step，break 去 end，退出恢复语义作用域和生成环境。

**改哪里**　[Parser.c · parseClause L943](Parser.c#L943) → [Parser.c · for L1064](Parser.c#L1064) → [Semantic.c · for L1152](Semantic.c#L1152) → [Codegen.c · for L2086](Codegen.c#L2086) → [Codegen.c · walk L1771](Codegen.c#L1771)

**题面换写法**　若只允许 LVal 赋值，缩小 parseClause 中可接收的项目。若改 for 到闭区间，先约定终点求值次数，并测试空区间与单点。

**直接跑**　[15-for](Examples/15-for.sy) · [16-empty](Examples/16-empty.sy) · [18-nesting](Examples/18-nesting.sy) · [36-switch](Examples/36-switch.sy) · [E09-scope](Examples/E09-scope.sy)

## F17

**后测循环**　`do Stmt while (Cond);   repeat Stmt until (Cond);`

两种都先执行一次，continue 都去 test。while 为真重复，until 为真退出。

**怎么做**　先跳到 body，再生成 test。使用同一条 condition，通过交换两个出口表达相反含义。

**改哪里**　[Parser.c · 后测循环 L1081](Parser.c#L1081) → [Semantic.c · 循环深度 L1152](Semantic.c#L1152) → [Codegen.c · 后测循环 L2135](Codegen.c#L2135)

**题面换写法**　若 repeat 后是多条不带花括号的语句，另建语句序列读到 UNTILTK，注意每次都要推进词游标。

**直接跑**　[17-posttest](Examples/17-posttest.sy) · [18-nesting](Examples/18-nesting.sy)

## F18

**定次循环与数组遍历**　`times (n) Stmt   foreach (x : a) Stmt`

次数只算一次，非正数不执行。foreach 把每个元素复制给已有同型左值，按下标从零遍历。char 数组包含零元素。

**怎么做**　两者共用隐藏计数槽。foreach 每轮先读源元素，再求目标地址写回。continue 走步进块，break 去出口。

**改哪里**　[Parser.c · 遍历 L1039](Parser.c#L1039) → [Semantic.c · 遍历 L1128](Semantic.c#L1128) → [Semantic.c · fixedArray L365](Semantic.c#L365) → [Codegen.c · 遍历 L2028](Codegen.c#L2028) → [Codegen.c · indexedIR L1003](Codegen.c#L1003)

**题面换写法**　若题目是引用遍历，必须让 x 在循环体中直接绑定元素地址，退出后恢复原环境。若要求遍历字符串，遇到零可提前结束。

**直接跑**　[19-times](Examples/19-times.sy) · [20-arrays](Examples/20-arrays.sy) · [21-chars](Examples/21-chars.sy) · [30-combo](Examples/30-combo.sy) · [E08-foreach](Examples/E08-foreach.sy) · [E23-loop](Examples/E23-loop.sy)

## F19

**数组长度与求和**　`lenof(a)   sumof(a)`

只接受一维实体数组。长度看声明槽位数。求和按当前元素累加，char 零扩展。常量位置的 sumof 只允许常量数组。

**怎么做**　语义用 isParameter 拦截长度未知的形参，生成用 Var.count。运行时求和只生成一个循环，数组大也无需展开 N 份代码。

**改哪里**　[Symbol.h · 形参标记 L49](Symbol.h#L49) → [Semantic.c · fixedArray L365](Semantic.c#L365) → [Codegen.c · 常量数组 L444](Codegen.c#L444) → [Codegen.c · sumIR L1012](Codegen.c#L1012) → [Codegen.c · indexedIR L1003](Codegen.c#L1003)

**题面换写法**　若支持形参数组，可给函数额外传长度，由调用和定义双方共同维护。若题面改作平均值，可复用 sumIR 再按长度除。

**直接跑**　[20-arrays](Examples/20-arrays.sy) · [21-chars](Examples/21-chars.sy) · [40-computed](Examples/40-computed.sy) · [E15-fixed](Examples/E15-fixed.sy) · [E26-param](Examples/E26-param.sy) · [E36-constarray](Examples/E36-constarray.sy)

## F20

**进制与常量限制**　`0x2A   0B1010   const int n=2**3;`

十进制保留，支持大小写二进制和十六进制前缀。非法前缀、非法尾数、超过 uint64_t 报 a。进入 int 按低 32 位。

**怎么做**　原拼写存 lexeme，计算用 number。数组长度、常量及静态存储初值额外查依赖，变量读、函数调用和更新练习报 p。

**改哪里**　[Lexer.c · digitOf L433](Lexer.c#L433) → [Lexer.c · readNumber L446](Lexer.c#L446) → [Parser.c · parseConstExp L1286](Parser.c#L1286) → [Semantic.c · checkConstantSource L704](Semantic.c#L704) → [Semantic.c · registerVarDef L739](Semantic.c#L739) → [Codegen.c · constant L407](Codegen.c#L407)

**题面换写法**　若出八进制，可新增 0o 和基数 8。若题面限制十进制上界，按规定调整乘加前的上界，同时确认负号由一元层处理。

**直接跑**　[23-constant](Examples/23-constant.sy) · [E11-bin](Examples/E11-bin.sy) · [E12-hex](Examples/E12-hex.sy) · [E31-global](Examples/E31-global.sy) · [E32-const](Examples/E32-const.sy) · [E33-length](Examples/E33-length.sy) · [E34-effect](Examples/E34-effect.sy)

## F21

**严格数组初始化数量**　`Compiler.exe --strict-init`

默认允许少填补零。开关打开后，有显式初值的数组必须恰好填满，字符串按解码字节数加终止零算，错在声明名所在行报 o。

**怎么做**　生成声明时已经用 constant 算出实际长度，可直接和 initializerCount 比。前端已有错误时不会进入这个后置检查。无初值跳过。

**改哪里**　[Compiler.c · configure L218](Compiler.c#L218) → [Compiler.c · generateTarget L266](Compiler.c#L266) → [Semantic.c · analyzeInitializer L670](Semantic.c#L670) → [Codegen.c · initializerCount L1558](Codegen.c#L1558) → [Codegen.c · declaration L1572](Codegen.c#L1572) → [Codegen.c · codegenWrite L2541](Codegen.c#L2541)

**题面换写法**　若要求在语义阶段与其他错误同时报告，需要在符号表维护可求出的常量值和数组长度，移到 registerVarDef。若只禁超长，改为大于比较。

**直接跑**　[24-strict](Examples/24-strict.sy) · [E25-strict](Examples/E25-strict.sy)

## F22

**函数原型、前向调用、互递归**　`int f(int x);   int f(int x){return x;}`

遵循原工程的顶层顺序，先全局变量，再普通函数原型与定义，最后 main。原型也要写形参名。相同签名可重复声明，必须在本文件有定义。

**怎么做**　FuncDecl 只登记并开放签名，FuncDef 才发 define。参数名可不同，返回类型、参数数量、类型和数组属性必须一致。

**改哪里**　[Parser.c · parseFuncDef L1432](Parser.c#L1432) → [Symbol.h · 待定义 L53](Symbol.h#L53) → [Semantic.c · analyzeFunction L794](Semantic.c#L794) → [Semantic.c · semanticAnalyze L1364](Semantic.c#L1364) → [Codegen.c · collect L2435](Codegen.c#L2435) → [Codegen.c · functions L2506](Codegen.c#L2506) → [Codegen.c · function L2301](Codegen.c#L2301)

**题面换写法**　若允许无名形参，修改 parseFuncFParam 及定义时的名字检查。只声明外部函数还需要链接或运行库支持，不能直接取消缺定义检查就认为可运行。

**直接跑**　[33-prototype](Examples/33-prototype.sy) · [34-protoarray](Examples/34-protoarray.sy) · [E27-prototypes](Examples/E27-prototypes.sy) · [E28-undefined](Examples/E28-undefined.sy) · [E29-duplicate](Examples/E29-duplicate.sy)
