#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace X_Y::Trace
{
    // 当前 exe 对应的符号表文件名。
    // CMake 会通过 XY_TRACE_SYMBOLS_FILE 宏注入（每个目标一个名字，避免多目标互相覆盖）。
    inline const char *DefaultSymbolFile() noexcept
    {
#ifdef XY_TRACE_SYMBOLS_FILE
        return XY_TRACE_SYMBOLS_FILE;
#else
        return "symbols.txt";
#endif
    }

    // 读 symbols.txt（由 nm 生成）并算出 ASLR 偏移。
    // main 开头调一次；失败返回 false，之后所有 Trace 都不输出。
    bool Init(const char *symbolFile);

    void Shutdown();

    bool IsReady();

    // 运行期开关（默认开）
    void SetEnabled(bool enabled);
    bool Enabled();

    // 打印过滤：短于这个耗时的节点被折叠；超过深度的不再展开
    void SetMinMs(double milliseconds);
    void SetMaxDepth(int depth);

    // 输出模式（默认打印到控制台）。
    // 设了 HTML 路径后：Tree 不再打印，而是攒下来，Shutdown 时写一份网页报告。
    void SetHtmlOutput(const char *path);

    // 把地址翻译成函数名（查不到返回 "0x..."）
    const std::string &Resolve(std::uintptr_t address);

    // RAII：构造时记下窗口起点，析构时把窗口内的事件打印成一棵树。
    class Tree
    {
    public:
        explicit Tree(const char *name);
        ~Tree();

        Tree(const Tree &) = delete;
        Tree &operator=(const Tree &) = delete;

    private:
        std::string m_Name;
        std::size_t m_Start = 0;
        bool m_Active = false;
    };
}

// 一行开窗：
//   { XY_TRACE_TREE("Handle"); ... }
#define XY_TRACE_TREE(name) ::X_Y::Trace::Tree xy_trace_tree_##__LINE__(name)
