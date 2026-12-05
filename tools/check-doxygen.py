#!/usr/bin/env python3
"""公开接口必须带 doxygen —— 缺就红。

看的是**公开头文件**里以 `shrewd_` 开头的函数/原型声明:它上面最近的非空行
必须是 `*/`(即紧挨着一个块注释结尾)。参数、返回、所有权语义都在那里面写。

    usage: tools/check-doxygen.py [PATH ...]

不给 PATH 就扫 `include/` 与 `library/` 下的 `*.h`,**以及 shrewd-basic 的公开头**
(跨仓:那边的接口文档一直是裸奔的,靠人盯盯不住)。
"""
import re
import sys
from pathlib import Path

# 一条公开声明:`int shrewd_x(...)` / `void shrewd_x(...)` / `shrewd_x_t *shrewd_x(...)`
DECL = re.compile(r"^[a-zA-Z_][\w \t\*]*\bshrewd_[\w]+\s*\(")


def check(path: Path):
    """返回这个文件里缺 doxygen 的行号列表。"""
    bad = []
    lines = path.read_text(encoding="utf-8").split("\n")
    in_block = False
    for i, line in enumerate(lines):
        stripped = line.strip()
        # 粗略地跟住块注释的开合就够:声明都在顶层,不会埋在注释里。
        if not in_block and stripped.startswith("/*"):
            in_block = not stripped.endswith("*/") or stripped.startswith("/**")
            if stripped.endswith("*/"):
                in_block = False
            continue
        if in_block:
            if "*/" in stripped:
                in_block = False
            continue
        if stripped.startswith("*") or stripped.startswith("//"):
            continue
        if not DECL.match(stripped):
            continue
        # 往上找最近的非空行
        j = i - 1
        while 0 <= j and not lines[j].strip():
            j -= 1
        prev = lines[j].strip() if 0 <= j else ""
        if not prev.endswith("*/"):
            bad.append(i + 1)
    return bad


def main() -> int:
    if sys.argv[1:]:
        roots = [Path(a) for a in sys.argv[1:]]
    else:
        roots = [Path("include"), Path("library")]
        # 跨仓:兄弟仓的公开头也纳入。它不在本仓,但接口文档是一起的。
        basic = Path(__file__).resolve().parent.parent.parent / "shrewd-basic" / "include"
        if basic.is_dir():
            roots.append(basic)
    files = []
    for r in roots:
        files.extend(sorted(r.rglob("*.h")) if r.is_dir() else [r])
    fail = 0
    for f in files:
        bad = check(f)
        if bad:
            fail = 1
            for n in bad:
                print(f"doxygen: {f}:{n}: 公开接口缺 doxygen")
    if fail:
        print("doxygen: 有接口没写注释 —— 公开接口必须带 doxygen")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
