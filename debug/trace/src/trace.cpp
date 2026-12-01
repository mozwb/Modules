#include "trace.h"
#include "trace_detail.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

#if defined(__GNUG__)
#include <cxxabi.h>
#endif

extern "C" void xy_trace_anchor();

namespace X_Y::Trace
{
    namespace
    {
        struct Symbol
        {
            std::uintptr_t address = 0;
            std::uintptr_t size = 0;
            std::string name;
        };

        struct Node
        {
            std::string name;
            std::uintptr_t address = 0; // 用于 addr2line 反查源码位置
            std::string source;         // "D:/path/room.cpp:120"，HTML 渲染前填
            std::uint64_t start = 0;
            double ms = 0;
            int depth = 0;
            std::vector<int> children;
        };

        // 一次 TraceTree 捕获下来的整棵树（给 HTML 用）
        struct CapturedTree
        {
            std::string title;
            std::vector<Node> nodes;
            double totalMs = 0;
            int count = 0;
            int maxDepth = 0;
        };

        std::vector<Symbol> g_Symbols;
        std::unordered_map<std::uintptr_t, std::string> g_Cache;
        std::uintptr_t g_Base = 0;
        std::string g_SymbolPath;
        bool g_Ready = false;
        bool g_Enabled = true;
        double g_MinMs = 0.05;
        int g_MaxDepth = 16;

        // HTML 输出
        std::string g_HtmlPath;
        std::vector<CapturedTree> g_Captured;

        std::string Demangle(const std::string &name)
        {
            std::string result = name;
#if defined(__GNUG__)
            int status = 0;
            char *buffer = abi::__cxa_demangle(name.c_str(), nullptr, nullptr, &status);
            if (status == 0 && buffer != nullptr)
            {
                result.assign(buffer);
                std::free(buffer);
            }
#endif
            // 去掉 "(anonymous namespace)::" 这种噪音
            const std::string noise = "(anonymous namespace)::";
            for (std::size_t pos = result.find(noise); pos != std::string::npos;
                 pos = result.find(noise, pos))
                result.erase(pos, noise.size());

            // 把冗长的标准库写法压短，否则一行 200 个字符没法看
            const std::pair<const char *, const char *> shorthands[] = {
                {"std::__cxx11::basic_string<char, std::char_traits<char>, std::allocator<char> >", "std::string"},
                {"std::basic_string<char, std::char_traits<char>, std::allocator<char> >", "std::string"},
                {"std::__cxx11::basic_string<char, std::char_traits<char>, std::allocator<char>>", "std::string"},
                {"std::vector<", "std::vector<"},
            };
            for (const auto &pair : shorthands)
            {
                const std::string long_form = pair.first;
                const std::string short_form = pair.second;
                if (long_form == short_form)
                    continue;
                for (std::size_t pos = result.find(long_form); pos != std::string::npos;
                     pos = result.find(long_form, pos + short_form.size()))
                    result.replace(pos, long_form.size(), short_form);
            }

            // 还是太长：把参数表砍掉，只留函数名
            if (result.size() > 72)
            {
                const std::size_t paren = result.find('(');
                if (paren != std::string::npos && paren > 0)
                    result = result.substr(0, paren) + "(…)";
            }

            return result;
        }

        bool ParseHex(const std::string &text, std::uint64_t &value)
        {
            if (text.empty())
                return false;
            char *end = nullptr;
            value = std::strtoull(text.c_str(), &end, 16);
            return end != text.c_str() && *end == '\0';
        }

        std::string HexText(std::uintptr_t address)
        {
            char buf[32] = {};
            std::snprintf(buf, sizeof(buf), "0x%llx",
                          static_cast<unsigned long long>(address));
            return buf;
        }

        // 可执行文件所在目录：symbols.txt 允许不在当前工作目录
        std::string ExeDirectory()
        {
#if defined(_WIN32)
            wchar_t wide[MAX_PATH] = {};
            const DWORD length = GetModuleFileNameW(nullptr, wide, MAX_PATH);
            if (length == 0 || length >= MAX_PATH)
                return {};

            char utf8[MAX_PATH * 4] = {};
            const int size = WideCharToMultiByte(CP_UTF8, 0, wide, static_cast<int>(length),
                                                 utf8, sizeof(utf8), nullptr, nullptr);
            if (size <= 0)
                return {};
            const std::string path(utf8, static_cast<std::size_t>(size));
#else
            char buffer[4096] = {};
            const ssize_t length = readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
            if (length <= 0)
                return {};
            const std::string path(buffer, static_cast<std::size_t>(length));
#endif
            const std::size_t slash = path.find_last_of("/\\");
            return slash == std::string::npos ? std::string{} : path.substr(0, slash);
        }

