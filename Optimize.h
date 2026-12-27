/* Internal passes on the tokenized, typed LLVM subset in Mips.c. */
/* 两段文字相同返回真，和 strcmp 返回零表示相同的约定相反。 */
static int eq(const char *a, const char *b) { return !strcmp(a, b); }
// 按内容比较两个操作码或名字，相等才是真。
/* 判断是否为 %v 或 %a 名字，避免把标签当作局部值。 */
static int local(const char *s) { return s[0]=='%' && (s[1]=='v'||s[1]=='a'); }
// 本模块只把 %v 和 %a 两类前缀当作局部值，块标签不算。
/* 检查一行是否有左侧 SSA 结果，例如 add 有，store 没有。 */
static int defines(Line *l) { return l->words[0][0]=='%'; }
// 等号左侧以百分号开头时才有结果名。
/* 有结果时取第三个词，无结果时取第一个。获取 IR 操作码优先用它。 */
static char *opcode(Line *l) { return l->words[defines(l)?2:0]; }
// 有结果跳过名字和等号，没结果直接看第一个词。
/* 判断一行是否是基本块标签。遇标签时块内传播要重新检查可用性。 */
static int isLabel(Line *l) { return l->count==2 && eq(l->words[1],":"); }
// 只有名字和冒号两项才是基本块边界。

/* The front end only takes addresses of arrays. A scalar-only function
   with no globals or external effects depends solely on its arguments.
   Definitions precede calls, except for direct recursion. */
/* 查已登记的纯函数。会读输入或改变外部可见状态的调用不能随意合并。 */
static int pureCall(Mips *m, const char *name) {
// 联动检查　先比 llvm_before.ll 与 llvm_ir.ll。新算术可先保留原指令。输入、输出、可见写入和未知调用要查传播、删除、调用复用及缓存资格。
    for(Line *l=m->pureFunctions;l;l=l->nextPure){
    // 沿已确认的纯函数链逐一查找。
        if(eq(l->words[2],name)) return 1;
        // 函数头的第三个词是带 @ 的名字，命中就返回真。
    }
    return 0;
    // 不在已知集合内就不能擅自复用调用结果。
}

/* 返回可替换当前 SSA 名的文本，NULL 表示保留原指令。除数为零时不能在宿主机上求值。 */
/*
 * 例 %v3 = add i32 2, 5 被分成七个词，w[2] 是 add，w[4] 是 2，w[6] 是 5。
 * 返回 "7" 表示下游可以用这个文本代替 %v3。加入新操作时先保留原指令也可，不能错套旧规则。
 * Codegen.constant 决定常量表达式的值，这里优化已经生成的 IR。关闭优化也必须能运行。
 */
