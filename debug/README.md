# XYTrace

编译期插桩的**函数调用树追踪**：不用在函数里写日志，运行时打印/生成一棵带耗时的调用树。
递归会自然嵌套，一眼能看出来。

```
┌ example
├─ Middle()  0.3µs
│  ├─ Leaf()  0.0µs
│  └─ Leaf()  0.1µs
├─ Recursive(int)  0.4µs
│  └─ Recursive(int)  0.3µs
│     └─ Recursive(int)  0.1µs
└─ Slow()  3.370ms
└ 合计 3.370ms · 11 个调用 · 最深 3 层
```

也可以生成网页报告：可折叠、可按名字过滤、点函数跳源码。

---

## 快速开始

```bash
cmake -S . -B build
cmake --build build
./bin/TraceExample             # 控制台文本树
./bin/TraceExample --html      # 生成 bin/trace.html（浏览器打开）
```

零依赖，只需要 `nm` 和 `addr2line`（一般和 g++ 放一起，CMake 自动找）。

产物在 `bin/`：`TraceExample.exe` + `TraceExample.symbols.txt`

---

## 追踪自己的代码

**1. 写一个测试文件**（参考 `bench/example.cpp`）

```cpp
#include "trace.h"

int main()
{
    X_Y::Trace::Init(X_Y::Trace::DefaultSymbolFile());

    {
        XY_TRACE_TREE("我要看这一段");
        YourFunction();       // 里面的所有函数调用都会进树
    }

    X_Y::Trace::Shutdown();
    return 0;
}
```

**2. 在 `CMakeLists.txt` 末尾加一行**

```cmake
xy_trace_add(MyTest bench/my_test.cpp)
```

`xy_trace_add` 一次做完：建目标、链接追踪库、开插桩、生成符号表。

**3. 要顺带追踪别的源文件**，把它们也列进来（会一起插桩）：

```cmake
xy_trace_add(MyTest bench/my_test.cpp ../src/foo.cpp ../src/bar.cpp)
target_include_directories(MyTest PRIVATE ../include)
```

---

## 两个输出

### 1. 控制台文本树（默认）

```cpp
XY_TRACE_TREE("名字");
```

### 2. HTML 报告

```cpp
X_Y::Trace::SetHtmlOutput("trace.html");   // 加这一行
```

运行完打开 `bin/trace.html`：

- 树可折叠 / 展开
- 顶部输入框按函数名过滤
- 滑块「只看 > N µs」
- 节点后面的 `foo.cpp:125` 是链接 → 编辑器跳到那一行

---

## 必须知道的五条

| # | 规则 | 违反的后果 |
|---|---|---|
| 1 | 被追踪的源码要开 `-finstrument-functions` | 树是空的 |
| 2 | `trace.cpp` / `trace_hooks.cpp` **不能**插桩 | 栈溢出（printf 递归） |
| 3 | 构建用 `-O0` | 小函数被内联，树里消失 |
| 4 | 符号表必须和 exe 同一次构建 | 函数名张冠李戴 |
| 5 | 单线程 | 多线程事件会串 |

第 1~4 条 `xy_trace_add()` 都处理了，别绕过它。

**阈值别设太大**：几百纳秒的空函数会被过滤掉，连带整棵子树消失，看起来像"没执行"。
调试时先用 `0.0` 看全貌。

---

## 排查表

| 现象 | 原因 | 处理 |
|---|---|---|
| 全是 `0x7ff7...` | 符号表没找到 | 看 `bin/<目标>.symbols.txt` 在不在 |
| 函数名不对 | 符号表是旧的 | 重新编译（POST_BUILD 会自动重生成） |
| 树里只有几个函数 | 被内联了 | 确认用了 `xy_trace_add()`（`-O0`） |
| 树是空的 | 没插桩，或没写 `XY_TRACE_TREE` | 检查编译参数和窗口 |
| 一点就崩 | 钩子文件被插桩 | 检查 `trace/CMakeLists.txt` 里的排除 |
| 源码链接指到系统头 | libc 包装函数 | 忽略，或按名字过滤 |

---

## 目录

```
debug/
├─ CMakeLists.txt      入口：加目标用 xy_trace_add()
├─ bench/
│   example.cpp        自带示例，开箱即跑
├─ trace/              库本体，平时不用动
│   include/trace.h
│   src/trace.cpp            符号表 + 树重建 + 文本/HTML 渲染
│   src/trace_hooks.cpp      插桩钩子（必须不插桩）
│   cmake/gen_symbols.cmake  nm 导表
├─ bin/                产物
└─ build/              构建目录
```

---

## 放进 Modules

这个目录自包含，拷进 `Modules/Debug/` 即可（不是放进 `src/`）：

1. `trace/` 里的 `CMakeLists.txt`、`include/`、`src/` 上提一层到 `Debug/`
2. `Modules/CMakeLists.txt` 加一行 `add_subdirectory(Debug)`
3. 引用改成 `#include "Debug/trace.h"`

---

## 原理

```
编译器插桩 → __cyg_profile_func_enter/exit
          → 环形缓冲记 (地址, 时间戳)
XY_TRACE_TREE 划窗口
          → 析构时用 nm 符号表把地址翻译成名字
          → 栈式重建 → 文本树 / HTML
```

`addr2line` 只在生成 HTML 时批量跑一次，把地址翻成 `文件:行号`。
