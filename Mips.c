#include "Options.h"
// 引入共用的优化开关表和 opt 配置。
#include "Mips.h"
// 引入中间代码优化与汇编翻译接口。

#include <errno.h>
// 引入库函数错误状态，检查转换是否越界。
#include <limits.h>
// 引入整数取值范围，供边界检查。
#include <setjmp.h>
// 引入跨函数错误恢复，失败时跳回统一出口。
#include <stdint.h>
// 引入固定位宽整数和范围常量。
#include <stdlib.h>
// 引入内存分配、释放及通用工具。
#include <string.h>
// 引入字符串比较和内存复制。

typedef struct Line {
// 一条切分完的 LLVM 指令及其分析结果。
    struct Line *nextPure;
    // 串联已识别的纯函数。
    int pure, dead, cache;
    // 记录纯度、删除和缓存信息。
    char constant[16];
    // 供折叠时写入新常数的字符空间。
    char *text;
    // 实际存放切开的词，以零隔开。
    char **words;
    // 每一项指向某个词的起点。
    size_t count;
    // 当前行有效词数。
    size_t number;
    // 原文件行号，后端报错时看它。
} Line;
// 一条 Line 可对应零到多条汇编。

typedef struct {
// 后端每次从一行读 IR 词。
    const Line *line;
    // 正在翻译的行。
    size_t pos;
    // 下一个词的下标。
} Cursor;
// 与 Parser 的 Token 游标分属两套输入。

typedef struct {
// 从 IR 读出的类型描述。
    int width;
    // 元素字节宽度，int 为 4。
    int count;
    // 元素个数，标量默认为 1。
    int array;
    // 是否为数组聚合类型。
    int pointer;
    // 是否带指针星号。
} Type;
// GEP 和分配空间都需要它。

typedef struct {
// 一个局部名字的存储和活跃信息。
    /* offset 以字节为单位。object=1 标记 alloca，和数组容量无关。 */
    int offset;
    // 相对调整后栈顶的字节偏移。
    int object;
    // 为真表示 alloca 对象，取它通常是取地址。
    const char *reg;
    // 分配到的物理寄存器名，空时需要内存。
    size_t start, end, block, refs;
    // 活跃起止、所属块、引用次数。
    int skip, fixed, across;
    // 寄存器分配的限制标记与跨调用信息。
} Slot;
// 用 slot 按 %a 或 %v 编号查找。

typedef struct {
// 用控制流边处理布尔表达式的合流值。
    const char *label;
    // 合流块的名字。
    const char *result;
    // phi 定义的目标临时量。
    const char *previous[2];
    // 当前只记录两个可能来源块。
    int value[2];
    // 两个来源分别提供的常数。
} Phi;
// 若要支持任意多来源或变量，结构和读写两端都要改。

typedef struct {
// 当前模块的整个 MIPS 生成环境。
    FILE *output;
    // 接收汇编文本的流。
    int optimize;
    // 允许选择优化路径的总标志。
    jmp_buf failure;
    // 失败时跳到回收现场。
    size_t lineNumber;
    // 当前 IR 行号，和源语言行号不同。
    Line *lines, *pureFunctions;
    // 已切分的所有行及纯函数链首。
    size_t lineCount, lineCapacity;
    // 有效行数和已分配容量。
    char *buffer;
    // 用于读一行 IR 的临时空间。
    size_t bufferCapacity;
    // 当前缓冲区能放多少字节。
    Slot *values;
    // %vN 对应的槽表。
    size_t valueCapacity;
    // 临时量表的容量。
    Slot *parameters;
    // %aN 的槽另存，编号与 %vN 可以重复。
    size_t parameterCapacity;
    // 形参表容量。
    Phi *phis;
    // 本函数内所有 phi 的输入信息。
    size_t phiCount, phiCapacity;
    // 有效 phi 数及表容量。
    int frame, used, argumentCount, nonleaf;
    // 栈帧总长、已占空间、最大出参个数、是否调用普通函数。
    const char *function, *block;
    // 当前函数及块名共同确保标签唯一。
    int nsaved, saved[8];
    // 实际要保存的 s 寄存器数量与编号。
    unsigned serial;
    // 为临时跳转标签分配唯一编号。
} Mips;
// 函数之间会重设与栈帧有关的字段。

/* 记录 IR 行号及失败原因，并跳回 translateModule。检查该行词序与操作码。 */
static void fail(Mips *m, const char *reason) {
// 从这里往回看　Mips.addPhi、Mips.allocate、Mips.arguments、Mips.comparison 等 会用到这个函数。
    fprintf(stderr, "MIPS backend, IR line %zu: %s\n", m->lineNumber, reason);
    // 报出本次失败在 IR 的哪行，先去对应文件查该指令。
    longjmp(m->failure, 1);
    // 中断翻译并集中释放后端资源。
}

/* 给待扩容区域、容量指针、元素数量和大小，返回新存储区。扩容后重新取内部元素指针。 */
static void *grow(Mips *m, void *memory, size_t *capacity, size_t count, size_t itemSize) {
// 从这里往回看　Mips.addPhi、Mips.readLines、Mips.slot、Mips.tokenize 会用到这个函数。
    if (count <= *capacity)
    // 已有容量够用时。
        return memory;
        // 直接复用原数组。
    if (count > SIZE_MAX / itemSize)
    // 检查元素数乘大小是否溢出。
        fail(m, "input is too large");
        // 拒绝无法表示的申请大小。
    size_t size = count;
    // 至少容纳所需数量。
    if (*capacity <= SIZE_MAX / itemSize / 2 && size < *capacity * 2)
    // 容量翻倍安全且能减少后续重分配时。
        size = *capacity * 2;
        // 按两倍申请。
    void *next = realloc(memory, size * itemSize);
    // 重新分配连续空间。
    if (!next)
    // 没有可用内存。
        fail(m, "out of memory");
        // 报告生成失败。
    memset((char *)next + *capacity * itemSize, 0, (size - *capacity) * itemSize);
    // 只清零新增加的区域，既有记录不变。
    *capacity = size;
    // 更新调用者的容量。
    return next;
    // 返回调整后的数组地址。
}

/* 判断字符是否应单独成为一个 IR 词，例如逗号。变更会影响按下标读取的优化器。 */
static int punctuation(char ch) {
// 从这里往回看　Mips.tokenize 会用到这个函数。
    return ch && strchr("[],()=*{}:", ch) != NULL;
    // 这里列的 IR 分隔符会单独成词，新增复合类型先检查分词结果。
}

/* 判断行内空白。IR 按行分开读取，不能把两条指令拼在同一行。 */
static int whitespace(char ch) {
// 从这里往回看　Mips.tokenize 会用到这个函数。
    return ch == ' ' || ch == '\t' || ch == '\r';
    // 识别行内空白，换行已在 readLines 切掉。
}

/* 将当前行按标点与空白切成 words。看分词是否正确时同时检查 count。 */
static void tokenize(Mips *m, size_t length) {
// 从这里往回看　Mips.readLines 会用到这个函数。
    const char *from = m->buffer;
    // 指向本行原始字符的开头。
    while (whitespace(*from))
    // 判断是否仍在前导空白中。
        from++;
        // 跳过缩进。
    if (!*from || *from == ';')
    // 空行和整行注释无需翻译。
        return;
        // 不要给空行分配 Line。
    if (length > (SIZE_MAX - 1) / 2 || length >= SIZE_MAX / sizeof(char *))
    // 预防字符缓冲与指针数组长度溢出。
        fail(m, "line is too long");
        // 拒绝超长 IR 行。
    m->lines = grow(m, m->lines, &m->lineCapacity, m->lineCount + 1, sizeof(Line));
    // 保证行表能再装一条指令。
    Line *line = &m->lines[m->lineCount++];
    // 取出下一项并推进总数。
    line->number = m->lineNumber;
    // 保留源 IR 行号，优化后也能回查。
    line->text = malloc(length * 2 + 1);
    // 为每个字符及可能的分隔零准备空间。
    line->words = malloc((length + 1) * sizeof(*line->words));
    // 预留各词首地址的索引。
    if (!line->text || !line->words)
    // 两块内存都要存在。
        fail(m, "out of memory");
        // 失败交给统一清理。
    char *out = line->text;
    // 设置当前写入位置。
    while (*from && *from != ';') {
    // 在行尾或注释开头前反复取词。
        if (whitespace(*from)) {
        // 空白只分隔词。
            from++;
            // 越过一个空白。
            continue;
            // 重新检查下一字符。
        }
        line->words[line->count++] = out;
        // 记录这个词将写到哪里。
        if (punctuation(*from)) {
        // 分隔标点单独成词。
            *out++ = *from++;
            // 复制这一个字符，读写位置同时前进。
        } else if (from[0] == 'c' && from[1] == '"') {
        // 识别 LLVM 的 c 引号字符串前缀。
            *out++ = *from++;
            // 保留开头字母 c。
            *out++ = *from++;
            // 保留双引号。
            while (*from && *from != '"')
            // 字符串内部可有标点，直到尾引号才结束。
                *out++ = *from++;
                // 逐字节复制内容。
            if (!*from)
            // 到行尾还没有结束引号。
                fail(m, "unterminated string constant");
                // 拒绝不闭合的全局常量。
            *out++ = *from++;
            // 复制结束引号。
        } else {
        // 普通 IR 单词需要连续扫描到分隔符，不能按单个字符切开。
            while (*from && *from != ';' && !whitespace(*from) && !punctuation(*from))
            // 普通名字、数值或指令读到下一个分隔符。
                *out++ = *from++;
                // 持续复制组成当前词的字符。
        }
        *out++ = 0;
        // 每个词用零终止，之后可单独 strcmp。
    }
}

/* 将输入流读进模块并保留原行号。函数需要先看整段才能规划栈帧。 */
static void readLines(Mips *m, FILE *input) {
// 从这里往回看　Mips.translateModule 会用到这个函数。
    int ch;
    // 用整数承接输入字节与 EOF。
    size_t length = 0;
    // 尚未积累字符。
    m->lineNumber = 1;
    // IR 行号从一开始。
    while ((ch = fgetc(input)) != EOF) {
    // 从流中逐字节读取。
        m->buffer = grow(m, m->buffer, &m->bufferCapacity, length + 2, 1);
        // 确保能容纳当前字节和结尾零。
        if (ch == '\n') {
        // 换行表示本指令读完。
            m->buffer[length] = 0;
            // 将本行封成字符串。
            tokenize(m, length);
            // 切分为后端能识别的词。
            length = 0;
            // 下次从缓冲开头复用。
            m->lineNumber++;
            // 下一行的报错行号加一。
        } else {
        // 本字符还属于当前行，把它留在缓冲区。
            m->buffer[length++] = (char)ch;
            // 非换行字节追加到当前行。
        }
    }
    if (ferror(input))
    // 读完后区分流错误和正常结束。
        fail(m, "cannot read LLVM IR");
        // 读错误不能当成完整 IR。
    if (length) {
    // 处理文件末尾没有换行的最后一条。
        m->buffer[length] = 0;
        // 补零结束。
        tokenize(m, length);
        // 同样执行分词，避免丢掉末行。
    }
}

