#pragma once

#include <sol/sol.hpp>

#include <string>
#include <string_view>
#include <utility>

namespace X_Y
{
    // 最小 sol2 封装：打开标准库、执行脚本、注册 C++ 函数或类型。
    // 不支持拷贝；一个 LuaVM 只在一个线程里使用。
    class LuaVM
    {
    public:
        LuaVM();
        ~LuaVM() = default;

        LuaVM(const LuaVM &) = delete;
        LuaVM &operator=(const LuaVM &) = delete;

        bool RunString(std::string_view code, std::string &error);
        bool RunFile(const std::string &path, std::string &error);

        template <typename Function>
        void SetFunction(const char *name, Function &&function)
        {
            m_State.set_function(name, std::forward<Function>(function));
        }

        sol::state &State() noexcept { return m_State; }
        const sol::state &State() const noexcept { return m_State; }

    private:
        sol::state m_State;
    };
}
