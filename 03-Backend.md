# 看着自己的程序讲 IR、MIPS 和寄存器

[入口](00-Start.md) · [文法](01-Features.md) · [测试清单](04-Tests.md)

片段取自本工程生成结果，省略无关的行。注释是阅读说明。换输入程序或开关后，临时名、寄存器和栈帧大小可能变化。

## 01 · cin 怎样知道用哪个 get

[源程序](Examples/01-stream.sy) 读入 `1`、`42`、`Z` 三行。下列是 `llvm_before.ll` 中的连续指令。`%v1` 是变量 i 的地址，`%v2` 是整个 int 数组的地址，`%v6` 是字符变量地址。

```llvm
%v7 = call i32 @get_int()
; 按 i 的类型读取整数 1。
store i32 %v7, i32* %v1
; 先写回 i，所以下一项看得到 1。
%v8 = load i32, i32* %v1
; 读出 i 的新值，接下来用作下标。
%v9 = getelementptr [3 x i32], [3 x i32]* %v2, i32 0, i32 %v8
; 从整个数组对象向内定位第 1 个下标，结果仍是地址。
%v10 = call i32 @get_int()
; 第二次整数输入得到 42。
store i32 %v10, i32* %v9
; 把 42 放到刚才定位的 a[1]。
%v11 = call i8 @get_char()
; 最后目标的 ch 为真，因此返回的类型是 i8。
store i8 %v11, i8* %v6
; 字符只写一个字节，不能覆盖相邻数据。
```

**答题抓手**　变量名在 Token.lexeme，声明属性在 Symbol，检查结果在 ExprInfo。代码生成阶段用 Var 和 Value。输入目标使用 `address`，输出标量使用 `expression`。传整数组时是首地址，获取单个元素需要再经过寻址和 load。