/* 查看 IR 游标当前词，不前进。这里读字符串，Parser 的同名函数读 Token。 */
static const char *peek(const Cursor *c) {
// 从这里往回看　Mips.accept、Mips.global、Mips.instruction、Mips.module 等 会用到这个函数。
    return c->pos < c->line->count ? c->line->words[c->pos] : "";
    // 只看当前 IR 词，不前进。到行尾给空串。
}

/* 取走一个 IR 词并前进，返回文本。到末尾仍要读会报错。 */
static const char *take(Mips *m, Cursor *c) {
// 从这里往回看　Mips.addPhi、Mips.arguments、Mips.arithmetic、Mips.comparison 等 会用到这个函数。
    if (c->pos == c->line->count)
    // 必须有下一个词可读。
        fail(m, "unexpected end of instruction");
        // 缺操作数时报告本行 IR 不完整。
    return c->line->words[c->pos++];
    // 返回当前词并前进一步，和 Parser.take 的挂树行为不同。
}

/* 试读指定文字。匹配时向前并返回真，未命中不前进。 */
static int accept(Cursor *c, const char *word) {
// 从这里往回看　Mips.arguments、Mips.expect、Mips.function、Mips.global 等 会用到这个函数。
    if (strcmp(peek(c), word) != 0)
    // 比较当前词与预期的字符串。
        return 0;
        // 不匹配就返回假且不移动。
    c->pos++;
    // 匹配成功消费一项。
    return 1;
    // 让调用者知道已经取走了该词。
}

/* 必须读到给定 IR 词，失败终止本轮翻译。与语法层缺分号恢复不同。 */
static void expect(Mips *m, Cursor *c, const char *word) {
// 从这里往回看　Mips.addPhi、Mips.arguments、Mips.arithmetic、Mips.comparison 等 会用到这个函数。
    if (!accept(c, word))
    // 这里的词必须匹配，不能省略。
        fail(m, "unexpected LLVM IR token");
        // 不匹配就停止后端翻译，和前端报缺分号的恢复方式不同。
}

/* 解析十进制文本得到 int，检查非法字符与范围。用于编号、常数及偏移。 */
static int number(Mips *m, const char *word) {
// 从这里往回看　Mips.addPhi、Mips.arithmetic、Mips.gep、Mips.global 等 会用到这个函数。
    char *end;
    // 保存第一个无法解释为数字的位置。
    errno = 0;
    // 清空之前遗留的转换错误。
    long long value = strtoll(word, &end, 10);
    // 按十进制先读进较宽整数。
    if (end == word || *end || errno || value < INT32_MIN || value > UINT32_MAX)
    // 检查空输入、非数字尾巴、范围和库报告的异常。
        fail(m, "invalid LLVM integer");
        // 拒绝超出本实现支持范围的整数。
    return (int32_t)(uint32_t)value;
    // 保留低 32 位并按整型解释。
}

/* 从 IR 词流读类型，返回宽度、个数、数组和指针信息。地址和元素宽度要分开判断。 */
static Type type(Mips *m, Cursor *c) {
// 从这里往回看　Mips.addPhi、Mips.arguments、Mips.arithmetic、Mips.comparison 等 会用到这个函数。
    Type t = {0, 1, 0, 0};
    // 默认一个元素，没有数组或指针标记。
    if (accept(c, "[")) {
    // 方括号开头代表数组类型。
        t.array = 1;
        // 标为聚合对象。
        t.count = number(m, take(m, c));
        // 读元素数目。
        expect(m, c, "x");
        // 消费长度与元素类型间的 x。
    }
    const char *name = take(m, c);
    // 读取真正的元素类型名。
    if (!strcmp(name, "i32"))
    // 遇到 i32。
        t.width = 4;
        // 每个元素占四字节。
    else if (!strcmp(name, "i8") || !strcmp(name, "i1"))
    // i8 和一位布尔量。
        t.width = 1;
        // 这两种在这里都按一字节记宽度。
    else if (strcmp(name, "void"))
    // 剩余类型只有 void 能接受。
        fail(m, "unsupported LLVM type");
        // 其他宽度必须补齐类型解析与后端操作才能使用。
    if (t.array)
    // 数组类型还需闭合。
        expect(m, c, "]");
        // 取走右方括号。
    t.pointer = accept(c, "*");
    // 可选星号决定是否为指针。
    if (t.count < 0 || (t.width && t.count > INT_MAX / t.width))
    // 检查元素数乘字节宽度能否用 int 表示。
        fail(m, "array is too large for MIPS");
        // 过大的数组无法分配到当前目标环境。
    return t;
    // 返回解析结果，游标已移到类型之后。
}

/* 给定字节数和对齐，返回栈内起始偏移，更新已用空间。真正修改 sp 在函数入口。 */
static int allocate(Mips *m, int bytes, int alignment) {
// 从这里往回看　Mips.inspectFunction、Registers.assignRegisters 会用到这个函数。
    if (bytes < 0 || m->used > INT_MAX - 7 || bytes > INT_MAX - 7 - m->used)
    // 为即将进行的对齐加法和字节累加预留安全余量。
        fail(m, "stack frame is too large");
        // 超出范围时停止，改对齐粒度也要检查余量。
    int offset = (m->used + alignment - 1) & ~(alignment - 1);
    // 按二的幂向上对齐当前已用空间，得到本对象起点。
    m->used = offset + bytes;
    // 更新到对象之后的位置，供下一次分配使用。
    return offset;
    // 返回起点。返回 used 会多偏移一个对象长度。
}

/* 用 %a 或 %v 名找位置记录，define 控制是否允许增长。读 offset、reg 和对象标志。 */
static Slot *slot(Mips *m, const char *name, int define) {
// 从这里往回看　Mips.inspectFunction、Mips.load、Mips.memory、Mips.save 等 会用到这个函数。
    if (name[0] != '%' || (name[1] != 'a' && name[1] != 'v'))
    // 后端只接受形参 %aN 和临时量 %vN。
        fail(m, "unsupported LLVM local name");
        // 其他命名方式需要同步适配名字解析。
    int id = number(m, name + 2);
    // 跳过百分号和前缀，提取编号。
    if (id < 0)
    // 编号不能为负。
        fail(m, "invalid LLVM local name");
        // 拒绝非法槽下标。
    Slot **table = name[1] == 'a' ? &m->parameters : &m->values;
    // 根据名字前缀选择形参表或临时表。
    size_t *capacity = name[1] == 'a' ? &m->parameterCapacity : &m->valueCapacity;
    // 取同一张表的容量地址。
    if (define)
    // 只在定义名字时允许扩容。
        *table = grow(m, *table, capacity, (size_t)id + 1, sizeof(Slot));
        // 至少能容纳第 id 项。
    if ((size_t)id >= *capacity)
    // 读取时表不够大说明名字没登记。
        fail(m, "unknown LLVM local");
        // 回查 inspectFunction 是否发现了对应定义。
    return &(*table)[id];
    // 返回槽地址，可以查看物理寄存器或栈偏移。
}

#include "Optimize.h"
// 引入直接引入依赖本文件内部类型的 IR 优化实现。

/* 判断常量能否放入有符号 16 位立即数，边界是 -32768 和 32767。 */
static int shortImmediate(int n) {
// 从这里往回看　Mips.addOffset、Mips.arithmetic、Mips.frameAccess 会用到这个函数。
    return n >= -32768 && n <= 32767;
    // 有符号 16 位立即数的边界。可用 32767 和 32768 分别测试。
}

/* 生成基址加偏移。偏移过大时借用 $t8 拼出完整地址。 */
static void addOffset(Mips *m, const char *dest, const char *base, int offset) {
// 从这里往回看　Mips.function、Mips.gep、Mips.load 会用到这个函数。
    if (shortImmediate(offset))
    // 偏移能直接放进指令时。
        fprintf(m->output, "  addiu %s, %s, %d\n", dest, base, offset);
        // 用 addiu 一步形成地址。
    else
    // 偏移放不进有符号 16 位立即数，需要借一个工作寄存器。
        fprintf(m->output, "  li $t8, %d\n  addu %s, %s, $t8\n", offset, dest, base);
        // 大偏移先用 li 装到暂存寄存器，再与基址相加。
}

/* 给定 lw 或 sw、寄存器和栈偏移，写相对 $sp 的访存指令。大偏移走临时地址。 */
static void frameAccess(Mips *m, const char *op, const char *reg, int offset) {
// 从这里往回看　Mips.arguments、Mips.function、Mips.load、Mips.memory 等 会用到这个函数。
    if (shortImmediate(offset))
    // 栈偏移能用 16 位表示时。
        fprintf(m->output, "  %s %s, %d($sp)\n", op, reg, offset);
        // 直接用偏移加栈顶进行读写，如 sw $t0,16($sp)。
    else
    // 大栈帧的访问先计算完整地址，再用零偏移访存。
        fprintf(m->output, "  li $t8, %d\n  addu $t8, $sp, $t8\n  %s %s, 0($t8)\n",
                offset, op, reg);
        // 大偏移先构造绝对地址再用零偏移访问，避免超出指令范围。
}

/* 把 IR 全局名转成汇编标签。定义和引用必须使用相同规则。 */
static const char *dataName(const char *name) {
// 从这里往回看　Mips.global、Mips.load 会用到这个函数。
    return name[1] == '.' ? name + 2 : name + 1;
    // 从全局名剥去 @ 或 @.，定义和引用都要使用相同规则。
}

/* 把操作数本身送到 reg。alloca 代表地址，普通指针临时值则从槽中取出地址。 */
/*
 * 先分清三个动作。例 %v2 = load i32, i32* %v1。
 *   load(m, operand, reg) 把操作数本身放进寄存器。操作数若是地址，拿到的仍是地址。
 *   memory(m, "lw", reg, pointer) 取指针指向的内容。写回用 sw，字节用 lbu 或 sb。
 *   save(m, result, reg) 把计算结果交给 SSA 名对应的寄存器或栈槽。
 * IR 中 store 改内存，不能简单替换成 save。开优化后标量可能常驻寄存器，观察最终值而非只数 lw。
 */
