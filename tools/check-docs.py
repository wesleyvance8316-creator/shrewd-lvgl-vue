#!/usr/bin/env python3
"""文档里的接口必须真的存在 —— 抓「文档还写着 `ref_init`」这类。

看的是 **markdown 里像函数调用的 token**(`shrewd_xxx(...)`),逐个到公开头里
查有没有同名声明。**签名不比、只比名字** —— 签名漂移靠 doxygen 与编译器,
这里抓的是"文档在说一个已经不存在的东西"。

    usage: tools/check-docs.py [DOC ...]

不给 DOC 就扫 `docs/*.md`。头文件取本仓 `include/` 与 shrewd-basic 的 `include/`。

为什么需要它:这次重构中 `ref_init` 改名成 `ref_bind`,文档里前后漏了三处
(`api.md` / `reflect-api.md` / `reflect.md`)。**接口文档和接口一起改**这件事
靠人记是记不住的。
"""
import re
import sys
from pathlib import Path

CALL = re.compile(r"\b(shrewd_[A-Za-z0-9_]{6,})\s*\(")

# 这些是概念/宏/回调类型,不是"要在头文件里找同名声明"的东西。
ALLOW = {
    "shrewd_lv_view_watch_fn",
    "shrewd_lv_view_guard_fn",
    "shrewd_lv_view_trace_fn",
    "shrewd_lv_view_nav_pred_fn",
}


def header_text() -> str:
    root = Path(__file__).resolve().parent.parent
    parts = []
    for d in (root / "include", root.parent / "shrewd-basic" / "include"):
        if d.is_dir():
            for f in sorted(d.rglob("*.h")):
                parts.append(f.read_text(encoding="utf-8", errors="replace"))
    return "\n".join(parts)


def main() -> int:
    if sys.argv[1:]:
        docs = [Path(a) for a in sys.argv[1:]]
    else:
        docs = sorted((Path(__file__).resolve().parent.parent / "docs").glob("*.md"))
    headers = header_text()
    fail = 0
    seen = set()
    for doc in docs:
        if not doc.is_file():
            continue
        for line_no, line in enumerate(doc.read_text(encoding="utf-8", errors="replace").split("\n"), 1):
            for m in CALL.finditer(line):
                name = m.group(1)
                if name in ALLOW or name in seen:
                    continue
                seen.add(name)
                if name not in headers:
                    print(f"doc-api: {doc}:{line_no}: `{name}` 在公开头里不存在")
                    fail = 1
    if fail:
        print("doc-api: 文档在说一个已经不存在的接口 —— 一起改,别留旧名")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