[Codegen.c · address L691](Codegen.c#L691) → [Codegen.c · writeAt L810](Codegen.c#L810) → [Mips.c · gep L1070](Mips.c#L1070) → [Mips.c · store L1125](Mips.c#L1125) → [Mips.c · syscallId L741](Mips.c#L741) → [Mips.c · translate L1220](Mips.c#L1220)

| 操作 | 运行时调用 | 本工程使用的服务号 | 数据位置 |
|---|---|---|---|
| 读整数、读字符 | get_int、get_char | 5、12 | 返回值在 `$v0`，下一次服务前要保存 |
| 读字符串 | get_string | 8 | `$a0` 是缓冲区地址，`$a1` 给长度 |
| 写整数、字符、字符串 | put_int、put_char、put_string | 1、11、4 | `$a0` 放值或首地址 |

普通函数的 `jal` 改写 `$ra`。本工程的 syscall 路径不通过 `jal`，仍可能覆盖 `$v0` 和传参寄存器。

## 05 · a[i++] += 2 为什么只能求址一次

[源程序](Examples/05-assign.sy) 初始 i 为 0，a 的第一项是 10。这里 `%v4` 指向 i，`%v1` 指向数组。

```llvm
%v5 = load i32 , i32* %v4
; 记住旧下标 0。
%v6 = add i32 %v5, 1
; 算出新下标 1。
store i32 %v6, i32* %v4
; 内存中的 i 变为 1，后缀表达式仍交还旧值。
%v7 = getelementptr [2 x i32], [2 x i32]* %v1, i32 0, i32 %v5
; 注意这里用的是旧值 %v5。
%v8 = load i32, i32* %v7
; 从已确定的地址读出 10。
%v9 = add i32 %v8, 2
; 计算 12。
store i32 %v9, i32* %v7
; 写回同一个 %v7，整个下标只执行一次。
```

如果把左值复制两次，`i++` 就可能发生两次。要改成前置，只改变交给外层的值，写回动作两种形式都需要。

## 07 · 为什么两次异或只看到一次计算

[源程序](Examples/07-bits.sy) 先输入 6。`x bitxor 3` 与 `x ^ 3` 都要打印 5。未优化时有两次 xor。全开后的 `llvm_ir.ll` 中间略去空格字符串的输出，核心变成以下几行。

```llvm
%v2 = call i32 @get_int()
; 真实输入必须保留，不能凭空替换成常数 6。
%v12 = xor i32 %v2, 3
; 得到第一次异或结果 5。
call void @put_int(i32 %v12)
; 第一次打印。
call void @put_int(i32 %v12)
; 第二次打印复用 %v12，输出这个副作用仍执行两次。
%v20 = xor i32 %v2, -1
; 这是另一项 ~x，不能和右侧为 3 的那条合并。
call void @put_int(i32 22)
; 最后一项 8 bitxor 3 * 2 按左结合折叠为 22。
```

再看全开 `mips.txt` 的对应片段。

```asm
li $v0, 5
# 选择读整数服务。
syscall
# 输入值现在位于 $v0。
move $s0, $v0
# x 后面还会使用，先保存到 $s0。
li $t1, 3
# 在第一次异或前装入右操作数。
xor $t0, $s0, $t1
# 逐位异或，6 与 3 得到 5。
move $s1, $t0
# 结果后续还要跨过输出调用继续使用。
move $a0, $s1
# 第一次将 5 作为打印参数。
li $v0, 1
# 选择整数输出服务。
syscall
# 输出 5，中间的空格打印指令在此省略。
move $a0, $s1
# 再次使用仍然有效的结果。
li $v0, 1
# 再次选择输出服务。
syscall
# 第二个 5 也要打印。
```

**追问为什么用 s1**　同一个基本块内，%v12 在第一次输出之前定义，跨过调用后还有引用。`assignRegisters` 标记 across，符合条件的候选按引用次数竞争保存寄存器。本次分到了 `$s1`。这次 `sub_main` 入口减栈 8 字节，分别保存 `$s0` 与 `$s1`，出口恢复。关掉 across、cse 或其他开关后可能换位置，现场要看当次代码。

[Registers.h · assignRegisters L16](Registers.h#L16) → [Mips.c · inspectFunction L759](Mips.c#L759) → [Mips.c · function L1422](Mips.c#L1422) → [Mips.c · load L497](Mips.c#L497) → [Mips.c · save L527](Mips.c#L527)

## 25 · 第五个参数为什么在 112 而不是 16

[源程序](Examples/25-call.sy) 使用 `--no-opt`，输入 3。传给 f 的六项依次是 1、2、3、4、9、5。调用者在自己的栈帧里预留出参区。这里从调用前准备参数开始读。

```asm
li $a0, 1
# 第一个参数，编号 0。
li $a1, 2
# 第二个参数，编号 1。
li $a2, 3
# 第三个参数，编号 2。
li $a3, 4
# 第四个参数，编号 3。
lw $t0, 104($sp)
# 取出幂运算的结果 9。
sw $t0, 16($sp)
# 第五个参数编号 4，偏移为 4 乘 4。
lw $t0, 124($sp)
# 取出 match 结果 5。
sw $t0, 20($sp)
# 第六个参数编号 5，偏移为 5 乘 4。
jal sub_fn_f
# 跳到被调函数，同时写入返回地址。
sw $v0, 128($sp)
# 返回后保存调用结果 24。
```

被调函数 f 入口的实际片段省略了四条参数寄存器落栈指令。

```asm
addiu $sp, $sp, -96
# 本次被调者的帧大小为 96 字节。
lw $t0, 112($sp)
# 现在的 sp 加 96 再加 16，正好回到原来写入 9 的位置。
sw $t0, 16($sp)
# 把取到的第 5 个参数放进被调者自己的槽。
lw $t0, 116($sp)
# 第 6 个实参位于新 sp 加 96 再加 20。
sw $t0, 20($sp)
# 这是被调者的局部副本。
```

设调用前栈指针为 S，减栈后为 S−96。两边访问同一地址，因为 `(S−96)+112 = S+16`。题面改成第十个参数时，原编号为 9，调用者偏移 36，被调者偏移为当次帧长加 36。96 只适用于本次 f。

[Mips.c · arguments L631](Mips.c#L631) → [Mips.c · inspectFunction L759](Mips.c#L759) → [Mips.c · function L1422](Mips.c#L1422) → [Mips.c · frameAccess L469](Mips.c#L469)

## 31 · 新指令接到 MIPS 的最短路线

[源程序](Examples/31-shifts.sy) 输入 -4 和 1。算术右移得到 -2，逻辑右移得到 2147483646。移位数量先与 31 做按位与。负数也按低五位解释。

| 源写法 | 运行期 IR | 目标指令 | 容易漏掉的检查 |
|---|---|---|---|
| bitand、bitor、bitxor | and、or、xor | and、or、xor | 避免误进带短路的 AND 和 OR 路径 |
| `~x` | xor x, -1 | xor | 检查 isExpStart 和一元返回类型 |
| shl、shr、ushr | shl、ashr、lshr | sllv、srav、srlv | 寄存器位数用可变移位，常量折叠也要一致 |
| `->`、`**`、minof、clamp | 已有整数运算、比较和分支 | 组合已有指令 | 查常量求值和运行时生成是否一致 |

[Codegen.c · binaryIR L826](Codegen.c#L826) → [Optimize.h · fold L39](Optimize.h#L39) → [Mips.c · translate L1220](Mips.c#L1220) → [Mips.c · arithmetic L895](Mips.c#L895)

`translate` 识别指令名，`arithmetic` 消费类型、左数、逗号、右数，装进工作寄存器，发指令并交给 save。新分支要放在余数兜底前。只测常数会被折叠挡住后端错误，所以还要从 get_int 读变量并关优化跑一次。

## 简答复习与竞速定位

| 问法 | 结合本工程可直接说明的要点 |
|---|---|
| 怎么找活跃区间 | 扫描 IR，第一次出现记 start 和所在块，以后遇到引用更新 refs、end。判断最近一次 call 是否严格夹在定义与当前使用之间 |
| 为什么扫完参数才更新 call | 先处理当前行上的实参使用，才能发现它跨过了前一次调用。先把 call 更新为当前行会遮掉上一处调用 |
| 临时寄存器有哪几个 | `temps` 为 t3、t4、t5、t6、t7、t9。t0、t1、t2、t8 留给翻译与辅助操作。`until[k] < i` 才能复用 |
| 谁竞争 s0 至 s7 | 形参、符合条件的局部标量和部分跨调用临时。先过滤 skip、引用数与开关，再按引用次数选择。没分到的值可以通过栈槽保存 |
| 跨块值都能拿保存寄存器吗 | 本工程把跨块的非固定临时标记 skip。不能只看 across 就断言一定分到 s 寄存器 |
| 为什么要保护 ra | 非叶函数的下一条 jal 会覆盖自己的返回地址。递归每层独立保存，返回前先恢复。叶函数若没有嵌套调用通常可省掉这一步 |
| 短路值如何变为 0 或 1 | condition 拆边，真假块到同一汇合点，用两路常量 phi。Mips.edge 在进入汇合块的边上填值 |
| 为什么三目不用同一个 phi | 本实现 addPhi 只处理两路字面常量，三目可返回任意计算结果。chooseIR 在入口留槽，各臂写入，最后读取 |
| 为什么 -7 除 4 不宜直接右移 | 有符号整数除法向零得到 -1，算术右移两位得到 -2。负数先加 3 再右移才能符合向零截断 |
| 如何证明优化有效 | 固定程序、输入、模拟器与输出，先确认输出一致，再记录周期、访存和除法数量。分别保留两份汇编及对应 IR，不能只说文件短了 |

### 最快分辨是哪一层错了

1. `llvm_before.ll` 已错，查语法树、语义和 Codegen。尤其是重复的 get_int、重复求下标和漏掉的 store。
2. 只有 `llvm_ir.ll` 错，先试 `--opt --off=fold`、`--opt --off=local`、`--opt --off=cse`。每次只改一项，比较同一输入。
3. IR 正确，只有汇编错，先看 translate 是否分发到正确指令。调用后才错试 `--opt --off=across`，算术只在二次幂常数错看 powmul、powdiv、powrem。
4. 只改输入，重新执行 MARS 即可。改开关，重新运行编译器和 MARS。改 C 源码，先重新构建编译器。

```powershell
.\Compiler.exe --no-opt
# 生成关闭优化的版本。
Copy-Item mips.txt mips_off.txt
# 留存本次汇编，下次运行会重写 mips.txt。
Copy-Item llvm_ir.ll ir_off.ll
# 保存这次真正送给后端的 IR。
.\Compiler.exe --opt
# 切换到全开，源程序不变。
Copy-Item mips.txt mips_on.txt
# 保存第二份汇编。
Copy-Item llvm_ir.ll ir_on.ll
# 保留第二份 IR，按题面要求再命名。
```
