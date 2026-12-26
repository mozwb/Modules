#pragma once

#include <sol/sol.hpp>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace X_Y
{
    using ModuleFactory = sol::table(sol::state_view);
    using ModuleFactoryFunction = std::function<ModuleFactory>;

    struct ModuleRecord
    {
        ModuleFactoryFunction factory;
        std::vector<std::string> dependencies;
    };

    struct ModuleRegistry
    {
        std::unordered_map<std::string, ModuleRecord> entries;
        // import 自己的缓存。不能用 package.loaded：那里已经有 base/string/table 等标准库名字。
        sol::table cache;

        bool Register(std::string name, ModuleFactoryFunction factory,
                      std::vector<std::string> dependencies = {});
        inline bool HasModule(std::string_view name) const
        {
            return entries.contains(std::string(name));
        }

        // 先递归加载依赖，再调用当前模块工厂；缺失依赖和依赖环都会抛异常。
        sol::object Load(std::string_view name, sol::state_view lua);

    private:
        sol::object LoadRecursive(const std::string &name, sol::state_view lua,
                                  std::vector<std::string> &stack);
    };

    class LuaVM
    {
    public:
        LuaVM();
        ~LuaVM() = default;

        LuaVM(const LuaVM &) = delete;
        LuaVM &operator=(const LuaVM &) = delete;

        bool RunString(std::string_view code, std::string &error);
        bool RunFile(const std::string &path, std::string &error);

        // 注册一个模块工厂和它的直接依赖。同名模块已存在时不覆盖并返回 false。
        bool RegisterModule(const std::string &name, ModuleFactoryFunction factory,
                            std::vector<std::string> dependencies = {});
        bool HasModule(std::string_view name) const { return m_registry.HasModule(name); }

        template <typename Function>
        void SetFunction(const char *name, Function &&function)
        {
            m_State.set_function(name, std::forward<Function>(function));
        }
        sol::state &State() noexcept { return m_State; }
        const sol::state &State() const noexcept { return m_State; }

    private:
        sol::state m_State;
        ModuleRegistry m_registry;
    };
}