        const Symbol *FindSymbol(std::uintptr_t address)
        {
            auto it = std::upper_bound(g_Symbols.begin(), g_Symbols.end(), address,
                                       [](std::uintptr_t value, const Symbol &symbol)
                                       { return value < symbol.address; });
            if (it == g_Symbols.begin())
                return nullptr;

            --it;
            if (it->size != 0 && address >= it->address + it->size)
                return nullptr;
            return &*it;
        }

        double MsBetween(std::uint64_t from, std::uint64_t to)
        {
            using namespace std::chrono;
            return duration<double, std::milli>(
                       steady_clock::duration(static_cast<steady_clock::duration::rep>(to - from)))
                .count();
        }

        std::vector<Node> BuildTree(std::size_t start)
        {
            const std::size_t total = Detail::EventCount();
            if (start > total)
                start = total;

            // 缓冲被覆盖时，最早能读到的是 total - capacity
            const std::size_t capacity = Detail::Capacity();
            if (total > capacity && start < total - capacity)
                start = total - capacity;

            std::vector<Node> nodes;
            nodes.push_back(Node{"<root>"});

            std::vector<int> stack;

            for (std::size_t i = start; i < total; ++i)
            {
                const Detail::RawEvent event = Detail::EventAt(i);

                if (event.enter)
                {
                    Node node;
                    node.name = X_Y::Trace::Resolve(event.address);
                    node.address = event.address;
                    node.start = event.ticks;
                    node.depth = static_cast<int>(stack.size());

                    const int parent = stack.empty() ? 0 : stack.back();
                    nodes.push_back(std::move(node));
                    const int index = static_cast<int>(nodes.size()) - 1;
                    nodes[parent].children.push_back(index);
                    stack.push_back(index);
                }
                else
                {
                    if (stack.empty())
                        continue;

                    const int index = stack.back();
                    stack.pop_back();
                    if (nodes[index].start != 0)
                        nodes[index].ms = MsBetween(nodes[index].start, event.ticks);
                }
            }

            return nodes;
        }

        // 反向标记：短于阈值的节点，如果没有可见子节点，就不显示
        std::vector<char> MarkVisible(const std::vector<Node> &nodes)
        {
            std::vector<char> visible(nodes.size(), 0);
            for (int i = static_cast<int>(nodes.size()) - 1; i >= 0; --i)
            {
                bool anyChild = false;
                for (const int child : nodes[i].children)
                    if (visible[child])
                        anyChild = true;

                visible[i] = (i == 0) || (nodes[i].ms >= g_MinMs) || anyChild;
            }
            return visible;
        }

        std::string TimeText(double ms)
        {
            char buf[32] = {};
            if (ms >= 1.0)
                std::snprintf(buf, sizeof(buf), "%.3fms", ms);
            else
                std::snprintf(buf, sizeof(buf), "%.1fµs", ms * 1000.0);
            return buf;
        }