static char *fold(Line *l) {
// 联动检查　先比 llvm_before.ll 与 llvm_ir.ll。新算术可先保留原指令。输入、输出、可见写入和未知调用要查传播、删除、调用复用及缓存资格。
    char **w=l->words, *op=w[2];
    // 取词数组和等号后的操作码。
    if(eq(op,"zext")||eq(op,"trunc")){
    // 先处理扩展和截断。
        if(!opt.fold || w[4][0]=='%') return NULL;
        // 关闭折叠或来源仍是临时值时保留原行。
        int n=(int)strtol(w[4],NULL,10);
        // 取出常数字面量。
        snprintf(l->constant,16,"%d",eq(op,"trunc")?(unsigned char)n:n);
        // 截断只留低八位，扩展保留已有无符号值。
        return l->constant;
        // 返回替代这条定义的常数文本。
    }
    if(l->count!=7 || !eq(w[5],",")) return NULL;
    // 仅识别七个词并以逗号分开的二元形式。
    char *x=w[4], *y=w[6];
    // 跳过结果、等号、操作码和类型，取得两个操作数。
    if(eq(op,"add")||eq(op,"mul")){
    // 只有加法和乘法进入可交换的分支。
        if(opt.algebra && eq(x,eq(op,"add")?"0":"1")) return y;
        // 消去左边的加零或乘一。
        if(opt.canonical && strcmp(x,y)<0){ w[4]=y; w[6]=x; x=w[4]; y=w[6]; }
        // 按固定次序排列左右文本，使 a+b 和 b+a 更容易匹配。
    }
    if(opt.algebra){
    // 代数化简可独立于常量折叠开关。
        if((eq(op,"add")||eq(op,"sub")) && eq(y,"0")) return x;
        // 加零和减零结果等于左值。
        if((eq(op,"mul")||eq(op,"sdiv")||eq(op,"udiv")) && eq(y,"1")) return x;
        // 乘一和除一不改变左值。
        if((eq(op,"sub")&&eq(x,y)) || (eq(op,"mul")&&(eq(x,"0")||eq(y,"0")))) return "0";
        // 相同值相减或乘零可用零替换。两个独立输入调用有不同的 SSA 名。
    }
    if(!opt.fold) return NULL;
    // 折叠关闭就保留尚未化简的指令。
    if(x[0]=='%'||y[0]=='%') return NULL;
    // 任一操作数仍是运行时名字就不能按常数算。
    uint32_t a=(uint32_t)strtol(x,NULL,10), b=(uint32_t)strtol(y,NULL,10), z;
    // 把两个常数视为 32 位模式，准备接收结果。
    if(eq(op,"add")) z=a+b;
    // 按低 32 位做加法。
    else if(eq(op,"sub")) z=a-b;
    // 同样做减法。
    else if(eq(op,"mul")) z=a*b;
    // 同样做乘法。
    else if(eq(op,"and")) z=a&b;
    // 右边为零也可以折叠，必须先于除零保护。
    else if(eq(op,"or")) z=a|b;
    // 位模式按 uint32_t 计算。
    else if(eq(op,"xor")) z=a^b;
    // 两个常数都已知才走这里，不会跳过有副作用的调用。
    else if(eq(op,"shl")) z=a<<(b&31);
    // 零位移也合法，不能落入下面的除零检查。
    else if(eq(op,"lshr")) z=a>>(b&31);
    // 无符号右移自然补零。
    else if(eq(op,"ashr")) z=(int32_t)a<0?~(~a>>(b&31)):a>>(b&31);
    // 负数算术右移时在高位补一。
    else if(!b) return NULL;
    // 除数为零时放弃折叠。新增可接受右零的操作要放在这句之前。
    else if(eq(op,"sdiv")) z=(int64_t)(int32_t)a/(int32_t)b;
    // 按有符号语义计算商，先扩宽以容纳极端值。
    else if(eq(op,"srem")) z=(int64_t)(int32_t)a%(int32_t)b;
    // 按有符号语义取余。
    else if(eq(op,"udiv")) z=a/b;
    // 无符号除法。
    else if(eq(op,"urem")) z=a%b;
    // 无符号取余。
    else return NULL;
    // 不认识的操作保留原指令，不能默认套用一种运算。
    snprintf(l->constant,16,"%d",eq(w[3],"i8")?(int)(z&255):(int32_t)z);
    // 根据结果宽度只保留有效位，再写成十进制文本。
    return l->constant;
    // 返回常量在本行中的持久存放位置。
}

typedef struct {
// 为每个 %v 维护优化时已知的事实。
    char *alias, *known;
    // alias 是可替代当前结果的值，known 是对象最近已知的内容。
    size_t block, uses;
    // 记录知识所在块与后续使用次数。
    int scalar, read, stores, invariant;
    // 是否标量、是否被读、写入数及是否在入口唯一写入。
    uint64_t bit;
    // 用于死存储分析的单个位。
    char *boolean;
    // 记录扩展之前的布尔量，用于消掉重复非零判断。
} Fact;
// 每个函数独立创建和释放此表。

