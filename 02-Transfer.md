# 拿到陌生题，先找最像的一段

[入口](00-Start.md) · [22 组文法](01-Features.md) · [后端](03-Backend.md) · [样例](04-Tests.md)

## 从 printf 改成 cin 的全过程

拿 `printf("%d",a[i]);` 和 `cin >> a[i];` 对照。前者要把一个数交给输出服务，后者要把输入服务返回的一个数写到某个位置。**语法框架仿 printf，查错和写回仿赋值。**

| 遍历位置 | printf 正在做什么 | 换成 cin 时怎么改 |
|---|---|---|
| 开头 | `check(PRINTFTK)` 认出语句，`take` 把关键字挂到 Stmt | `check(CINTK)`，保留原 printf 分支 |
| 主体 | 左括号、格式串、重复的逗号和 Exp、右括号 | 每个 `>>` 后都挂一个 LVal，至少一项。其后仍用 `expect` 吃分号 |
| 检查 | 第一次遍历确定格式数和实参数，第二次逐个比类型 | 只处理直接 LVal，调用 writable。名字不存在报 c，写常量报 h，整数组报 e |
| 生成 | 先按序算出所有参数存到 args，遇到格式字母取下一个值。普通文本积在 literal，遇到占位符先输出此前文本 | 每次只取一个目标地址。调用有返回值的 get_int 或 get_char，立即 store，再进入下一项 |
| 后端 | `call void @put_int` 在 translate 转为输出 syscall | `call i32 @get_int` 已有映射，确认返回值被保存，接着走原有 store |