        void PrintWindow(const std::string &title, std::size_t start)
        {
            const std::vector<Node> nodes = BuildTree(start);
            const std::vector<char> visible = MarkVisible(nodes);

            std::printf("\n┌ %s\n", title.c_str());

            int printed = 0;
            int maxDepth = 0;
            double totalMs = 0;

            struct Pending
            {
                int index = 0;
                std::string prefix;
                bool last = false;
            };

            std::vector<Pending> pending;

            const auto pushChildren = [&pending, &nodes](int parent, const std::string &prefix)
            {
                const auto &children = nodes[parent].children;
                for (std::size_t i = children.size(); i-- > 0;)
                    pending.push_back(Pending{children[i], prefix, i + 1 == children.size()});
            };

            pushChildren(0, "");

            while (!pending.empty())
            {
                const Pending item = std::move(pending.back());
                pending.pop_back();

                const Node &node = nodes[item.index];
                if (!visible[item.index])
                    continue;

                std::printf("%s%s%s  %s\n",
                            item.prefix.c_str(),
                            item.last ? "└─ " : "├─ ",
                            node.name.c_str(),
                            TimeText(node.ms).c_str());

                ++printed;
                maxDepth = std::max(maxDepth, node.depth);
                // 只累加顶层：嵌套节点的耗时已经含在父节点里，重复加会虚高
                if (node.depth == 0)
                    totalMs += node.ms;

                if (node.depth + 1 >= g_MaxDepth)
                {
                    if (!node.children.empty())
                        std::printf("%s   …（更深层已省略）\n", item.prefix.c_str());
                    continue;
                }

                const std::string childPrefix = item.prefix + (item.last ? "   " : "│  ");
                pushChildren(item.index, childPrefix);
            }

            std::printf("└ 合计 %s · %d 个调用 · 最深 %d 层%s\n",
                        TimeText(totalMs).c_str(), printed, maxDepth,
                        Detail::Truncated() ? " · 注意：缓冲区已截断" : "");
        }

        // ─────────────────────────────────────────────────────────
        //  HTML 报告
        // ─────────────────────────────────────────────────────────

        // 静态地址 -> "文件:行号"
        std::unordered_map<std::uintptr_t, std::string> g_Sources;

        std::string HtmlEscape(const std::string &text)
        {
            std::string out;
            out.reserve(text.size() + 8);
            for (const char c : text)
            {
                switch (c)
                {
                case '&': out += "&amp;"; break;
                case '<': out += "&lt;"; break;
                case '>': out += "&gt;"; break;
                case '"': out += "&quot;"; break;
                default: out += c; break;
                }
            }
            return out;
        }

        // <target>.symbols.txt -> <target>.exe
        std::string ExePathFromSymbols()
        {
            if (g_SymbolPath.empty())
                return {};

            std::string path = g_SymbolPath;
            const std::string suffix = ".symbols.txt";
            if (path.size() > suffix.size() &&
                path.compare(path.size() - suffix.size(), suffix.size(), suffix) == 0)
                path.erase(path.size() - suffix.size());

#if defined(_WIN32)
            path += ".exe";
#endif
            return path;
        }

        // 批量跑 addr2line，把地址翻译成 "文件:行号"
        bool ResolveSources(const std::vector<std::uintptr_t> &staticAddresses)
        {
            if (staticAddresses.empty())
                return false;

            const std::string exe = ExePathFromSymbols();
            if (exe.empty())
                return false;

            const std::string addrsFile = exe + ".addrs.tmp";
            const std::string outFile = exe + ".src.tmp";

            {
                std::ofstream out(addrsFile);
                if (!out)
                    return false;
                for (const std::uintptr_t address : staticAddresses)
                    out << std::hex << address << "\n";
            }

#if defined(XY_TRACE_ADDR2LINE)
            const std::string addr2line = XY_TRACE_ADDR2LINE;
#else
            const std::string addr2line = "addr2line";
#endif

            // addr2line 支持从标准输入批量读地址：一次进程调用搞定全部
            std::string command;
            command += "\"" + addr2line + "\"";
            command += " -e \"" + exe + "\"";
            command += " -f -C -a";
            command += " < \"" + addrsFile + "\"";
            command += " > \"" + outFile + "\"";

            // Windows 的 system() 走 cmd /c：命令以引号开头时，
            // cmd 会把首尾引号各吃掉一个。整条再包一层引号才是对的。
            const std::string wrapped = "\"" + command + "\"";
            if (std::system(wrapped.c_str()) != 0)
            {
                std::remove(addrsFile.c_str());
                return false;
            }

            {
                // 用作用域把读取流关掉：Windows 上「打开着」的文件删不掉，
                // 不关就会留下 *.src.tmp 残留。
                std::ifstream in(outFile);
                std::string line;
                std::string addressText;
                std::string function;
                std::uint64_t parsed = 0;

                // -a 输出三行一组：地址 / 函数名 / 文件:行号
                while (std::getline(in, line))
                {
                    if (line.rfind("0x", 0) == 0)
                    {
                        addressText = line;
                        std::getline(in, function);
                        std::getline(in, line);

                        if (ParseHex(addressText.substr(2), parsed))
                            g_Sources[static_cast<std::uintptr_t>(parsed)] = line;
                    }
                }
            }

            std::remove(addrsFile.c_str());
            std::remove(outFile.c_str());
            return true;
        }