/* 预扫函数，返回临时值表所需范围，同时检查纯函数和缓存资格。 */
static size_t analyze(Mips *m,size_t h,size_t end){
// 从这里往回看　Mips.module、Optimize.simplify 会用到这个函数。
    int recursive=0, calls=0;
    // 分别统计直接递归次数和全部调用次数。
    Line *head=m->lines+h;
    // 取得函数定义头。
    size_t max=1;
    // 即便没有临时量也预留一项。
    head->pure=opt.pure;
    // 仅在允许分析时假设纯，发现风险再撤销。
    for(size_t i=h;i<end;i++){
    // 连同函数头扫描。
        Line *l=m->lines+i;
        // 本次处理的一行。
        if(eq(opcode(l),"call")){
        // 识别全部带或不带结果的调用。
            calls++;
            // 记录调用次数。
            if(eq(l->words[defines(l)?4:2],head->words[2])) recursive++;
            // 按有无结果选择被调者位置，名字等于本函数就是直接递归。
        }
        for(size_t j=0;j<l->count;j++){
        // 再逐个检查这一行的词。
            char *s=l->words[j];
            // 取出当前词。
            if(s[0]=='%'&&s[1]=='v'){
            // 只用临时量编号估算表长。
                size_t n=(size_t)number(m,s+2)+1;
                // 编号从零算，因此容量至少为最大编号加一。
                if(n>max) max=n;
                // 更新函数内所需的最大表长。
            }
            if((i==h && eq(s,"*")) || (s[0]=='@'&&!eq(s,head->words[2])&&!pureCall(m,s)))
            // 指针形参或未知外部引用都可能带来副作用。输入函数也会阻止纯度成立。
                head->pure=0;
                // 撤销纯度资格。
        }
    }
    if(head->pure){ head->nextPure=m->pureFunctions; m->pureFunctions=head; }
    // 将确认纯的函数加入供后续调用检查的链表。
    head->cache=opt.memo && head->pure && recursive && calls>=2 && eq(head->words[1],"i32") &&
                (head->count==8 || head->count==11);
    // 仅为符合返回、参数、调用和递归限制的纯函数启用单项缓存。
    return max;
    // 返回所需的事实表容量。
}

/* Track up to 64 non-escaping scalars. Untracked locations retain stores.
   Switch tables use a separate lowering, so use the conservative fallback
   for those functions. Each block starts at an explicit label. */
typedef struct {
// 保存一个基本块的控制流和活跃性。
    size_t start, next[2], successors;
    // 块起点、最多两个后继及其个数。
    uint64_t use, def, in, out;
    // 先读集合、定义集合、入口活跃与出口活跃位图。
} LiveBlock;
// 每一位代表一个受跟踪的局部标量。

/* 返回本次读写对应的位掩码。零表示没有纳入已跟踪的标量。 */
static uint64_t location(Line *l, Fact *facts){
// 从这里往回看　Optimize.deadStores 会用到这个函数。
    char *s=l->words[l->count-1];
    // 当前生成器把 load 或 store 的指针放在行尾。
    return s[0]=='%' && s[1]=='v' ? facts[atoi(s+2)].bit : 0;
    // 取对象的位标记，未跟踪的地址不允许据此删写入。
}

/* 只追踪前 64 个标量，遇 switch 放弃本轮。先建图，再迭代活跃集合，最后逆序删写。 */
/*
 * 口试举例 x=1; x=2; print(x); 若 x 是没有别名的局部标量，第一写在读取前被覆盖。
 * 到分支处要看所有后继。任何一条路在覆盖前会读取旧值，就不能仅凭下一行删除它。
 * 被存入的值若来自输入调用，删除无用的 store 也要保留读取输入这一副作用。
 */