static void load(Mips *m, const char *operand, const char *reg) {
// 联动检查　load 把操作数送到指定寄存器，save 记录 SSA 结果，memory 负责按地址访问对象。栈槽和寄存器位置由 inspectFunction、assignRegisters 决定。
    if (operand[0] == '%') {
    // 百分号开头是函数内名字。
        const Slot *s = slot(m, operand, 0);
        // 查预扫描分配好的槽，不创建新槽。
        if(s->reg)
        // 若值已在物理寄存器中。
            fprintf(m->output,"  move %s, %s\n",reg,s->reg);
            // 复制到本条指令需要的寄存器，不访问内存。
        else if (s->object)
        // 如果槽代表栈上分配的对象。
            addOffset(m, reg, "$sp", s->offset);
            // 计算栈顶加偏移，取得的是地址，尚未读取对象内容。
        else
        // 没分到寄存器的普通值需要从它的栈槽取回。
            frameAccess(m, "lw", reg, s->offset);
            // 普通临时值落在栈上，用 lw 取回四字节值。
    } else if (operand[0] == '@') {
    // 全局名字以 @ 开头。
        fprintf(m->output, "  la %s, data_%s\n", reg, dataName(operand));
        // 用 la 获得数据标签的地址。
    } else {
    // 操作数不是局部名字或全局地址，按数字立即数装入。
        fprintf(m->output, "  li %s, %d\n", reg, number(m, operand));
        // 普通整数字面量直接用 li 装入，例如 li $t1,3。
    }
}

/* 将寄存器内容交给指定 SSA 结果的位置。它记录结果，源程序的赋值另看 store。 */
static void save(Mips *m, const char *result, const char *reg) {
// 联动检查　load 把操作数送到指定寄存器，save 记录 SSA 结果，memory 负责按地址访问对象。栈槽和寄存器位置由 inspectFunction、assignRegisters 决定。
    Slot *s=slot(m,result,0);
    // 找到本条指令结果的预分配位置。
    if(s->reg) fprintf(m->output,"  move %s, %s\n",s->reg,reg);
    // 有寄存器就把运算结果移到那里。
    else frameAccess(m, "sw", reg, s->offset);
    // 否则写回栈槽，下一次 load 才能取到这个值。
}

/* 给出访存指令、寄存器和指针，访问实际对象。注意直接栈对象和间接指针的区别。 */
static void memory(Mips *m, const char *op, const char *reg, const char *pointer) {
// 联动检查　load 把操作数送到指定寄存器，save 记录 SSA 结果，memory 负责按地址访问对象。栈槽和寄存器位置由 inspectFunction、assignRegisters 决定。
    if (m->optimize && pointer[0] == '%') {
    // 只有允许优化且是局部名字时尝试直接访问。
        const Slot *s = slot(m, pointer, 0);
        // 获取被访问指针的存储信息。
        if (s->object && (s->reg || opt.direct)) {
        // 判断能否绕过额外地址计算，直接访问对象。
            if(!s->reg) frameAccess(m, op, reg, s->offset);
            // 在栈上时直接使用对象偏移读写。
            else if(op[0]=='l') fprintf(m->output,"  move %s, %s\n",reg,s->reg);
            // 读寄存器标量时从保存位置复制到目标。
            else fprintf(m->output,"  move %s, %s\n",s->reg,reg);
            // 写寄存器标量时复制方向相反。
            return;
            // 已经完成访存，不再走通用路径。
        }
    }
    load(m, pointer, "$t1");
    // 通用路径先把指针值装入 $t1。
    fprintf(m->output, "  %s %s, 0($t1)\n", op, reg);
    // 对该地址执行读写，lw、lbu、sw、sb 由上层决定。
}

/* 读取 label 及块名，返回可拼接的名称。跨函数标签还要区分所在函数。 */
static const char *label(Mips *m, Cursor *c) {
// 从这里往回看　Mips.switchEdges、Mips.translate 会用到这个函数。
    expect(m, c, "label");
    // 匹配 IR 的 label 关键词。
    const char *name = take(m, c);
    // 取得后面的块名。
    if (*name != '%')
    // 块引用必须带百分号。
        fail(m, "invalid block label");
        // 格式不对就停止生成。
    return name + 1;
    // 跳过百分号，返回可拼接成汇编标签的名字。
}

/* 跳转前根据前驱和目标块为 phi 选择输入。只能在实际经过的那条边上执行。 */
static void edge(Mips *m, const char *target) {
// 联动检查　新汇合点先对照前驱标签。当前 addPhi 只读两路常数，edge 在跳转前写入值。任意值合流可考虑入口分配临时槽、分支写、汇合读。
    /* Codegen emits at most one phi per block, with two literal incoming values. */
    for (size_t i = 0; i < m->phiCount; i++) {
    // 跳转前查看本函数收集的所有 phi。
        const Phi *p = &m->phis[i];
        // 本轮只处理一条合流记录。
        if (strcmp(p->label, target))
        // 目的地与目标块名不同。
            continue;
            // 这条 phi 不在当前跳转边生效。
        for (int j = 0; j < 2; j++) {
        // 查看两个可能前驱。
            if (strcmp(p->previous[j], m->block) == 0) {
            // 匹配当前出来的基本块。
                fprintf(m->output, "  li $t0, %d\n", p->value[j]);
                // 把这条边对应的常量装到 $t0。
                save(m, p->result, "$t0");
                // 先写入 phi 结果的位置，目标块就能直接使用。
                break;
                // 当前记录只对应一条来源边。
            }
        }
    }
    fprintf(m->output, "  j block_%s_%s\n", m->function, target);
    // 写完所有相关合流值后再跳到目标，不能把跳转提到循环前。
}

/* 输出条件跳转，返回编号。后面要把同一个编号交给 skipLabel。 */
static unsigned skipBranch(Mips *m, const char *op, const char *left, const char *right) {
// 从这里往回看　Mips.switchEdges、Mips.translate 会用到这个函数。
    unsigned id = ++m->serial;
    // 每个局部跳板都有唯一序号。
    fprintf(m->output, "  %s %s, %s, edge_%u\n", op, left, right, id);
    // 条件满足时跳过下面一段边处理，避免远距离条件分支。
    return id;
    // 返回编号，稍后定义匹配标签。
}

/* 发出与 skipBranch 匹配的内部标签，避免执行另一条路径的赋值。 */
static void skipLabel(Mips *m, unsigned id) {
// 从这里往回看　Mips.switchEdges、Mips.translate 会用到这个函数。
    fprintf(m->output, "edge_%u:\n", id);
    // 发出与 skipBranch 同编号的落点。
}

/* emitCode=0 只计数，1 才传参。下标 4 开始写到调用者栈底 16($sp) 及以后。 */
/*
 * 口试常问第 5 个参数。实参从 0 编号，前四个对应 $a0 到 $a3。
 * 第 5 个在调用者 sp+16。若被调函数分配 40 字节，则从新 sp+56 读到同一个地址。
 * 找写入看 arguments，找读取看 function，找预留空间看 inspectFunction。
 * jal 会改 $ra，仍需回到上层的非叶函数要保护它。普通 syscall 不用 jal。
 */
static int arguments(Mips *m, Cursor *c, int emitCode) {
// 联动检查　传参位置改三处。arguments 决定写哪，inspectFunction 决定留多少空间，function 决定到哪读。还要检查缓存入口、保存寄存器和系统调用约定。
    static const char *regs[] = {"$a0", "$a1", "$a2", "$a3"};
    // 前四个参数依次放入 a0 到 a3，改约定要同步函数入口。
    int count = 0;
    // 编号从零开始，第五个参数的 count 为 4。
    expect(m, c, "(");
    // 进入参数列表。
    while (!accept(c, ")")) {
    // 未遇到右括号就还有参数。
        type(m, c);
        // 先读完类型以保证游标指向操作数。
        const char *value = take(m, c);
        // 读取一个实际传入的值或指针。
        if (count >= INT_MAX / 4 - 4)
        // 稍后要乘四计算偏移，先检查范围。
            fail(m, "too many parameters");
            // 过多参数无法容纳。
        if (emitCode) {
        // 预扫描只统计，真正翻译才发汇编。
            if (count < 4)
            // 前四个走寄存器。
                load(m, value, regs[count]);
                // 读取实参到对应的 a 寄存器。
            else {
            // 参数寄存器已用完，剩下的值通过调用者的栈传递。
                load(m, value, "$t0");
                // 第五个起先用 t0 过渡。
                frameAccess(m, "sw", "$t0", count * 4);
                // 按参数原编号乘 4 写到调用者栈上，第五个就是偏移 16。
            }
        }
        count++;
        // 当前参数处理完，编号加一。
        if (!accept(c, ",")) {
        // 如果后面没有逗号。
            expect(m, c, ")");
            // 必须读到列表终点。
            break;
            // 结束枚举。
        }
    }
    return count;
    // 把参数总数交给预扫描估算出参区。
}

/* 输入一行，识别可选的结果名和等号，用二级指针返回名字，返回游标停在操作码。 */
static Cursor instruction(Mips *m, const Line *line, const char **result) {
// 从这里往回看　Mips.inspectFunction、Mips.translate 会用到这个函数。
    Cursor c = {line, 0};
    // 从这一行的第零个词开始。
    m->lineNumber = line->number;
    // 让后续错误指向正确 IR 行。
    *result = NULL;
    // 默认无目标结果，例如 store。
    if (peek(&c)[0] == '%') {
    // 若以局部名开头则存在赋值。
        *result = take(m, &c);
        // 拿走等号左边的名字，例如 %v3。
        expect(m, &c, "=");
        // 越过等号，下一个词应是操作码。
    }
    return c;
    // 返回停在操作码上的游标，调用者再读 add、call 等。
}