对照真实代码。原输出路径在 [Parser.c · printf L1210](Parser.c#L1210) → [Semantic.c · analyzePrintf L955](Semantic.c#L955) → [Codegen.c · print L1415](Codegen.c#L1415)。新输入路径在 [Parser.c · cin L1001](Parser.c#L1001) → [Semantic.c · writable L336](Semantic.c#L336) → [Codegen.c · cin L1833](Codegen.c#L1833)。

### 一棵树里该取谁

```text
Stmt
  CINTK cin
  INTOTK >>
  LVal                    ← p 是这一层，address(c,p) 要它
    IDENFR a              ← p->firstChild，token->lexeme 是名字 a
    LBRACK [
    Exp                   ← 下标表达式 i，寻址时会自己处理
    RBRACK ]
  SEMICN ;
```

`p->nextSibling` 是 LVal 右侧的分号。在链式输入里也可能是下一个 `>>`。`p->firstChild->nextSibling` 才可能是方括号。输入时只遍历 Stmt 的直接孩子，递归寻找全部 LVal 会把下标 i 也当输入目标。

### 你手里有什么，就查哪一个函数

| 想知道什么 | 取法 | 返回信息与用途 |
|---|---|---|
| 这是不是左值节点 | `named(p,"LVal")` | 判断树结构。它的 token 一般为空 |
| 这是不是关键字 | 语义用 `terminal(p,CINTK)`，生成用 `tok(p,CINTK)` | 只对有 Token 的叶子比较枚举 |
| 名字是什么 | 语义用 `firstToken(p)`，生成用 `first(p)` | 取 IDENFR 的 `lexeme`、`lexemeLength`、`line` |
| 查出原声明 | `resolveLVal(p,semantic)` 或 `scopeLookup` | `Symbol *` 上有 isConst、isArray、baseType。先查空，不能对未定义对象解引用 |
| 此次使用是什么类型 | `analyzeLVal(p,semantic)` | `ExprInfo` 含 valid、baseType、isArray。声明为 char 数组时，取元素得到 char 标量 |
| 想要可写且查错 | `writable(p,semantic,0)` | 最后一项传 1 表示只允许 int。已经查过名字和下标，无需外层再查一次 |
| 正在生成，要写到哪 | `Value addr=address(c,p)` | `addr.text` 是地址，`addr.ch` 非零表示字符，`addr.array` 表示整数组。语义表已回收，生成阶段另有 Env 和 Var |
| 还要取旧值 | `Value old=readAt(c,addr)` | 从保存的地址加载一次。算过地址后再调 expression(c,p) 会重复执行下标 |
| 普通表达式怎么读 | `Value v=expression(c,e)` | 标量取得值，整数组传首地址。输入、交换、赋值的目标不要提前读成值 |

[Semantic.c · resolveLVal L251](Semantic.c#L251) → [Semantic.c · analyzeLVal L273](Semantic.c#L273) → [Symbol.c · scopeLookup L77](Symbol.c#L77) → [Codegen.c · lookup L302](Codegen.c#L302) → [Codegen.c · address L691](Codegen.c#L691) → [Codegen.c · readAt L801](Codegen.c#L801) → [Codegen.c · writeAt L810](Codegen.c#L810)

### 只考单目标整数输入时，可抽出这样的生成分支

下面片段依赖已经完成的 Token、Parser、Semantic 和 Codegen 内部辅助函数。它放在 `statement` 的同级分支，原目标已通过 int 标量和可写检查。若原工程没有 writeAt，可用这里的直接 store。

```c
if (tok(a,CINTK)) {
    // a 是 Stmt 的首孩子，先拦住这条专用语句。
    const AstNode *lv=child(n,"LVal");
    // 只找一个直接孩子，题目要求多个就改成遍历。
    Value addr=address(c,lv);
    // 提前算一次地址，数组下标若调用函数也只执行一次。
    const char *r=reg(c);
    // 新建 LLVM 临时名，用来接收输入。
    emit(c,"  %s = call i32 @get_int()\n",r);
    // 写出一条有结果的调用，编译器本身没有读取键盘。
    emit(c,"  store i32 %s, i32* %s\n",r,addr.text);
    // 第一个占位符填数值，第二个填目标地址。
    return;
    // 已经完成这条语句，避免掉进其他分支。
}
```

## 改一个函数后还要去哪

| 刚改了这里 | 接着检查 | 最小反例 |
|---|---|---|
| Token.h | Lexer.keywords、pairType、nextToken、tokenTypeName。先吃长符号，保留旧短符号 | `cin2`、`a>=b`、`a - -b`、注释边界 |
| parseUnaryExp 新前缀 | isExpStart，若用了 UnaryOp 包装再改 parseUnaryOp。检查 analyzeExpr、expression、constant 和 constantChar | 单句可用但 `return 新前缀`、`f(新前缀)` 失败 |
| 后缀操作 | 先排除调用，读完整 LVal 再看后缀。检查 parseStmtPart 的名字试读和回退 | `f()`、`a[f()]--`、普通 `a[i]+1` |
| parseMulExp 同级算符 | while 条件、analyzeExpr 里的 arithmetic、extra、allowed，之后常量和运行时两条路径 | 用 `8 op 3 * 2` 判左结合 |
| 新优先级层 | 上一层读第一项与循环右项都要改。新层要先消费词再递归 | `1<2 shl 1` 能抓出比较右项漏改 |
| parseExp 新最低层 | parseCond、parseConstExp、括号、实参、下标、语义类型、condition 的无子运算剥层 | `char c='A'`、`f(a)` 传数组、`0&&get_int()` |
| 新的赋值操作 | assignmentStart、普通语句、for 子句、writable 或赋值检查、statement | `a[i++] += f()` 后 i 只增加一次 |
| 新语句关键字 | 本版 parseStmt 转发到 parseStmtPart。旧版直接在 parseStmt 里加。继续改 analyzeStmt、statement | 把新语句单独放进 if 和循环体 |
| 新块或新循环 | visitNode 与 walk 是否遍历到了新包装。进入、退出时恢复 currentScope、env、loopDepth、brk、cont | 循环嵌套后立刻 break，再访问外层同名变量 |
| 新格式符 | analyzePrintf 两处 dcsb、期望类型、print 中格式识别和实际输出 | 个数不对、类型不对、字符串中的转义 |
| 新库名 | initRuntime、codegenWrite 的签名与 declare、call、syscallId、纯函数判定 | 连续读两次不同输入，防止被错误合并 |
| 新 IR 操作码 | Mips.translate 先分发，arithmetic 再选指令。检查 Optimize.fold，确认独立的比较、指针或跳转指令是否需单独读词 | 左右输入值、常数 0 和 8、负数、优化全关 |
| 参数位置或栈布局 | arguments 写参数、inspectFunction 预留、function 读取，还要看缓存与返回时恢复 | 4、5、6 个参数分别调用，嵌套或递归再测一遍 |
| 新错误 | 使用正确的行号，检查 previousLine、addError、parserWriteErrors，恢复时不能误吃下一句 | 操作符与变量跨行，同一行放两种错误 |

判定函数差别见 [Parser.c · peek L194](Parser.c#L194) → [Parser.c · check L205](Parser.c#L205) → [Parser.c · take L227](Parser.c#L227) → [Parser.c · match L246](Parser.c#L246) → [Parser.c · expect L271](Parser.c#L271)。peek 做预读，check 只判断，take 消费并挂树，match 成功才消费，expect 处理必选项。本工程对缺分号、右括号、右方括号有恢复逻辑。其他未约定的畸形输入有些会直接停止解析。

## 优先级速查

从紧到松。题面只给文法时，先看哪一层调用了哪一层。

| 层 | 写法 | 结合或求值规则 |
|---|---|---|
| Primary / Unary | 括号、调用、数组、显式转换、一元正负、逻辑非、取反、增减、内建 | 增减目标限定 LVal |
| Pow | `**` | 右结合，读右侧时再次调用 parsePowExp |
| Mul | `* / % bitand bitor bitxor ^ -> minof maxof` | 全部同级左结合 |
| Add | `+ -` | 左结合 |
| Shift | `shl shr ushr` | 左结合 |
| Rel、Eq | 先 `< <= > >=`，再 `== !=` | 结果 int |
| LAnd、LOr | 先逻辑与，再逻辑或 | 运行按需计算右侧 |
| Exp | `?:` | 右结合，只执行一臂 |
| Stmt | 普通和复合赋值 | 不提供赋值表达式返回值 |

### 题目没见过时的六种拆法

1. **要同时写几个位置**　例如 `rotate(a,b,c)`。按 swap 的顺序缓存地址和旧值，确认别名、重叠时按什么次序写回。
2. **要定义新运算**　若能拆成已有 IR，先看 extremeIR。若硬性要求新指令，照移位贯通 constant、expression、fold、translate、arithmetic。
3. **有候选项但不能全执行**　仿 matchIR。先求选择值，后续键放进上一个未命中块。把未选路径改成读输入是最直观的验法。
4. **碰到多段循环**　先画入口、判断、主体、更新、出口。把 break、continue 两条边标出来再写语句。若循环有 else，区分自然退出和 break 出口。
5. **数据取自数组**　仿 sumIR 创建一个隐藏索引。要最大值时先定义空数组策略，用首元素初始化，不能以零起步，否则全负数会错。
6. **语法改动很小但多一条错误**　先确定在哪一层同时拿齐所需信息。缺括号在 Parser，const 属性在 Symbol，当前使用是否整数组在 ExprInfo，已求出的长度在 Var.count。

以上六项是迁移思路。能直接编译的拼写以 [功能表](01-Features.md) 为准。