static void deadStores(Mips *m, Fact *facts, size_t h, size_t end){
// 联动检查　先比 llvm_before.ll 与 llvm_ir.ll。新算术可先保留原指令。输入、输出、可见写入和未知调用要查传播、删除、调用复用及缓存资格。
    size_t count=0, maxLabel=0, n=0;
    // 统计块数、最大标签号及已跟踪对象数。
    for(size_t i=h+1;i<end;i++){
    // 从定义头之后开始。
        Line *l=m->lines+i;
        // 取得本行。
        if(eq(opcode(l),"switch")) return;
        // 遇多路分支保守退出，当前结构最多记录两个后继。
        if(isLabel(l)){
        // 标签标志新的基本块。
            count++;
            // 增加块总数。
            if(l->words[0][0]=='b'){
            // 只解析本项目的 b 加数字命名。
                size_t id=atoi(l->words[0]+1);
                // 从 b 后取整数。
                if(id>maxLabel) maxLabel=id;
                // 记录标签映射表所需上界。
            }
        }
        if(eq(opcode(l),"alloca") && l->count==4 && n<64)
        // 只选择标量 alloca，并限制在位图容量内。
            facts[atoi(l->words[0]+2)].bit=UINT64_C(1)<<n++;
            // 每个候选对象独占一位。
    }
    if(!n || !count) return;
    // 无可跟踪标量或无块时无需继续。
    LiveBlock *blocks=calloc(count+1,sizeof(*blocks));
    // 多申请一个哨兵记录最后一块的结束位置。
    size_t *map=calloc(maxLabel+1,sizeof(*map));
    // 按标签数字快速反查对应基本块。
    if(!blocks||!map) fail(m,"no memory for liveness");
    // 检查两张表都分配成功。
    size_t b=0;
    // 下一块的编号。
    for(size_t i=h+1;i<end;i++){
    // 再次扫描所有标签。
        Line *l=m->lines+i;
        // 取本行记录。
        if(!isLabel(l)) continue;
        // 普通指令此轮不处理。
        if(l->words[0][0]=='b') map[atoi(l->words[0]+1)]=b;
        // 记标签编号到连续块编号的映射。
        blocks[b++].start=i;
        // 写入本块的第一行并推进块编号。
    }
    blocks[count].start=end;
    // 哨兵指向函数尾，最后一块也能通过后一项算范围。
    for(b=0;b<count;b++){
    // 逐块建立控制流和读写集合。
        LiveBlock *p=blocks+b;
        // 选中当前基本块。
        for(size_t i=p->start+1;i<p[1].start;i++){
        // 从标签后的第一条指令扫到下一标签前。
            Line *l=m->lines+i;
            // 取得块内一条语句。
            if(l->dead) continue;
            // 忽略前面已删除的行。
            if(eq(opcode(l),"br")){
            // 分支指令决定后继。
                for(size_t j=1;j<l->count;j++) if(eq(l->words[j],"label"))
                // 扫描每个 label 关键词。
                    p->next[p->successors++]=map[atoi(l->words[j+1]+2)];
                    // 将其后面的目标名转成块编号并追加。
            } else if(eq(opcode(l),"store")) p->def|=location(l,facts);
            // 写入使当前位置成为块内已定义对象。
            else if(eq(opcode(l),"load")) p->use|=location(l,facts)&~p->def;
            // 只记录在本块第一次写入前就需要旧值的对象。
        }
    }
    /* OUT 取所有后继 IN 的并集。IN = USE ∪ (OUT − DEF)，循环需要迭代到不变。 */
    int changed;
    // 用标志记录当前轮有没有变化。
    do {
    // 循环数据流需要反复求解。
        changed=0;
        // 本轮先假设已稳定。
        for(b=count;b>0;b--){
        // 按块的逆序传播。
            LiveBlock *p=blocks+b-1;
            // 取出从后往前的当前块。
            for(size_t j=0;j<p->successors;j++) p->out|=blocks[p->next[j]].in;
            // 出口需要所有后继入口活跃对象的并集。
            uint64_t in=p->use|(p->out&~p->def);
            // 入口需要先读对象，以及穿过本块仍未被覆盖的出口对象。
            if(in!=p->in){ p->in=in; changed=1; }
            // 入口集合有变化就再做一轮。
        }
    } while(changed);
    // 稳定后才允许删存储，否则会漏掉循环回边。
    for(b=0;b<count;b++){
    // 逐块进行第二阶段清理。
        uint64_t live=blocks[b].out;
        // 反向扫描从本块出口的活跃集合开始。
        for(size_t i=blocks[b+1].start;i>blocks[b].start+1;){
        // 从块末到块头依次回看。
            Line *l=m->lines+ --i;
            // 先减一再访问，避免读到下一标签。
            if(l->dead) continue;
            // 已删掉的指令不产生读写。
            uint64_t mask=location(l,facts);
            // 定位被访问对象的位。
            if(eq(opcode(l),"load")) live|=mask;
            // 读操作要求在它之前保留最近的写。
            if(eq(opcode(l),"store") && mask){
            // 仅分析有确定对象位的写入。
                if(!(live&mask)) l->dead=1;
                // 没有后续读取需要这个值，标记为可删。
                live&=~mask;
                // 跨过这次写后，对此前旧值的需求被截断。
            }
        }
    }
    free(blocks);
    // 回收基本块数据。
    free(map);
    // 回收标签映射。
}