/* 当前只接收两个常量和相应前驱名。需要变量输入时先扩展结构和 edge 或用临时存储。 */
static void addPhi(Mips *m, Cursor *c, const char *result) {
// 联动检查　新汇合点先对照前驱标签。当前 addPhi 只读两路常数，edge 在跳转前写入值。任意值合流可考虑入口分配临时槽、分支写、汇合读。
    m->phis = grow(m, m->phis, &m->phiCapacity, m->phiCount + 1, sizeof(Phi));
    // 扩充合流记录表。
    Phi *p = &m->phis[m->phiCount++];
    // 取下一项并更新数量。
    p->label = m->block;
    // 记住结果所属的合流块。
    p->result = result;
    // 记住将写入哪个 SSA 名称。
    type(m, c);
    // 先消费 phi 的值类型。
    for (int j = 0; j < 2; j++) {
    // 本后端只支持两个来源，扩展还要改 Phi 和 edge。
        if (j)
        // 第二项前有逗号。
            expect(m, c, ",");
            // 跳过两对输入之间的分隔符。
        expect(m, c, "[");
        // 开始一个来源对。
        p->value[j] = number(m, take(m, c));
        // 只接受数字常量，变量形式需要另外设计。
        expect(m, c, ",");
        // 将值与来源标签隔开。
        const char *source = take(m, c);
        // 保存前驱块名。
        if (source[0] != '%')
        // 检查标签引用前缀。
            fail(m, "invalid phi input block");
            // 非法前驱就报告错误。
        p->previous[j] = source + 1;
        // 去掉百分号，以便 edge 与当前块名比较。
        expect(m, c, "]");
        // 读完本对来源。
    }
}

#include "Registers.h"
// 引入直接引入按使用区间挑选寄存器的实现。

/* Course MARS 2026 implements the SysY line and byte input rules.
   User functions have @fn_ names and cannot match this table. */
/* 查内置库函数。返回 0 时走正常函数调用。整数输入编号 5，字符输入编号 12。 */
static int syscallId(const char *callee) {
// 联动检查　新增库名查 initRuntime、codegenWrite 的签名表和 declare、syscallId。能翻译成已有调用时复用旧名字，带输入输出的调用还要检查 pureCall。
    static const struct { const char *name; int id; } table[] = {
    // 按 LLVM 函数名映射到模拟器的服务号。
        {"@get_int", 5}, {"@get_char", 12}, {"@get_string", 8},
        // 读整数、读字符、读字符串分别用 5、12、8。cin 读整数会命中第一项。
        {"@put_int", 1}, {"@put_char", 11}, {"@put_string", 4}
        // 打印整数、字符、字符串分别用 1、11、4。
    };
    for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); ++i)
    // 逐一比较被调函数名。
        if (!strcmp(callee, table[i].name)) return table[i].id;
        // 找到就返回服务号，translate 会走 syscall。
    return 0;
    // 零表示普通函数调用，走 jal 并考虑保护返回地址。
}

/* 预扫本函数，统计出参、局部对象、临时值、调用和保存区，确定栈帧。 */
static void inspectFunction(Mips *m, size_t first, size_t last) {
// 联动检查　传参位置改三处。arguments 决定写哪，inspectFunction 决定留多少空间，function 决定到哪读。还要检查缓存入口、保存寄存器和系统调用约定。
    /* 第一遍只统计用户调用，传参区在多次调用间复用。 */
    m->argumentCount = 0;
    // 重置本函数所需最大出参数量。
    m->nonleaf = 0;
    // 先按不调用普通函数处理。
    m->phiCount = 0;
    // 上一函数的 phi 记录不再有效。
    for (size_t i = first; i < last; i++) {
    // 第一遍扫描当前函数的所有 IR 行。
        const char *result;
        // 准备接收可能的等号左值。
        Cursor c = instruction(m, &m->lines[i], &result);
        // 定位本行操作码。
        if (accept(&c, "call")) {
        // 只需关注可能改写 ra 的调用。
            type(m, &c);
            // 跳过被调函数返回类型。
            if (syscallId(take(m, &c))) continue;
            // 库服务走 syscall，不占普通函数的出参区。
            int count = arguments(m, &c, 0);
            // 传入 0 只统计，不提前发指令。
            if (count > m->argumentCount)
            // 如果本次调用比之前都需要更多实参。
                m->argumentCount = count;
                // 更新整个函数的出参区上限。
            m->nonleaf = 1;
            // 普通调用会改写 ra，当前函数要保护它。
        }
    }

    m->used = m->nonleaf ? 4 * (m->argumentCount > 4 ? m->argumentCount : 4) : 0;
    // 非叶函数至少预留四个字，再按最大参数数扩展。第五个槽偏移为 16。
    /* 第二遍读函数头，数组形参只保存一个指针。 */
    Cursor header = {&m->lines[first - 1], 3};
    // 从 define、返回类型和函数名之后开始读形参。
    expect(m, &header, "(");
    // 吃掉函数头的左括号。
    while (!accept(&header, ")")) {
    // 直到参数表闭合为止。
        type(m, &header);
        // 越过形参类型。
        Slot *s = slot(m, take(m, &header), 1);
        // 为这个 %aN 创建槽。
        *s = (Slot){.offset=m->optimize ? -1 : allocate(m, 4, 4)};
        // 无优化立即分四字节，优化时暂标为未落栈。
        if (!accept(&header, ",")) {
        // 没有逗号就应到表尾。
            expect(m, &header, ")");
            // 检查右括号存在。
            break;
            // 停止处理形参。
        }
    }

    /* 第三遍扫描定义并收集 phi。跳转可能出现在 phi 之前。 */
    m->block = "entry";
    // 入块初始位置设为 entry。
    for (size_t i = first; i < last; i++) {
    // 第二遍找出定义、栈对象和合流信息。
        const char *result;
        // 准备读取本行的结果名。
        Cursor c = instruction(m, &m->lines[i], &result);
        // 解析可选结果与等号。
        const char *op = take(m, &c);
        // 取出操作码或标签名。
        if (accept(&c, ":"))
        // 紧跟冒号说明这一行定义基本块。
            m->block = op;
            // 更新 phi 所属的当前块。
        if (!result)
        // 没有等号左边就没有新槽。
            continue;
            // 跳到下一条。
        Slot *s = slot(m, result, 1);
        // 登记当前定义的 %vN。
        if (!strcmp(op, "alloca")) {
        // 遇到显式的栈空间申请。
            Type t = type(m, &c);
            // 读取宽度与数量。
            *s = (Slot){.offset=allocate(m, t.width * t.count, t.width), .object=1};
            // 分配真实对象空间，标 object 以便 load 取地址。
        } else {
        // 普通 SSA 结果按一个机器字安排后备位置，数组对象另走上支。
            *s = (Slot){.offset=m->optimize ? -1 : allocate(m, 4, 4)};
            // 普通值先尝试分配寄存器，未优化时直接给一个字。
            if (!strcmp(op, "phi"))
            // 合流指令需要提前记住前驱。
                addPhi(m, &c, result);
                // 收集来源，等前驱跳转时再做赋值。
        }
    }
    /* 竞速版先分寄存器，偏移为 -1 且未分到寄存器的值在此补栈槽。 */
    m->nsaved=0;
    // 清空上个函数保存的寄存器计数。
    if(m->optimize){
    // 有优化时才做寄存器分配。
        assignRegisters(m,first,last);
        // 调用 Registers.h 中的分析，标出哪些值可以留在寄存器里。
        for(size_t i=first-1;i<last;i++){
        // 连同函数头扫描，防止遗漏形参。
            Line *l=m->lines+i;
            // 读出这一行。
            for(size_t j=0;j<l->count;j++) if(local(l->words[j])){
            // 只处理 %aN 或 %vN 一类局部值。
                Slot *v=slot(m,l->words[j],0);
                // 找到它的槽。
                if(!v->reg && v->offset<0) v->offset=allocate(m,4,4);
                // 仍无物理寄存器且未落栈的值补一个字的空间。
            }
        }
    }
    if (m->nonleaf)
    // 非叶函数还要保存返回地址。
        allocate(m, 4, 4);
        // 预留一个字给 ra，实际写入偏移看 function。
    /* 向上取整。改成 16 字节对齐时要同步检查 allocate 的溢出余量。 */
    m->frame = (m->used + 7) & ~7;
    // 总帧长向上取八的倍数，改为十六时还要同步溢出余量和参数偏移测试。
}

/* 判断当前操作数是否为整数文本，依赖前端生成的有限 IR 形式。 */
static int literal(const char *name) {
// 从这里往回看　Mips.arithmetic、Mips.gep 会用到这个函数。
    return name[0] != '%' && name[0] != '@';
    // 这个后端约定局部名以 % 开头，全局名以 @ 开头，其余算术操作数按常数处理。
}

/* 先读操作数，再在 $t0 得到结果。新增运算符时同步改 translate 的白名单。 */
/*
 * 增加原生位运算时，先在 translate 引入操作码，再在这里选择对应 MIPS 指令。
 * 例如 LLVM xor i32 对应 xor $t0, $t0, $t1，两个源操作数要先装入。别让它落入末尾的余数分支。
 * 用变量、0、1、8、负数和左右交换分别测。只在常数 8 时错，检查 power 分支是否也判断了 op。
 * 有符号除法向零截断。-7/4 得 -1，直接算术右移得 -2，所以负数要先加偏置。
 */
