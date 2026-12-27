"""在临时目录验证 Super。传 --mars 指向课程模拟器可实际执行汇编。"""
import argparse
import concurrent.futures
import json
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent
# 从脚本定位工程，允许在其他路径调用。
EXAMPLES = ROOT / 'Examples'
# 样例源码和预期结果一起保存。

def execute(cmd, folder, data=b''):
    result = subprocess.run(cmd, cwd=folder, input=data, capture_output=True, timeout=30)
    # 隔离标准输入、输出和错误，死循环超时退出。
    if result.returncode:
        raise RuntimeError(f'exit {result.returncode} ' + result.stderr.decode(errors='replace')[:500])
    # 构建、编译器和 MARS 返回失败都要报告。
    return result.stdout.decode('utf-8').replace('\r\n','\n')
    # 兼容 Windows 换行，保留其他空白以检查输出格式。

def check_one(job):
    name, spec, mode, exe, jar = job
    # 每个任务独立验证一个样例的一种配置。
    try:
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            # 并行运行时不共享 testfile.txt 或输出文件。
            (folder/'testfile.txt').write_bytes((EXAMPLES/(name+'.sy')).read_bytes())
            # 原样复制样例，保证错误行号一致。
            flags = ['--strict-init'] if spec['strict'] else []
            # 仅指定样例启用严格初值检查。
            execute([exe,mode,*flags],folder)
            # 编译源程序，读取诊断后再决定是否执行 MIPS。
            errors = (folder/'error.txt').read_text(encoding='utf-8')
            if errors != spec['errors']:
                raise ValueError(f"expected errors {spec['errors']!r}, got {errors!r}")
            # 错误题需比对行号和字母，正常题要求没有诊断。
            if errors:
                if (folder/'mips.txt').exists() or (folder/'llvm_ir.ll').exists():
                    raise ValueError('unexpected output after diagnostic')
                # 不允许沿用错误输入对应的目标产物。
            else:
                for f in ('llvm_before.ll','llvm_ir.ll','mips.txt'):
                    if (folder/f).stat().st_size == 0:
                        raise ValueError('empty '+f)
                # 没有模拟器时只能验证产物存在且非空。
                if jar:
                    cmd = ['java','-jar',jar,'--no-copyright','--messages-to-stderr',
                           '--assemble-error-exit-code=2','--simulate-error-exit-code=3',
                           '--max-steps=5000000','mips.txt']
                    # 使用课程版命令行，执行步数也有限制。
                    actual = execute(cmd,folder,spec['input'].encode())
                    # 输入是给被编译的程序的，前一步编译器只读源码文件。
                    if actual != spec['output']:
                        raise ValueError(f"expected {spec['output']!r}, got {actual!r}")
                    # 对比实际输出，包含空格和末尾换行。
    except (OSError, RuntimeError, ValueError, subprocess.TimeoutExpired) as exc:
        return f'FAIL {name} {mode} {exc}'
    # 一个样例失败也让其余样例跑完。
    return ''
    # 空字符串表示本项通过。

def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('--mars',type=Path,help='Path to course MARS jar')
    cli.add_argument('--case',default='',help='Case prefix, e.g. 01 or E')
    cli.add_argument('--jobs',type=int,default=3)
    cli.add_argument('--cc',default=os.environ.get('CC','gcc'))
    args = cli.parse_args()
    # 可自选模拟器、样例前缀、并行数和本机 C 编译器。
    jar = args.mars.resolve() if args.mars else None
    if jar and not jar.is_file():
        cli.error('MARS jar not found')
    # 在切换到临时目录以前解析绝对路径。
    cases = json.loads((EXAMPLES/'cases.json').read_text(encoding='utf-8'))
    # 读取测试说明、输入、预期输出和诊断。
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp)/'Compiler.exe'
        # Windows 与 macOS 均可以显式运行这个文件。
        sources = sorted(ROOT.glob('*.c'))
        subprocess.run([args.cc,'-std=c11','-O2','-Wall','-Wextra',*sources,'-o',exe],check=True)
        # 每次都重新编译当前目录里的源文件。
        jobs = [(n,s,m,exe,jar) for n,s in cases.items() if n.startswith(args.case)
                for m in ('--opt','--no-opt')]
        # 全开与全关各跑一次。
        if not jobs or args.jobs < 1:
            cli.error('No matching cases or invalid job count')
        with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
            failures = [msg for msg in pool.map(check_one,jobs) if msg]
        # 每个任务有独立目录，失败列表按用例顺序显示。
        for message in failures:
            print(message)
        print('MIPS + diagnostics' if jar else 'Build + diagnostics only (MIPS not executed)')
        print(f'{len(jobs)-len(failures)}/{len(jobs)} PASS')
        # 明确区分只生成与实际执行。
        return int(bool(failures))
        # 失败时设置非零退出码。

if __name__ == '__main__':
    raise SystemExit(main())
    # 仅作为脚本直接启动时运行。