/* 每个函数独立维护别名。先替换使用处，再尝试折叠和公共表达式匹配，最后清理死代码。 */
/*
 * 跟一条值传播。store 将值记为 known，后续 load 只有在该值仍可靠时才能替换。
 * 多条路径汇合时，某一路的常量不能代表全部路径。先对照 block、invariant 和 stores。
 * 两个相同文本的 get_int() 会消耗两次输入。新增读写外部状态的函数要避开纯调用复用与缓存。
 */
static void simplify(Mips *m,size_t h,size_t end){
// 联动检查　先比 llvm_before.ll 与 llvm_ir.ll。新算术可先保留原指令。输入、输出、可见写入和未知调用要查传播、删除、调用复用及缓存资格。
    size_t max=analyze(m,h,end);
    // 获取局部编号范围，顺便判断纯度和缓存资格。
    Fact *f=calloc(max,sizeof(*f));
    // 为每个名字创建一项初始为空的事实。
    if(!f) fail(m,"no memory for value numbers");
    // 无法建表则停止优化。
    for(size_t i=h+1;i<end;i++){
    // 第一次扫描只统计各位置被写几次。
        Line *l=m->lines+i;
        // 取当前行。
        char *p=l->words[l->count-1];
        // 行尾可能是 store 的目标地址。
        if(eq(opcode(l),"store") && p[0]=='%'&&p[1]=='v') f[atoi(p+2)].stores++;
        // 给对应局部对象累计写入次数。
    }
    size_t block=h;
    // 先以函数头作为起始边界。
    for(size_t i=h+1;i<end;i++){
    // 第二次从头传播已知值。
        Line *l=m->lines+i;
        // 取当前行。
        char **w=l->words, *op=opcode(l);
        // 操作码位置取决于有没有等号。
        if(isLabel(l)) { block=i; continue; }
        // 换块后更新边界，不跨块套用普通局部结论。
        for(size_t j=1;j<l->count;j++)
        // 跳过结果定义，从后续词开始寻找引用。
            if(w[j][0]=='%'&&w[j][1]=='v'){
            // 只看局部临时量。
                Fact *v=&f[atoi(w[j]+2)];
                // 查它此前已有的事实。
                if(v->alias) w[j]=v->alias;
                // 有等价替代值就把本次引用改成那个值。
            }
        char *ptr=w[l->count-1];
        // 尝试把行尾解释为访问目标。
        Fact *obj=ptr[0]=='%'&&ptr[1]=='v'? &f[atoi(ptr+2)]:NULL;
        // 只为认识的 %v 取对象信息。
        if(eq(op,"store")&&obj&&obj->scalar){
        // 只追踪不发生数组别名问题的普通标量写入。
            obj->invariant=(obj->stores==1 && block==h+1);
            // 入口块唯一一次写入可作为跨块传播的候选。
            obj->known=w[2]; obj->block=block;
            // 记录刚存入的值和它所在的块。
        }
        if(!defines(l)) continue;
        // 没有结果名就不需要计算结果别名。
        Fact *dest=&f[atoi(w[0]+2)];
        // 取得这次定义对应的事实项。
        if(eq(op,"alloca")) { dest->scalar=l->count==4; continue; }
        // 只把单一元素分配认作标量。
        if(eq(op,"phi")) continue;
        // 合流值依赖前驱，跳过普通局部复用。
        /* 跨块只信任入口唯一写入。普通块内记录不能越过分支直接使用。 */
        if(eq(op,"load")){
        // 对内存读取另做安全判断。
            if(!obj||!obj->scalar) continue;
            // 只允许追踪局部标量。数组或未知指针不能套用。
            if((opt.entry && obj->invariant) || (opt.local && obj->block==block)) dest->alias=obj->known;
            // 只在入口唯一写入或同块已知值条件满足时替换读取。
            else { obj->block=block; obj->known=w[0]; }
            // 否则把本次读取结果作为这个块内后续读取的依据。
        } else {
        // 其他产生结果的指令继续检查能否折叠或复用，调用要先排除副作用。
            if(eq(op,"call") && (!opt.calls || !pureCall(m,w[4]))) continue;
            // 未启用调用复用或函数不纯时直接保留。两个 get_int 必须各读一次。
            if(eq(op,"zext") && eq(w[3],"i1")) dest->boolean=w[4];
            // 记住一位布尔值扩展前的原名。
            if(opt.boolean && eq(op,"icmp") && eq(w[3],"ne") && eq(w[7],"0") &&
               w[5][0]=='%' && w[5][1]=='v') dest->alias=f[atoi(w[5]+2)].boolean;
            // 扩展布尔值再与零比较时，允许回到原先的一位布尔值。
            if(!dest->alias) dest->alias=fold(l);
            // 没有更早的替代值才尝试常量和代数化简。
            /* Limit comparison work on huge unrolled initializers. */
            for(size_t k=i; (eq(op,"call") || opt.cse) && !dest->alias && k>block+1 && i-k<128;){
            // 只在当前块向前有限回看，寻找可复用的相同计算。
                Line *p=m->lines+ --k;
                // 从紧邻的上一行开始倒查。
                if(p->dead || !defines(p) || p->count!=l->count) continue;
                // 只比较有效、有结果、长度相同的候选。
                size_t j=2;
                // 跳过各自的结果名和等号。
                while(j<l->count && eq(w[j],p->words[j])) j++;
                // 比较指令、类型和每个操作数。
                if(j==l->count) dest->alias=p->words[0];
                // 全部相同时使用先前定义的结果名。
            }
        }
        l->dead=dest->alias!=NULL;
        // 找到替代值才标记当前定义可以删除。
    }
    if(opt.dse) deadStores(m,f,h,end);
    // 按开关进行基于控制流的死存储分析。
    /* Reverse def-use walk. The only phi inputs in this IR are literals. */
    for(size_t i=end;i>h+1;){
    // 从函数最后一行倒着数真实使用。
        Line *l=m->lines+ --i;
        // 回退一位取得当前指令。
        if(l->dead) continue;
        // 已删行不再贡献引用。
        char **w=l->words;
        // 取该行的词表。
        if(opt.dce && defines(l)&&!eq(w[2],"call")&&!eq(w[2],"alloca")&&!f[atoi(w[0]+2)].uses){
        // 无结果使用且不属于调用或分配时才考虑删除。新增副作用指令要排除。
            l->dead=1; continue;
            // 标死后不再给它的输入累计引用。
        }
        for(size_t j=1;j<l->count;j++)
        // 检查保留下来的操作数。
            if(w[j][0]=='%'&&w[j][1]=='v') f[atoi(w[j]+2)].uses++;
            // 对使用到的 %v 增加引用次数。
    }
    if(!opt.unused) { free(f); return; }
    // 未启用无读清理就及时释放事实表。
    /* Eliminate stores to unobservable scalar objects, even across blocks. */
    for(size_t i=h+1;i<end;i++){
    // 再扫描存活指令。
        Line *l=m->lines+i;
        // 取当前行。
        if(!l->dead && eq(opcode(l),"load")){
        // 只看最终仍存在的 load。
            char *p=l->words[l->count-1];
            // 读出地址。
            if(p[0]=='%'&&p[1]=='v') f[atoi(p+2)].read=1;
            // 把这个局部对象标为确实有人读取。
        }
    }
    for(size_t i=h+1;i<end;i++){
    // 再次查找写入。
        Line *l=m->lines+i;
        // 取当前指令。
        char *p=l->words[l->count-1];
        // 读取可能的存储目标。
        if(eq(opcode(l),"store") && p[0]=='%' && p[1]=='v' && f[atoi(p+2)].scalar && !f[atoi(p+2)].read)
        // 仅对明确是局部标量且完全无读取的对象。
            l->dead=1;
            // 删除无用写入，产生值的输入调用仍须执行。
    }
    for(size_t i=h+1;i<end;i++){
    // 最后一遍查空闲的空间分配。
        Line *l=m->lines+i;
        // 定位当前行。
        if(eq(opcode(l),"alloca")){
        // 查看 alloca 定义。
            Fact *v=&f[atoi(l->words[0]+2)];
            // 查询该空间对应的使用事实。
            if(v->scalar && !v->read) l->dead=1;
            // 既是标量又无人读取才删掉分配。
        }
    }
    free(f);
    // 释放本函数事实表。
}