static void arithmetic(Mips *m, Cursor *c, const char *result, const char *op) {
// 联动检查　在 expression 确认 IR 操作数格式，在 translate 分发，在 arithmetic 选指令。不要让新操作掉进余数分支。再用变量、常量和关闭优化三种情况测。
    Type t = type(m, c);
    // 消费元素类型，稍后用宽度决定是否截断。
    const char *left = take(m, c);
    // 拿左操作数，尚未装进寄存器。
    expect(m, c, ",");
    // 跳过分隔逗号。
    const char *right = take(m, c);
    // 拿右操作数，可能是可优化的常量。
    FILE *out = m->output;
    // 以后发出的文本写进这个输出流。

    if(m->optimize && opt.swap && literal(left) && (eq(op,"mul")||eq(op,"add"))){
    // 仅乘加满足此处交换条件。减法和除法不能照搬。
        const char *tmp=left; left=right; right=tmp;
        // 把左侧常数换到右侧，方便下方统一检查。
    }
    load(m, left, "$t0");
    // 让左值进入 t0，普通运算也把结果留在这里。
    int d=m->optimize && literal(right)?number(m,right):0;
    // 只在允许优化且右边是字面量时取常量，否则用零跳过快速路径。
    /* 关闭幂优化后走普通指令。魔数路径只适用于非二次幂。 */
    int power = d>0 && !(d&(d-1));
    // 正整数只有一个二进制位为 1 时才是二次幂。
    if(power && ((opt.powmul && eq(op,"mul")) ||
                 (opt.powdiv && (eq(op,"sdiv") || eq(op,"udiv"))) ||
                 (opt.powrem && (eq(op,"srem") || eq(op,"urem"))))){
    // 必须同时匹配操作码和对应开关。x xor 8 不能走乘法移位路径。
        int shift=0;
        // 从移零位开始寻找指数。
        while((1<<shift)!=d) shift++;
        // 找出 d 等于 2 的几次方。
        if(eq(op,"mul")) fprintf(out,"  sll $t0, $t0, %d\n",shift);
        // 乘正二次幂改左移，低 32 位乘积相同。
        else if(!shift){
        // 指数为零即除数或模数为 1。
            if(strstr(op,"rem")) fputs("  move $t0, $zero\n",out);
            // 模 1 直接清零，除以 1 保留原值。
        } else if(op[0]=='u'){
        // u 前缀表示无符号计算。
            if(eq(op,"udiv")) fprintf(out,"  srl $t0, $t0, %d\n",shift);
            // 无符号除二次幂只需逻辑右移。
            else fprintf(out,"  andi $t0, $t0, %d\n",d-1);
            // 无符号取余只留低位，即与 d 减一做按位与。
        } else {
        // 有符号除法要考虑负数的舍入方向。
            /* Bias negative dividends to round toward zero. */
            fprintf(out,"  sra $t1, $t0, 31\n  srl $t1, $t1, %d\n  addu $t1, $t0, $t1\n",32-shift);
            // 取符号掩码后生成偏置，负数加 d 减一，正数加零。
            if(eq(op,"sdiv")) fprintf(out,"  sra $t0, $t1, %d\n",shift);
            // 算术右移已修正的数，保证负数商向零截断。
            else fprintf(out,"  srl $t1, $t1, %d\n  sll $t1, $t1, %d\n  subu $t0, $t0, $t1\n",shift,shift);
            // 清掉修正值的低位得到商乘除数，再用原数减去它得余数。
        }
    } else if(!power && d>1 && ((opt.magicdiv && eq(op,"sdiv")) || (opt.magicrem && eq(op,"srem")))){
    // 正常数且非二次幂时，仅有符号除法和余数尝试倒数乘法。
        /* For k=floor(log2 d), round 2^(32+k)/d up. The error
           for any signed dividend is strictly less than 1/d. */
        int k=0;
        // 准备求常量除数的最高位。
        while((d>>(k+1))!=0) k++;
        // 求二进制位数减一，决定缩放距离。
        uint64_t scale=UINT64_C(1)<<(32+k);
        // 用 64 位构造足够大的缩放值。
        int32_t factor=(int32_t)((scale+d-1)/d);
        // 向上取整得到固定点乘数，再按 32 位存放。
        fprintf(out,"  li $t1, %d\n  mult $t0, $t1\n  mfhi $t1\n",factor);
        // 用乘积高半部近似带缩放的商。
        /* 有符号高半乘积少算了一份被除数。负商还需向零修正。 */
        if(factor<0) fputs("  addu $t1, $t1, $t0\n",out);
        // 乘数按有符号读成负值时补回少掉的被除数。
        fprintf(out,"  sra $t1, $t1, %d\n  srl $t2, $t0, 31\n  addu $t1, $t1, $t2\n",k);
        // 算术右移去掉缩放，再用原数的符号位修正向零截断。
        if(eq(op,"sdiv")) fputs("  move $t0, $t1\n",out);
        // 要商就移回统一结果寄存器。
        else fprintf(out,"  li $t2, %d\n  mult $t1, $t2\n  mflo $t1\n  subu $t0, $t0, $t1\n",d);
        // 要余数就按原数减去商乘除数恢复。
    } else if (m->optimize && opt.imm && strcmp(op, "add") == 0 && literal(right) &&
        shortImmediate(number(m, right))) {
    // 加法右边是有符号 16 位立即数且开关开启时，省掉单独装常数的指令。
        fprintf(out, "  addiu $t0, $t0, %d\n", number(m, right));
        // 直接把右常数加到 t0 中，结果仍在 t0。
    } else {
    // 不满足上述快速路径，按两个寄存器中的实际值运算。
        load(m, right, "$t1");
        // 普通路径把右操作数装进 t1。新增按位运算通常从这里往下看。
        if (!strcmp(op, "add"))
        // 识别 LLVM 的 add。
            fputs("  addu $t0, $t0, $t1\n", out);
            // 把两数相加直接写回 t0，xor 也用目标在前的三寄存器形式。
        else if (eq(op,"shl") || eq(op,"ashr") || eq(op,"lshr")) {
        // 移位量在寄存器中，选择可变移位指令。
            const char *ins=eq(op,"shl")?"sllv":eq(op,"ashr")?"srav":"srlv";
            // 算术右移保留符号位，逻辑右移高位补零。
            fprintf(out,"  %s $t0, $t0, $t1\n",ins);
            // 源值在 t0，位数在 t1，结果交给后面的 save。
        }
        else if (eq(op,"xor") || eq(op,"and") || eq(op,"or")) {
        // 白名单中的三种 IR 名字和 MIPS 助记符相同。
            fprintf(out,"  %s $t0, $t0, $t1\n",op);
            // 结果直接写回 t0，后面统一 save，不经 HI 或 LO。
        }
        else if (!strcmp(op, "sub"))
        // 识别减法，不能交换左右。
            fputs("  subu $t0, $t0, $t1\n", out);
            // 左减右，结果写回 t0。
        else if (!strcmp(op, "mul"))
        // 识别乘法。
            fputs("  mult $t0, $t1\n  mflo $t0\n", out);
            // mult 写 HI 和 LO，mflo 取低 32 位。按位与、异或不用 mflo。
        /* div 同时写 LO 商和 HI 余数。下方兜底是余数，新运算必须放在它之前。 */
        else if (!strcmp(op, "sdiv") || !strcmp(op, "udiv"))
        // 两个操作码分别表示有符号和无符号除法。
            fprintf(out, "  %s $t0, $t1\n  mflo $t0\n", op[0] == 'u' ? "divu" : "div");
            // 选 div 或 divu，商在 LO，用 mflo 读出。
        else
        // 其余已支持的运算是取余，扩展其他运算要在此之前分流。
            fprintf(out, "  %s $t0, $t1\n  mfhi $t0\n", op[0] == 'u' ? "divu" : "div");
            // 最后一个 else 当作求余，余数在 HI。新增操作必须在这条之前单独分流。
    }
    /* 只保留低八位，确保字符运算结果与 IR 宽度一致。 */
    if (t.width == 1)
    // 字符运算的结果应为一个字节。
        fputs("  andi $t0, $t0, 255\n", out);
        // 保留最低八位，防止高位影响后续计算。
    save(m, result, "$t0");
    // 将 t0 按 result 对应的分配位置存好。新增分支沿用这一句。
}

/* 按比较谓词生成 0 或 1。留意有符号、无符号以及大小关系是否调换两边。 */
static void comparison(Mips *m, Cursor *c, const char *result) {
// 从这里往回看　Mips.translate 会用到这个函数。
    const char *pred = take(m, c);
    // 先取比较谓词，例如 eq 或 slt。
    type(m, c);
    // 消费类型词，符号规则已经写在谓词里。
    load(m, take(m, c), "$t0");
    // 加载比较左边。
    expect(m, c, ",");
    // 越过逗号。
    load(m, take(m, c), "$t1");
    // 加载比较右边。
    FILE *out = m->output;
    // 准备写入汇编。
    if (!strcmp(pred, "eq") || !strcmp(pred, "ne")) {
    // 相等和不等只看位模式是否相同。
        fputs("  xor $t0, $t0, $t1\n", out);
        // 异或结果为零说明两数相同。这里实现比较，新增 xor 算术仍要去 arithmetic。
        fputs(!strcmp(pred, "eq") ? "  sltiu $t0, $t0, 1\n" :
                                    "  sltu $t0, $zero, $t0\n", out);
        // eq 检查无符号结果是否小于 1，ne 检查是否大于零。
    } else {
    // 排除相等与不等后，继续按有符号或无符号的顺序关系处理。
        if (strlen(pred) != 3 || (pred[0] != 's' && pred[0] != 'u') ||
            (pred[1] != 'l' && pred[1] != 'g') ||
            (pred[2] != 't' && pred[2] != 'e'))
        // 大小谓词由符号位、方向和是否含等号三部分组成，先验证形状。
            fail(m, "unsupported integer predicate");
            // 拒绝未知比较，防止生成错误方向。
        int swap = (pred[1] == 'g') != (pred[2] == 'e');
        // 大于和小于等于要把两数次序交换。
        fprintf(out, "  %s $t0, %s, %s\n", pred[0] == 'u' ? "sltu" : "slt",
                swap ? "$t1" : "$t0", swap ? "$t0" : "$t1");
        // 按有无符号选择 slt 或 sltu，再按 swap 安排左右数。
        if (pred[2] == 'e')
        // 对应带等号的非严格比较。
            fputs("  xori $t0, $t0, 1\n", out);
            // 用异或 1 反转已经得到的布尔值。
    }
    save(m, result, "$t0");
    // 保存 0 或 1，供分支或后续算术使用。
}

/* 计算元素字节地址并保存。int 下标乘 4，char 乘 1。此处不读元素值。 */
static void gep(Mips *m, Cursor *c, const char *result) {
// 从这里往回看　Mips.translate 会用到这个函数。
    Type source = type(m, c);
    // 读源类型，判断是数组对象还是元素指针。
    expect(m, c, ",");
    // 越过类型后的分隔符。
    type(m, c);
    // 消费基址的指针类型。
    load(m, take(m, c), "$t0");
    // 把基地址装进 t0。
    expect(m, c, ",");
    // 进入第一个下标。
    type(m, c);
    // 消费下标的整数类型。
    const char *index = take(m, c);
    // 先读第一个索引，参数指针通常只需这一项。
    if (source.array) {
    // 完整数组还有额外的聚合层。
        if (strcmp(index, "0"))
        // 检查第一个索引是否为零。
            fail(m, "unsupported array pointer index");
            // 此后端不支持跨多个数组对象跳跃。
        expect(m, c, ",");
        // 进入元素索引。
        type(m, c);
        // 消费该索引的类型。
        index = take(m, c);
        // 这次才取普通数组中的真实元素编号。
    }
    if (m->optimize && opt.gep && literal(index) &&
        (int64_t)number(m, index) * source.width >= INT32_MIN &&
        (int64_t)number(m, index) * source.width <= INT32_MAX) {
    // 只在常量下标乘元素宽度仍在有符号 32 位范围内时，预先计算偏移。
        int offset = number(m, index) * source.width;
        // 元素编号乘每项字节数得到字节距离。
        if (offset)
        // 零偏移直接沿用基地址。
            addOffset(m, "$t0", "$t0", offset);
            // 非零偏移交给可处理大常数的加法。
    } else {
    // 下标需要在运行时计算字节偏移。
        load(m, index, "$t1");
        // 动态下标在运行时装入 t1。
        if (source.width == 4)
        // int 每个元素四字节。
            fputs("  sll $t1, $t1, 2\n", m->output);
            // 左移两位得到字节偏移，char 不需要移。
        fputs("  addu $t0, $t0, $t1\n", m->output);
        // 基地址加字节偏移得到元素地址。
    }
    save(m, result, "$t0");
    // 保存的是指针，后续真正读写由 load 或 store 指令触发。
}

