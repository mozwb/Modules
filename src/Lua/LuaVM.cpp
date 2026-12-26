#include "Lua/LuaVM.h"

#include <algorithm>
#include <stdexcept>
#include <string>

namespace X_Y
{
    bool ModuleRegistry::Register(std::string name, ModuleFactoryFunction factory,
                                  std::vector<std::string> dependencies)
    {
        if (name.empty() || !factory)
            return false;
        return entries
            .emplace(std::move(name),
                     ModuleRecord{std::move(factory), std::move(dependencies)})
            .second;
    }

    sol::object ModuleRegistry::Load(std::string_view name, sol::state_view lua)
    {
        std::vector<std::string> stack;
        return LoadRecursive(std::string(name), lua, stack);
    }

    sol::object ModuleRegistry::LoadRecursive(const std::string &name, sol::state_view lua,
                                              std::vector<std::string> &stack)
    {
        const auto it = entries.find(name);
        if (it == entries.end())
        {
            if (!stack.empty())
                throw std::runtime_error("module '" + stack.back() +
                                         "' requires missing dependency '" + name + "'");
            throw std::runtime_error("import: module not installed: " + name);
        }

        sol::object cached = cache[name];
        if (cached.get_type() != sol::type::nil)
            return cached;

        const auto cycleStart = std::find(stack.begin(), stack.end(), name);
        if (cycleStart != stack.end())
        {
            std::string chain;
            for (auto cursor = cycleStart; cursor != stack.end(); ++cursor)
                chain += *cursor + " -> ";
            chain += name;
            throw std::runtime_error("circular module dependency: " + chain);
        }

        // 拷贝一份记录：递归 import 依赖期间 entries 可能增长，旧迭代器会失效。
        const ModuleRecord record = it->second;
        stack.push_back(name);
        try
        {
            for (const std::string &dependency : record.dependencies)
                LoadRecursive(dependency, lua, stack);

            sol::table mod = record.factory(lua);
            if (!mod.valid())
                throw std::runtime_error("module factory returned no table: " + name);
            cache[name] = mod;
            stack.pop_back();
            return mod;
        }
        catch (...)
        {
            stack.pop_back();
            throw;
        }
    }
    LuaVM::LuaVM()
    {
        m_State.open_libraries(
            sol::lib::base,
            sol::lib::package,
            sol::lib::string,
            sol::lib::table);
        m_registry.cache = m_State.create_table();

        // 全局 import：检查模块是否存在，递归加载依赖后返回模块表。
        m_State.globals()["import"] = [this](sol::this_state ts, std::string name) -> sol::object
        {
            sol::state_view sv(ts);
            return m_registry.Load(name, sv);
        };

        // 自定义搜索器，给 require() 使用
        sol::table package = m_State["package"];
        sol::table searchers = package["searchers"];

        searchers[1] = [this](sol::this_state ts, std::string name) -> sol::object
        {
            sol::state_view lua(ts);
            // 搜索器的返回规则：
            // 如果返回一个加载函数 → Lua 调用它拿到模块
            // 如果返回 nil → Lua 尝试下一个搜索器
            if (!m_registry.HasModule(name))
                return sol::nil;

            auto loader = [this, name](sol::this_state ts_inner) -> sol::object
            {
                sol::state_view lua_inner(ts_inner);
                return m_registry.Load(name, lua_inner);
            };

            // require 要求搜索器返回真正的 Lua function；直接 make_object(C++ lambda)
            // 会得到带 __call 的 userdata。先放进临时表再取出来由 sol2 包装成函数。
            sol::table holder = lua.create_table();
            holder[1] = loader;
            sol::object function = holder[1];
            return function;
        };
    }

    bool LuaVM::RegisterModule(const std::string &name, ModuleFactoryFunction factory,
                               std::vector<std::string> dependencies)
    {
        return m_registry.Register(name, std::move(factory), std::move(dependencies));
    }

    bool LuaVM::RunString(std::string_view code, std::string &error)
    {
        auto res = m_State.safe_script(code, sol::script_pass_on_error);
        if (!res.valid())
        {
            sol::error failure = res;
            error = failure.what();
            return false;
        }
        return true;
    }

    bool LuaVM::RunFile(const std::string &path, std::string &error)
    {
        auto res = m_State.safe_script_file(path, sol::script_pass_on_error);
        if (!res.valid())
        {
            sol::error failure = res;
            error = failure.what();
            return false;
        }
        return true;
    }
}