/* 逐函数调用 simplify，再写出保留下来的 IR。变更格式需考虑后端再次分词。 */
static void optimizeIR(Mips *m,FILE *out){
// 从这里往回看　Mips.translateModule 会用到这个函数。
    for(size_t i=0;i<m->lineCount;i++) if(eq(m->lines[i].words[0],"define")){
    // 扫描所有函数定义。
        size_t end=i+1;
        // 从头部后面开始找结束。
        while(end<m->lineCount&&!eq(m->lines[end].words[0],"}")) end++;
        // 以闭合花括号作为函数边界。
        simplify(m,i,end);
        // 只在这个函数范围内进行化简。
        i=end;
        // 跳过已处理的函数体。
    }
    for(size_t i=0;i<m->lineCount;i++){
    // 按原顺序重写优化后的 IR。
        Line *l=m->lines+i;
        // 取当前行。
        if(l->dead) continue;
        // 被标为删除的指令不输出。
        char **w=l->words;
        // 使用已替换过的词表。
        if(eq(w[0],"define")) fputc('\n',out);
        // 函数之间空一行便于阅读。
        if(!isLabel(l)&&!eq(w[0],"define")&&!eq(w[0],"declare")&&w[0][0]!='@'&&!eq(w[0],"}"))
        // 排除标签、声明、全局和函数边界。
            fputs("  ",out);
            // 普通函数体指令缩进两格。
        for(size_t j=0;j<l->count;j++){
        // 按分词顺序重组文本。
            if(j&&!strchr(",):*(",w[j][0])&&!eq(w[j-1],"(")) fputc(' ',out);
            // 根据逗号、括号、指针等标点决定是否加空格。
            fputs(w[j],out);
            // 写出实际内容。
        }
        fputc('\n',out);
        // 一条 IR 一行，后端读取时仍靠换行定位。
    }
}
