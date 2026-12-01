// 最小示例：不需要任何外部代码，直接跑就能看到调用树。
//
//   TraceExample            打印文本树到控制台
//   TraceExample --html     生成 trace.html（可折叠 + 源码跳转）
//
// 换自己的代码：把下面的 Leaf / Middle / Recursive 换成你的函数即可。

#include "trace.h"

#include <cstdio>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace
{
    void Leaf() {}

    void Middle()
    {
        Leaf();
        Leaf();
    }

    // 递归：树里能直接看到自己套自己
    void Recursive(int depth)
    {
        if (depth <= 0)
            return;
        Leaf();
        Recursive(depth - 1);
    }

    void Slow()
    {
        volatile double sum = 0;
        for (int i = 0; i < 2000000; ++i)
            sum += i * 0.5;
        (void)sum;
    }
}

int main(int argc, char **argv)
{
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif

    // 默认生成网页报告；加 --text 则改成往控制台打文本树
    const bool useText = (argc > 1) && (std::string(argv[1]) == "--text");

    if (!X_Y::Trace::Init(X_Y::Trace::DefaultSymbolFile()))
    {
        std::printf("初始化失败：找不到符号表 %s\n", X_Y::Trace::DefaultSymbolFile());
        return 1;
    }

    // 演示用 0：所有函数都显示。实际调试建议 0.05~0.2ms。
    X_Y::Trace::SetMinMs(0.0);

    if (!useText)
        X_Y::Trace::SetHtmlOutput("trace.html");

    {
        XY_TRACE_TREE("example");
        Middle();
        Recursive(3);
        Slow();
    }

    X_Y::Trace::Shutdown();

    if (!useText)
        std::printf("已生成 trace.html（用浏览器打开）\n");

    return 0;
}