/* 写标量到目标位置，或按长度清零数组。宽度为 1 时注意字节写。 */
static void store(Mips *m, Cursor *c) {
// 联动检查　load 把操作数送到指定寄存器，save 记录 SSA 结果，memory 负责按地址访问对象。栈槽和寄存器位置由 inspectFunction、assignRegisters 决定。
    Type t = type(m, c);
    // 从 store 的值类型判断写多少字节。
    const char *value = take(m, c);
    // 读出准备写入的值。
    expect(m, c, ",");
    // 越过逗号，接下来才是目标。
    type(m, c);
    // 消费目标的指针类型。
    const char *pointer = take(m, c);
    // 读取目标地址的名字。
    const char *op = t.width == 4 ? "sw" : "sb";
    // 整数写一个字，字符写一个字节。
    if (!t.array) {
    // 普通标量或数组中的单个元素。
        load(m, value, "$t0");
        // 把待写的值装入 t0。
        memory(m, op, "$t0", pointer);
        // 根据指针位置选择直接或间接写入。
        return;
        // 标量写入完成，后面的循环只处理整个数组。
    }
    if (strcmp(value, "zeroinitializer"))
    // 检查聚合写入是否为整段清零。
        fail(m, "unsupported aggregate store");
        // 其他聚合写入形式暂不支持。
    if (t.count == 0)
    // 长度为零时。
        return;
        // 无需进入清零循环。
    load(m, pointer, "$t1");
    // 准备数组首地址。
    unsigned id = ++m->serial;
    // 分配独立循环标签以免多个数组重名。
    fprintf(m->output, "  li $t0, %d\nzero_%u:\n  %s $zero, 0($t1)\n"
                       "  addiu $t1, $t1, %d\n  addiu $t0, $t0, -1\n"
                       "  bne $t0, $zero, zero_%u\n", t.count, id, op, t.width, id);
    // t0 记录剩余项数，每轮向 t1 指向的元素写零、地址前进一个元素、计数减一，非零再循环。
}

/* 读多行 case 表，生成匹配跳转和默认路径。返回已经处理到的行号。 */
static size_t switchEdges(Mips *m, Cursor *c, size_t index, size_t last) {
// 从这里往回看　Mips.translate 会用到这个函数。
    type(m, c);
    // 读取 switch 判别值类型。
    load(m, take(m, c), "$t2");
    // 把判别值留在 t2，让每个 case 都和它比较。
    expect(m, c, ",");
    // 跳过分隔符。
    const char *otherwise = label(m, c);
    // 记住全部不匹配时去哪里。
    expect(m, c, "[");
    // 打开跨行的分支表。
    while (++index < last) {
    // 逐行前进，不能把表项当普通指令再次翻译。
        m->lineNumber = m->lines[index].number;
        // 让错误指向实际表项行。
        Cursor entry = {&m->lines[index], 0};
        // 从本表项第一词开始。
        if (accept(&entry, "]")) {
        // 右方括号表示再没有候选。
            edge(m, otherwise);
            // 所有比较均未命中就走默认边。
            return index;
            // 把已读到的最后行号交还给外层。
        }
        type(m, &entry);
        // 越过当前标签的类型。
        load(m, take(m, &entry), "$t1");
        // 加载标签常量。
        expect(m, &entry, ",");
        // 越过逗号。
        const char *target = label(m, &entry);
        // 读取该 case 的目的块。
        unsigned id = skipBranch(m, "bne", "$t2", "$t1");
        // 不相等就越过本次命中路径。
        edge(m, target);
        // 匹配成功时执行必要的合流处理再跳转。
        skipLabel(m, id);
        // 定义不匹配时继续比较的位置。
    }
    fail(m, "missing end of switch table");
    // 读到函数末尾仍没有右方括号。
    return index;
    // 失败通常已跳走，这里只保留接口返回形式。
}

/* 指令分发入口。返回最后处理的行号，多行 switch 等不能重复翻译。 */
/*
 * 后端接收一行行 IR，不会再看到 LVal、BET 或源程序关键字。
 * 如 %v3 = add i32 %v2, 1，instruction 读掉结果和等号，take 得 add，arithmetic 再读类型和两个数。
 * 若前端组合现有的 load、add、store 即可完成题目，通常无需加新操作码。
 * 若新操作码带有副作用，还要检查 inspectFunction、Optimize.h 与寄存器分析对读写的假设。
 */
static size_t translate(Mips *m, size_t index, size_t last) {
// 联动检查　在 expression 确认 IR 操作数格式，在 translate 分发，在 arithmetic 选指令。不要让新操作掉进余数分支。再用变量、常量和关闭优化三种情况测。
    const char *result;
    // 准备承接可选结果，例如 %v2。
    Cursor c = instruction(m, &m->lines[index], &result);
    // 先拆掉 %v2 和等号，游标停在真正的指令上。
    const char *op = take(m, &c);
    // 读取 LLVM 操作码，新增指令就在下面的分发链里找同类。
    FILE *out = m->output;
    // 汇编写入这里。
    if (accept(&c, ":")) {
    // 操作码后面有冒号，实际上读到的是标签。
        m->block = op;
        // 更新当前块名，供 phi 识别来源。
        fprintf(out, "block_%s_%s:\n", m->function, op);
        // 函数名和块名合起来，防止同名局部标签冲突。
    } else if (!strcmp(op, "alloca") || !strcmp(op, "phi")) {
    // alloca 已在预扫描分配，phi 在跳转边写入，此处不重复生成。
        /* Stack objects and phi incoming edges were handled by inspection. */
    } else if (!strcmp(op, "load")) {
    // 处理从指针读数据的 LLVM load。
        Type t = type(m, &c);
        // 取被读元素的宽度。
        expect(m, &c, ",");
        // 越过分隔符。
        type(m, &c);
        // 消费指针的类型。
        memory(m, t.width == 4 ? "lw" : "lbu", "$t0", take(m, &c));
        // 整数用 lw，字符用 lbu，从目标地址取值。
        save(m, result, "$t0");
        // 将读取结果保存在对应 SSA 槽。
    } else if (!strcmp(op, "store")) {
    // 识别写内存操作。
        store(m, &c);
        // 交给 store 区分普通写入和数组清零。输入结果也经过这里。
    } else if (!strcmp(op, "getelementptr")) {
    // 识别元素寻址。
        gep(m, &c, result);
        // 按下标和宽度算指针，尚未读值。
    } else if (!strcmp(op, "trunc") || !strcmp(op, "zext")) {
    // 处理截断或零扩展。
        type(m, &c);
        // 越过源类型。
        load(m, take(m, &c), "$t0");
        // 取原值。
        expect(m, &c, "to");
        // 匹配转换关键字。
        Type to = type(m, &c);
        // 看目标宽度。
        if (to.width == 1)
        // 目标是字节时。
            fputs("  andi $t0, $t0, 255\n", out);
            // 掩去高位，已有无符号字节扩展到字可直接复用。
        save(m, result, "$t0");
        // 存下转换结果。
    } else if (!strcmp(op, "add") || !strcmp(op, "sub") || !strcmp(op, "mul") ||
               !strcmp(op, "sdiv") || !strcmp(op, "udiv") || !strcmp(op, "srem") ||
               !strcmp(op, "urem") || !strcmp(op,"xor") || !strcmp(op,"or") || !strcmp(op,"and") ||
               eq(op,"shl") || eq(op,"ashr") || eq(op,"lshr")) {
    // 只有列在这里的算术指令会进 arithmetic。新增 xor 或 and 要同时检查两处。
        arithmetic(m, &c, result, op);
        // 此时游标指向类型，交给算术函数继续读取两个操作数。
    } else if (!strcmp(op, "icmp")) {
    // 整数比较，可能与下一条分支融合。
        /* 融合会吃掉下一条 br，因此比较结果必须只用一次，且不能绕过 phi。 */
        Line *next=&m->lines[index+1];
        // 预看下一行是否直接使用比较结果。
        if(m->optimize && opt.fusion && !m->phiCount && index+2<last && last-index<1000 &&
           slot(m,result,0)->refs==1 && eq(opcode(next),"br") && next->count==9 &&
           eq(next->words[2],result) && isLabel(&m->lines[index+2]) &&
           eq(m->lines[index+2].words[0],next->words[5]+1) &&
           (eq(peek(&c),"eq") || eq(peek(&c),"ne"))){
        // 要求结果只用一次、紧跟条件跳转、真块紧邻且无 phi，并限制距离和谓词。
            const char *branch=eq(take(m,&c),"eq")?"bne":"beq";
            // 真分支可以直落，故用相反条件跳到假分支。
            type(m,&c);
            // 越过比较类型。
            load(m,take(m,&c),"$t0");
            // 装入左侧值。
            expect(m,&c,",");
            // 越过操作数分隔符。
            const char *rhs=take(m,&c);
            // 取右侧名字。
            if(!eq(rhs,"0")) load(m,rhs,"$t1");
            // 与零比较可直接用 zero 寄存器。
            fprintf(out,"  %s $t0, %s, block_%s_%s\n",branch,
                    eq(rhs,"0")?"$zero":"$t1",m->function,next->words[8]+1);
            // 用一条条件跳转代替单独的比较、布尔结果和分支，目标是假块。
            return index+1;
            // 告诉外层下一行 br 也已消费。
        }
        comparison(m, &c, result);
        // 不能融合时正常生成一个布尔结果。
    } else if (!strcmp(op, "br")) {
    // 处理无条件和有条件两种跳转。
        if (!strcmp(peek(&c), "label")) {
        // 紧跟 label 表示无条件跳转。
            const char *target=label(m,&c);
            // 读取唯一目标块。
            if(!m->optimize || !opt.fall || m->phiCount || index+1>=last || !isLabel(&m->lines[index+1]) ||
               !eq(target,m->lines[index+1].words[0])) edge(m,target);
            // 只有无 phi 且目标紧随当前块时才可省去显式跳转，其他情况都交给 edge。
        } else {
        // 条件跳转要先读取布尔值，按条件分配两个出口。
            type(m, &c);
            // 有条件跳转先消费条件类型。
            load(m, take(m, &c), "$t0");
            // 把布尔值装入 t0。
            expect(m, &c, ",");
            // 越过逗号进入真目标。
            const char *yes = label(m, &c);
            // 读取真出口。
            expect(m, &c, ",");
            // 继续读取假目标。
            const char *no = label(m, &c);
            // 读取假出口。
            if(m->optimize && opt.cond && !m->phiCount && index+1<last && isLabel(&m->lines[index+1]) &&
               eq(m->lines[index+1].words[0],yes) && last-index<1000){
            // 开了直落优化、无 phi、目标足够近且下一块就是真分支时才走简化路线。
                fprintf(out,"  beq $t0, $zero, block_%s_%s\n",m->function,no);
                // 条件为零跳到假块，否则顺序执行真块。
                return index;
                // 这次只处理当前行，不吞掉下一行。
            }
            unsigned id = skipBranch(m, "beq", "$t0", "$zero");
            // 条件为零先越过真路径。
            edge(m, yes);
            // 条件为真时写入真边的 phi 值并跳转。
            skipLabel(m, id);
            // 从这里开始是假路径。
            edge(m, no);
            // 执行假边写回并前往假块。
        }
    } else if (!strcmp(op, "switch")) {
    // 遇到多行 switch。
        return switchEdges(m, &c, index, last);
        // 整张跳转表一起处理，返回表尾行号。
    } else if (!strcmp(op, "call")) {
    // 处理有返回或无返回的调用。
        Type resultType = type(m, &c);
        // 记录结果宽度，调用结束后可能要截断。
        const char *callee = take(m, &c);
        // 读被调用者名字，例如 @get_int。
        arguments(m, &c, 1);
        // 真正在寄存器和栈上传实参。
        int service = syscallId(callee);
        // 查这个名字有无内置服务号。
        if (service) {
        // 命中则无需 jal，也不会像普通嵌套调用那样覆盖 ra。
            /* max_len <= 0 leaves the stream and destination untouched. */
            unsigned done = 0;
            // 预备一个可选的输入结束标签。
            if (service == 8) {
            // 8 是字符串读取服务。
                done = ++m->serial;
                // 为跳过这次读入分配标签。
                fprintf(out, "  blez $a1, read_done_%u\n", done);
                // 长度非正时跳过系统调用，避免访问目标缓冲区。
            }
            fprintf(out, "  li $v0, %d\n  syscall\n", service);
            // 将服务号放入 v0 并执行 syscall。读整数后 v0 就变成读入值。
            if (done) fprintf(out, "read_done_%u:\n", done);
            // 补上前面跳过服务时需要的标签。
        } else {
        // 未匹配到系统服务号，生成普通函数调用并改写返回地址。
            fprintf(out, "  jal sub_%s\n", callee + 1);
            // 普通函数用 jal 跳转，返回地址写入 ra。
        }
        if (result) {
        // 只有 IR 左边有结果名字时才需要保存。
            if (resultType.width == 1)
            // 返回一个字符时。
                fputs("  andi $v0, $v0, 255\n", out);
                // 限制在一个字节内。
            save(m, result, "$v0");
            // 保存 v0 对应的结果。cin 接下来的 store 才负责写变量。
        }
    } else if (!strcmp(op, "ret")) {
    // 识别函数返回。
        if (type(m, &c).width)
        // 非 void 才有值需要传回。
            load(m, take(m, &c), "$v0");
            // 把返回值放入 v0。
        fprintf(out, "  j return_%s\n", m->function);
        // 所有 return 汇合到公共尾声，统一恢复现场。
    } else {
    // 当前后端没有识别这个操作码。新增 IR 指令时先看 translate 的分流。
        fprintf(stderr, "Unsupported LLVM opcode: %s\n", op);
        // 找不到操作码时打印实际拼写，新增指令先核对分发条件。
        fail(m, "cannot translate instruction");
        // 中止本次生成，防止误用残缺汇编。
    }
    return index;
    // 返回最后处理的 IR 行，外层会再加一。
}