        void WriteHtml()
        {
            // 先把所有节点的源码位置补上
            std::vector<std::uintptr_t> addresses;
            for (const CapturedTree &tree : g_Captured)
                for (const Node &node : tree.nodes)
                    if (node.address != 0)
                        addresses.push_back(node.address - g_Base);

            std::sort(addresses.begin(), addresses.end());
            addresses.erase(std::unique(addresses.begin(), addresses.end()), addresses.end());

            if (!addresses.empty())
                ResolveSources(addresses);

            std::ofstream out(g_HtmlPath, std::ios::binary);
            if (!out)
                return;

            out << "<!DOCTYPE html><html lang=\"zh-CN\"><head><meta charset=\"utf-8\">\n";
            out << "<title>XYTrace</title>\n<style>\n";
            out << "*{box-sizing:border-box}body{margin:0;font:14px/1.5 -apple-system,'Segoe UI','Microsoft YaHei',sans-serif;background:#f6f7fb;color:#22243a}\n";
            out << "header{position:sticky;top:0;z-index:2;display:flex;gap:16px;align-items:center;padding:12px 20px;background:#fff;border-bottom:1px solid #e6e7f0}\n";
            out << "header h1{margin:0;font-size:15px;font-weight:700}\n";
            out << "input[type=text]{padding:6px 10px;border:1px solid #d8dae8;border-radius:8px;width:240px;outline:0}\n";
            out << "input[type=text]:focus{border-color:#8b86ef}\n";
            out << "label{font-size:12px;color:#666}\n";
            out << "main{padding:16px 20px 40px}\n";
            out << "section{background:#fff;border:1px solid #e6e7f0;border-radius:12px;margin:0 0 16px;overflow:hidden}\n";
            out << "section>h2{margin:0;padding:12px 16px;font-size:14px;background:#fafaff;border-bottom:1px solid #eef0f7}\n";
            out << "section>h2 small{color:#888;font-weight:400;margin-left:8px}\n";
            out << ".tree{padding:10px 16px 14px}\n";
            out << ".n{margin-left:16px}\n";
            out << ".n>.row{display:flex;align-items:center;gap:8px;padding:1px 0}\n";
            out << "details>summary{list-style:none;cursor:pointer}\n";
            out << "details>summary::-webkit-details-marker{display:none}\n";
            out << "details>summary::before{content:'▸';display:inline-block;width:12px;color:#9a9cb4}\n";
            out << "details[open]>summary::before{content:'▾'}\n";
            out << ".name{font-family:Consolas,monospace;font-size:12.5px}\n";
            out << ".ms{margin-left:auto;color:#7a7c92;font-variant-numeric:tabular-nums}\n";
            out << ".src{margin-left:10px;font-size:11px;color:#5b57c9;text-decoration:none}\n";
            out << ".src:hover{text-decoration:underline}\n";
            out << ".warn{padding:8px 16px;color:#c0554f;font-size:12px}\n";
            out << "</style></head><body>\n";

            out << "<header><h1>XYTrace 调用树</h1>\n";
            out << "<input id=\"filter\" type=\"text\" placeholder=\"过滤函数名…\">\n";
            out << "<label>只看 &gt; <input id=\"min\" type=\"range\" min=\"0\" max=\"200\" value=\"0\" style=\"vertical-align:middle\"> <span id=\"minLabel\">0 µs</span></label>\n";
            out << "</header>\n<main>\n";

            for (const CapturedTree &tree : g_Captured)
            {
                out << "<section><h2>" << HtmlEscape(tree.title)
                    << " <small>" << TimeText(tree.totalMs) << " · " << tree.count
                    << " 个调用 · 最深 " << tree.maxDepth << " 层</small></h2>\n";
                out << "<div class=\"tree\">\n";

                // 递归渲染（用显式栈避免深递归）
                struct Emit
                {
                    int index;
                    bool close;
                };
                std::vector<Emit> stack;
                for (auto it = tree.nodes[0].children.rbegin(); it != tree.nodes[0].children.rend(); ++it)
                    stack.push_back(Emit{*it, false});

                while (!stack.empty())
                {
                    const Emit item = stack.back();
                    stack.pop_back();

                    if (item.close)
                    {
                        out << "</details></div>\n";
                        continue;
                    }

                    const Node &node = tree.nodes[item.index];
                    const std::string source = [&node]()
                    {
                        if (node.address == 0)
                            return std::string{};
                        const auto found = g_Sources.find(node.address - g_Base);
                        return found == g_Sources.end() ? std::string{} : found->second;
                    }();

                    out << "<div class=\"n\" data-ms=\"" << node.ms << "\" data-name=\""
                        << HtmlEscape(node.name) << "\">";

                    const bool hasChildren = !node.children.empty() && node.depth + 1 < g_MaxDepth;

                    if (hasChildren)
                        out << "<details open><summary class=\"row\">";
                    else
                        out << "<div class=\"row\">";

                    out << "<span class=\"name\">" << HtmlEscape(node.name) << "</span>";

                    if (!source.empty() && source != "??:0")
                    {
                        const std::size_t colon = source.rfind(':');
                        const std::string file = colon == std::string::npos ? source : source.substr(0, colon);
                        const std::string line = colon == std::string::npos ? "" : source.substr(colon + 1);
                        out << " <a class=\"src\" href=\"vscode://file/" << HtmlEscape(file) << ":"
                            << HtmlEscape(line) << "\">" << HtmlEscape(file.substr(file.find_last_of("/\\") + 1))
                            << ":" << HtmlEscape(line) << "</a>";
                    }

                    out << "<span class=\"ms\">" << TimeText(node.ms) << "</span>";

                    if (hasChildren)
                    {
                        out << "</summary>\n";
                        stack.push_back(Emit{item.index, true});
                        for (auto it = node.children.rbegin(); it != node.children.rend(); ++it)
                            stack.push_back(Emit{*it, false});
                    }
                    else
                    {
                        out << "</div></div>\n";
                    }
                }

                out << "</div></section>\n";
            }

            if (Detail::Truncated())
                out << "<div class=\"warn\">注意：事件缓冲已截断，只显示最近的部分</div>\n";

            out << "</main>\n<script>\n";
            out << R"JS(
const filter = document.getElementById('filter');
const min = document.getElementById('min');
const minLabel = document.getElementById('minLabel');

function applyFilters() {
    const text = filter.value.trim().toLowerCase();
    const minMs = Number(min.value) / 1000.0;
    minLabel.textContent = min.value + ' µs';

    document.querySelectorAll('.tree').forEach(function (root) {
        applyNode(root, minMs, text, false);
    });
}

function applyNode(node, minMs, text, forced) {
    let childVisible = false;
    const children = [];
    for (const child of node.children) {
        if (child.classList && child.classList.contains('n')) {
            children.push(child);
        }
    }
    for (const child of children) {
        if (applyNode(child, minMs, text, forced || matches(child, minMs, text))) {
            childVisible = true;
        }
    }
    const self = matches(node, minMs, text);
    const show = forced || self || childVisible;
    node.style.display = show ? '' : 'none';
    return show;
}

function matches(node, minMs, text) {
    const name = (node.dataset.name || '').toLowerCase();
    const ms = Number(node.dataset.ms || 0);
    return ms >= minMs && (text === '' || name.indexOf(text) >= 0);
}

filter.addEventListener('input', applyFilters);
min.addEventListener('input', applyFilters);
)JS";
            out << "</script></body></html>\n";
        }
    } // namespace

    bool Init(const char *symbolFile)
    {
        g_Symbols.clear();
        g_Cache.clear();
        g_Base = 0;
        g_Ready = false;

        // 先按给的路径找；找不到再去 exe 所在目录找一次。
        // 这样从任何工作目录启动都能用，只要有 symbols.txt 和 exe 放一起。
        std::string path = symbolFile ? symbolFile : "";
        std::ifstream file(path);

        if (!file && symbolFile != nullptr)
        {
            const std::string directory = ExeDirectory();
            if (!directory.empty())
            {
                path = directory + "/" + symbolFile;
                file.open(path);
            }
        }

        if (!file)
        {
            std::printf("[trace] 打不开符号表: %s（也试过 exe 目录）\n",
                        symbolFile ? symbolFile : "(null)");
            return false;
        }

        // 记下来：生成 HTML 时要靠它推出 exe 路径（给 addr2line 用）
        g_SymbolPath = path;

        std::string line;
        while (std::getline(file, line))
        {
            std::istringstream row(line);
            std::string addressText;
            std::string type;
            std::string name;
            if (!(row >> addressText >> type >> name))
                continue;

            std::uint64_t address = 0;
            if (!ParseHex(addressText, address))
                continue;

            // 只要代码段符号：T/t 全局/局部代码、W/w weak。
            // 数据符号（b/d/r）会把地址区间算错，翻译成 .bss 之类的名字。
            // 名字以 '.' 开头的是段符号（.text / .ctors），不是函数。
            if (type != "T" && type != "t" && type != "W" && type != "w")
                continue;
            if (!name.empty() && name.front() == '.')
                continue;

            Symbol symbol;
            symbol.address = static_cast<std::uintptr_t>(address);
            symbol.name = Demangle(name);
            g_Symbols.push_back(std::move(symbol));
        }

        std::sort(g_Symbols.begin(), g_Symbols.end(),
                  [](const Symbol &left, const Symbol &right)
                  { return left.address < right.address; });

        // nm 默认不给大小：用"下一个符号的地址"作为边界
        for (std::size_t i = 0; i < g_Symbols.size(); ++i)
        {
            if (i + 1 < g_Symbols.size())
                g_Symbols[i].size = g_Symbols[i + 1].address - g_Symbols[i].address;
            else
                g_Symbols[i].size = 0;
        }

        // ASLR：用锚点函数算偏移
        for (const Symbol &symbol : g_Symbols)
        {
            if (symbol.name == "xy_trace_anchor")
            {
                g_Base = reinterpret_cast<std::uintptr_t>(&xy_trace_anchor) - symbol.address;
                break;
            }
        }

        if (g_Base == 0)
        {
            std::printf("[trace] 符号表里找不到 xy_trace_anchor，地址无法翻译\n");
            return false;
        }

        g_Ready = true;
        return true;
    }

    void Shutdown()
    {
        if (!g_HtmlPath.empty() && g_Ready && !g_Captured.empty())
            WriteHtml();

        g_Captured.clear();
        g_Sources.clear();
        g_HtmlPath.clear();
        g_SymbolPath.clear();
        g_Ready = false;
        g_Symbols.clear();
        g_Cache.clear();
    }

    void SetHtmlOutput(const char *path)
    {
        g_HtmlPath = path ? path : "";
        g_Captured.clear();
    }

    bool IsReady() { return g_Ready; }

    void SetEnabled(bool enabled) { g_Enabled = enabled; }
    bool Enabled() { return g_Enabled; }

    void SetMinMs(double milliseconds) { g_MinMs = milliseconds; }
    void SetMaxDepth(int depth) { g_MaxDepth = depth < 1 ? 1 : depth; }

    const std::string &Resolve(std::uintptr_t address)
    {
        auto cached = g_Cache.find(address);
        if (cached != g_Cache.end())
            return cached->second;

        std::string name;
        if (g_Ready && g_Base != 0)
        {
            const Symbol *symbol = FindSymbol(address - g_Base);
            name = symbol ? symbol->name : HexText(address);
        }
        else
        {
            name = HexText(address);
        }

        return g_Cache.emplace(address, std::move(name)).first->second;
    }

    Tree::Tree(const char *name) : m_Name(name ? name : "?")
    {
        m_Active = g_Enabled && g_Ready;
        if (m_Active)
            m_Start = Detail::EventCount();
    }

    Tree::~Tree()
    {
        if (!m_Active)
            return;

        // 文本模式：当场打印。HTML 模式：先攒着，Shutdown 时统一写文件。
        if (g_HtmlPath.empty())
        {
            PrintWindow(m_Name, m_Start);
            return;
        }

        CapturedTree tree;
        tree.title = m_Name;
        tree.nodes = BuildTree(m_Start);

        const std::vector<char> visible = MarkVisible(tree.nodes);
        for (std::size_t i = 0; i < tree.nodes.size(); ++i)
        {
            if (!visible[i])
                continue;

            ++tree.count;
            tree.maxDepth = std::max(tree.maxDepth, tree.nodes[i].depth);
            if (tree.nodes[i].depth == 0)
                tree.totalMs += tree.nodes[i].ms;
        }

        g_Captured.push_back(std::move(tree));
    }
}