/* 生成一个函数的入口、函数体和公共返回段。传参偏移以减栈前的 sp 为基准。 */
/*
 * 函数入口先扫描整段 IR 决定栈帧，再减 sp、保存返回地址和用到的 s 寄存器、接收参数。
 * 看返回值沿 translate 的 ret、公共出口和调用点的 $v0 跟踪。若只在递归时错，检查每层独立的栈槽，
 * 以及保存和恢复是否使用同一个偏移。不要把调用者旧 sp 和被调者减栈后的 sp 混为一谈。
 */
static void function(Mips *m, size_t headerIndex, size_t last) {
// 联动检查　传参位置改三处。arguments 决定写哪，inspectFunction 决定留多少空间，function 决定到哪读。还要检查缓存入口、保存寄存器和系统调用约定。
    static const char *regs[] = {"$a0", "$a1", "$a2", "$a3"};
    // 形参接收顺序须与 arguments 完全一致。
    const Line *header = &m->lines[headerIndex];
    // 找到本函数 define 头部。
    Cursor c = {header, 1};
    // 越过 define。
    m->lineNumber = header->number;
    // 让错误指向函数头。
    type(m, &c);
    // 消费返回类型。
    m->function = take(m, &c) + 1;
    // 去掉函数名前的 @ 作为汇编标签后缀。
    inspectFunction(m, headerIndex + 1, last);
    // 必须在减栈前算出总帧长、寄存器和 phi 信息。
    FILE *out = m->output;
    // 取出输出流。
    fprintf(out, "\nsub_%s:\n", m->function);
    // 发出供 jal 使用的函数入口标签。
    /* Cache the last completed result. Save keys in the caller's argument
       home area so nested calls cannot overwrite the outer keys. */
    /* 缓存探测在减栈前，写回在恢复 sp 后。此时 0 和 4 都属于调用者预留区。 */
    if(header->cache){
    // 只有获准缓存的函数才尝试快速返回。
        fprintf(out,"  la $t0, memo_%s\n  lw $t1, 0($t0)\n  beq $t1, $zero, miss_%s\n",m->function,m->function);
        // 加载单条缓存，未初始化时走 miss。
        for(int j=0;j<(header->count==8?1:2);j++)
        // 按支持的一或两个参数逐个核对。
            fprintf(out,"  lw $t1, %d($t0)\n  bne $t1, $a%d, miss_%s\n",4+4*j,j,m->function);
            // 任何参数不同都必须重新计算。
        fprintf(out,"  lw $v0, 12($t0)\n  jr $ra\nmiss_%s:\n",m->function);
        // 命中时从偏移 12 取上次结果，尚未建帧即可直接返回。
        for(int j=0;j<(header->count==8?1:2);j++) frameAccess(m,"sw",regs[j],4*j);
        // 未命中时先把原始输入保存在调用者提供的参数区。
    }
    if (m->frame)
    // 空帧可省去栈指针调整。
        addOffset(m, "$sp", "$sp", -m->frame);
        // 栈向低地址增长，先把 sp 减去整个帧长。
    if (m->nonleaf)
    // 普通嵌套调用会改写 ra。
        frameAccess(m, "sw", "$ra", m->frame - 4);
        // 把原返回地址存到新栈顶加 frame 减四处。

    for(int k=0;k<m->nsaved;k++)
    // 只保护分配器实际用到的 s 寄存器。
        frameAccess(m,"sw",savedRegs[k],m->saved[k]);
        // 按预留偏移保存调用者原值。
    expect(m, &c, "(");
    // 开始从函数头读取形参。
    for (int i = 0; !accept(&c, ")"); i++) {
    // i 从零开始数，见右括号停止。
        type(m, &c);
        // 跳过形参类型。
        const char *name = take(m, &c);
        // 取得局部名字 %aN。
        /* 入口已经减过 frame，故第 5 个参数应从新 sp + frame + 16 读取。 */
        if (i < 4)
        // 前四个仍在参数寄存器里。
            save(m, name, regs[i]);
            // 写到本函数分配的存储位置，后续调用可以覆盖 a 寄存器。
        else {
        // 其余形参从调用者的出参区读取，别漏掉本函数刚分配的栈帧。
            if (i > (INT_MAX - m->frame) / 4)
            // 大偏移相加前先检查整数范围。
                fail(m, "incoming argument offset is too large");
                // 无法表示的偏移不能继续翻译。
            frameAccess(m, "lw", "$t0", m->frame + i * 4);
            // 第五个参数 i=4。新 sp 加 frame 再加 16 才是调用者的原位置。
            save(m, name, "$t0");
            // 把栈传来的值绑定到本函数形参。
        }
        if (!accept(&c, ",")) {
        // 没有逗号则形参列表结束。
            expect(m, &c, ")");
            // 消费右括号。
            break;
            // 退出形参处理。
        }
    }

    for (size_t i = headerIndex + 1; i < last; i++)
    // 遍历函数体，不翻译函数头和结束花括号。
        i = translate(m, i, last);
        // translate 返回最后消费的行，融合和 switch 可以一次跨多行。
    fprintf(out, "return_%s:\n", m->function);
    // 公共返回标签，所有 ret 都跳到这里。
    for(int k=0;k<m->nsaved;k++)
    // 按入口保存次序枚举。
        frameAccess(m,"lw",savedRegs[k],m->saved[k]);
        // 从相同偏移恢复 s 寄存器。
    if (m->nonleaf)
    // 只在曾保存 ra 的函数中恢复它。
        frameAccess(m, "lw", "$ra", m->frame - 4);
        // 在释放栈帧之前取回原返回地址。
    if (m->frame)
    // 非零帧要还栈。
        addOffset(m, "$sp", "$sp", m->frame);
        // 把 sp 加回入口时的值。
    /* 缓存探测在减栈前，写回在恢复 sp 后。此时 0 和 4 都属于调用者预留区。 */
    if(header->cache){
    // 重新计算过的可缓存函数要更新条目。
        fprintf(out,"  la $t0, memo_%s\n  li $t1, 1\n  sw $t1, 0($t0)\n",m->function);
        // 取缓存地址，写入有效标记。
        for(int j=0;j<(header->count==8?1:2);j++){
        // 逐个恢复本次调用最初的参数。
            frameAccess(m,"lw","$t1",4*j);
            // 从已经恢复的调用者栈顶取旧实参。
            fprintf(out,"  sw $t1, %d($t0)\n",4+4*j);
            // 把参数存到缓存键区。
        }
        fputs("  sw $v0, 12($t0)\n",out);
        // 把返回值写到缓存的第四个字。
    }
    fputs("  jr $ra\n", out);
    // 按恢复后的 ra 跳回调用者。
}

/* 将一个十六进制字符转成数字。字符串转义的一个字节由两个数字拼出。 */
static int hexDigit(Mips *m, char ch) {
// 从这里往回看　Mips.global 会用到这个函数。
    if (ch >= '0' && ch <= '9')
    // 十进制数字范围。
        return ch - '0';
        // 减去字符零得到 0 到 9。
    if (ch >= 'A' && ch <= 'F')
    // 大写十六进制字母。
        return ch - 'A' + 10;
        // A 对应 10，依次增加。
    if (ch >= 'a' && ch <= 'f')
    // 小写十六进制字母。
        return ch - 'a' + 10;
        // a 同样对应 10。
    fail(m, "invalid string escape");
    // 其他内容不符合字符串的十六进制转义。
    return 0;
    // 正常失败已经跳走，不会拿零冒充有效输入。
}

/* 给一行全局定义，输出数据、对齐和初始化。检查数组字节数和字符串终止符。 */
static void global(Mips *m, Cursor *c) {
// 从这里往回看　Mips.module 会用到这个函数。
    const char *name = take(m, c);
    // 保存全局 IR 名。
    expect(m, c, "=");
    // 越过定义等号。
    if (accept(c, "private"))
    // 私有字符串常量有独立前缀。
        expect(m, c, "unnamed_addr");
        // 消费字符串常量的地址属性。
    else
    // 自己生成的普通全局符号带 internal 标志。
        expect(m, c, "internal");
        // 普通全局量使用 internal。
    if (!accept(c, "constant"))
    // 优先看是否为只读数据。
        expect(m, c, "global");
        // 否则必须明确是可写的 global。
    Type t = type(m, c);
    // 读元素宽度及个数。
    const char *directive = t.width == 4 ? ".word" : ".byte";
    // 整数用 word，字符用 byte。
    FILE *out = m->output;
    // 选择汇编输出流。
    if (t.width == 4)
    // 整数数据需要按四字节对齐。
        fputs(".align 2\n", out);
        // 对齐指数为二，即二的平方个字节。
    fprintf(out, "data_%s:\n", dataName(name));
    // 按统一命名规则写出定义标签。
    if (accept(c, "zeroinitializer")) {
    // 识别全零数据。
        fprintf(out, "  .space %d\n", t.count * t.width);
        // 按元素数量乘宽度保留空间。
    } else if (peek(c)[0] == 'c' && peek(c)[1] == '"') {
    // 识别 LLVM 字符串字面量。
        const char *s = take(m, c) + 2;
        // 跳过 c 和开引号。
        while (*s && *s != '"') {
        // 依次解码到闭合引号。
            int value = (unsigned char)*s++;
            // 先尝试按一个普通字节读取。
            if (value == '\\') {
            // 遇反斜杠要读两位十六进制。
                if (!s[0] || !s[1])
                // 先确认高位和低位都存在。
                    fail(m, "incomplete string escape");
                    // 两位不完整时报错。
                value = 16 * hexDigit(m, s[0]) + hexDigit(m, s[1]);
                // 将高半字节乘 16 后加低半字节。
                s += 2;
                // 前移两位，防止解码两次。
            }
            fprintf(out, "  .byte %d\n", value);
            // 每个字符生成一个数据字节，包括末尾零。
        }
    } else if (t.array) {
    // 处理显式的数组元素列表。
        expect(m, c, "[");
        // 匹配列表开头。
        for (int i = 0; i < t.count; i++) {
        // 按类型里声明的个数读取。
            if (i)
            // 第一项前不带分隔符。
                expect(m, c, ",");
                // 后续项前消费逗号。
            type(m, c);
            // 跳过元素类型。
            fprintf(out, "  %s %d\n", directive, number(m, take(m, c)));
            // 按元素宽度发出对应的数据项。
        }
        expect(m, c, "]");
        // 核对列表结束位置。
    } else {
    // 标量初始化只需要一条带具体数字的数据指令。
        fprintf(out, "  %s %d\n", directive, number(m, take(m, c)));
        // 单个标量只生成一条数据定义。
    }
}

/* 从整份 IR 产生数据、入口和各用户函数的汇编。 */
static void module(Mips *m) {
// 从这里往回看　Mips.translateModule 会用到这个函数。
    FILE *out = m->output;
    // 指向最终汇编流。
    fputs(".data\n", out);
    // 先声明数据段。
    size_t index = 0;
    // 从第一行有效 IR 开始。
    for (; index < m->lineCount; index++) {
    // 依次处理函数定义前的内容。
        const Line *line = &m->lines[index];
        // 取得本行的词表。
        m->lineNumber = line->number;
        // 更新错误报告位置。
        Cursor c = {line, 0};
        // 将行内游标归零。
        if (!strcmp(peek(&c), "define"))
        // 遇见函数定义就说明数据部分结束。
            break;
            // 保留本行给后面处理。
        if (!accept(&c, "declare"))
        // 外部声明不生成数据。
            global(m, &c);
            // 其余按全局数据或字符串处理。
    }
    if(m->optimize){
    // 优化开启时可能还需分配递归缓存。
        for(size_t i=index;i<m->lineCount;i++){
        // 逐个函数查看资格。
            size_t end=i+1;
            // 从函数头下一行开始。
            while(end<m->lineCount && !eq(m->lines[end].words[0],"}")) end++;
            // 找到函数闭合位置。
            analyze(m,i,end);
            // 分析纯度、递归与缓存条件。
            if(m->lines[i].cache)
            // 只给获准缓存的函数分配空间。
                fprintf(out,".align 2\nmemo_%s: .space 16\n",m->lines[i].words[2]+1);
                // 每项四个字，依次放有效位、两个参数槽和结果。
            i=end;
            // 本轮跳到当前函数末尾。
        }
    }
    fputs("\n.text\n.globl main\nmain:\n"
          "  jal sub_main\n  li $v0, 10\n  syscall\n", out);
    // 建立模拟器入口 main，调用真正的 sub_main，返回后以服务 10 退出。
    while (index < m->lineCount) {
    // 接着逐个生成所有用户函数。
        m->lineNumber = m->lines[index].number;
        // 将错误位置切到这次的函数头。
        Cursor c = {&m->lines[index], 0};
        // 从头部第一个词读取。
        expect(m, &c, "define");
        // 此处必须为 define。
        size_t last = index + 1;
        // 从第一条函数体指令开始找尾部。
        while (last < m->lineCount && strcmp(m->lines[last].words[0], "}"))
        // 只要没到闭合花括号。
            last++;
            // 继续向后扫描。
        if (last == m->lineCount)
        // 一直到文件结束都没找到。
            fail(m, "unterminated function");
            // 报告函数未闭合。
        function(m, index, last);
        // 把头部及函数体区间交给 function。
        index = last + 1;
        // 跳过右花括号转入下一函数。
    }

}

/* 设立错误恢复位置，读 IR。dump 非空时输出优化文本，否则生成目标代码。 */
static int translateModule(Mips *m, FILE *input, FILE *dump) {
// 从这里往回看　Mips.processIR 会用到这个函数。
    if (setjmp(m->failure))
    // 设置后端统一失败返回点。
        return 0;
        // 遇到 fail 的长跳转返回失败。
    readLines(m, input);
    // 切分全部 LLVM 行。
    if (dump) optimizeIR(m,dump);
    // 提供 dump 流时输出优化后的 IR。
    else module(m);
    // 否则直接生成汇编模块。
    return !ferror(m->output);
    // 检查目标流写入状态。
}

/* 建立本次翻译上下文并回收资源。外层通过返回值判断是否成功。 */
static int processIR(FILE *ir, FILE *output, int optimize, FILE *dump) {
// 从这里往回看　Mips.irOptimize、Mips.mipsWrite 会用到这个函数。
    Mips *m = calloc(1, sizeof(*m));
    // 新建清零的后端上下文。
    if (!m)
    // 分配失败时。
        return 0;
        // 通知上层翻译未完成。
    m->output = output;
    // 登记目标流。
    m->optimize = optimize;
    // 保存此次允许的优化状态。
    int ok = translateModule(m, ir, dump);
    // 执行翻译并暂存结果，随后无论成败都要清理。
    for (size_t i = 0; i < m->lineCount; i++) {
    // 逐行释放切词时分配的数据。
        free(m->lines[i].words);
        // 释放该行的词地址数组。
        free(m->lines[i].text);
        // 释放各词共用的文本空间。
    }
    free(m->lines);
    // 回收整张行表。
    free(m->buffer);
    // 回收可复用的读行缓冲。
    free(m->values);
    // 回收临时量槽表。
    free(m->parameters);
    // 回收形参槽表。
    free(m->phis);
    // 回收合流记录。
    free(m);
    // 最后释放后端上下文。
    return ok;
    // 将本次操作状态交还调用者。
}

/* 从 IR 流读入并写出优化的 IR。调用者再次读取输出流前需要回卷。 */
int irOptimize(FILE *ir, FILE *output) {
// 从这里往回看　Compiler.generateTarget 会用到这个函数。
    return processIR(ir, output, 1, output);
    // 传入非空 dump 流，指定只写优化后 IR。
}

#include "Peephole.h"
// 引入直接引入汇编输出前的局部清理实现。

/* 从 IR 生成 MIPS。若打开汇编优化则先写临时文件，再交给 optimizeAssembly。 */
int mipsWrite(FILE *ir, FILE *output, int optimize) {
// 从这里往回看　Compiler.generateTarget 会用到这个函数。
    if (!optimize || !(opt.copy || opt.self || opt.deadmove)) return processIR(ir, output, optimize, NULL);
    // 没有汇编后处理需求时直接翻译到最终文件。
    FILE *raw=tmpfile();
    // 否则用临时文件保存未经窥孔优化的汇编。
    if (!raw) raw = fopen("exam_raw.tmp", "w+b");
    // 若机房限制系统临时文件，改用当前可写目录下独立的英文临时文件。
    if (!raw) return 0;
    // 打开失败就报告失败。
    int ok=processIR(ir,raw,1,NULL) && optimizeAssembly(raw,output);
    // 先生成原始汇编，再由 Peephole.h 处理局部指令。
    return fclose(raw)==0 && ok;
    // 关闭临时文件并报告整个流程是否成功。
}
